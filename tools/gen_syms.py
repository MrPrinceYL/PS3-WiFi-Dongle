#!/usr/bin/env python3
"""Kernel symbols without fixed addresses.

From the LV2 4.84 CEX dump (re/lv2_484CEX.bin, local only) this writes masked code patterns
for every kernel address the driver uses, and checks them:
  - each pattern matches exactly once in the dump,
  - the reference resolver below, run on the dump, gives exactly the addresses the
    4.84 build used so far (EXPECT).
Output:
  src/rt5370/drv/syms.h        enum of the symbols (shared by driver, module, loader)
  src/rt5370/loader/syms_pat.h patterns + recipes for the loader's resolver (syms.c)

Masked (firmware-dependent) fields: branch displacements, TOC-relative immediates (RA = r2)
and lis/addis immediates. On another firmware a pattern matches only if that code is the
same apart from those fields; if any symbol is missing or ambiguous the loader refuses to
load the driver (it never guesses)."""
import os, struct, sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
K = 0x8000000000000000
D = open(os.path.join(ROOT, 're/lv2_484CEX.bin'), 'rb').read()
W = struct.unpack(f'>{len(D) // 4}I', D)          # all words
q = lambda a: struct.unpack_from('>Q', D, a)[0]

# name, kind, expected 4.84 address (offset from K)
SYMS = [
    ('TOC', 'toc', 0x34FBB0),
    ('SC_TABLE', 'sctable', 0x363BE0),
    ('ENOSYS', 'enosys', 0x33EBF0),
    ('SHUTDOWN', 'opd', 0x303C40),       # sys_sm_shutdown, syscall 379
    ('SC726', 'opd', 0x320DA0),          # sys_net_eurus_post_command, syscall 726
    ('SLEEP_US', 'opd', 0x304E88),
    ('ALLOC', 'opd', 0x5122C0),
    ('THREAD_CREATE', 'opd', 0x512370),
    ('THREAD_EXIT', 'opd', 0x512380),
    ('NET_ALLOC', 'opd', 0x320968),
    ('NET_FREE', 'opd', 0x320920),
    ('USBD_REGISTER_LDD', 'opd', 0x33D918),
    ('USBD_UNREGISTER_LDD', 'opd', 0x33D900),
    ('USBD_OPEN_PIPE', 'opd', 0x33D8E8),
    ('USBD_CLOSE_PIPE', 'opd', 0x33D8D0),
    ('USBD_SCAN_DESC', 'opd', 0x33D8B8),
    ('USBD_CONTROL', 'opd', 0x33D8A0),
    ('USBD_BULK', 'opd', 0x33D888),
    ('USBD_FIND_DEV', 'opd', 0x33C6B8),
    ('USBD_IFACE_INFO', 'opd', 0x33C6A0),
    ('USBD_SET_CONFIG', 'opd', 0x33CB50),
    ('USBD_GLOBAL', 'tocptr', 0x474C10),
    ('WL_RESP', 'opd', 0x3140B0),
    ('WL_EVENT', 'opd', 0x3141B8),
    ('PKT_ALLOC', 'opd', 0x320AA0),
    ('PKT_FREE', 'opd', 0x320A40),
    ('PKT_ENQ', 'opd', 0x320A28),
    ('NETDEV_NOTE', 'opd', 0x3209E0),
    ('EURUS_CMD', 'opd', 0x313978),
    ('PTR_WLOBJ', 'tocptr', 0x4068A8),
    ('PTR_NETDEV', 'tocptr', 0x4068B0),
    ('EURUS_SEND', 'code', 0xB469C),     # hooked function
    ('JUP_TXQ', 'code', 0xB4914),        # hooked function
    ('JUP_EV_FWD', 'code', 0xB7E30),     # "b <event forward>" inside 0xB7E04
    ('PORT_BR', 'code', 0xA4C5C),        # "bne cr7,<port 0x20>" inside 0xA4BD8
    ('PORT_BR_TARGET', 'brtarget', 0xA4EB8),
    # kernel semaphore (sema_t, 0x38 bytes, caller's memory): what sys_semaphore_* use inside
    ('SEM_INIT', 'opd', 0x3082F0),      # (sem, protocol, initial, max, pshared)
    ('SEM_WAIT', 'opd', 0x3082D8),      # (sem, timeout us (0 = none), 0)
    ('SEM_POST', 'opd', 0x3082C0),      # (sem, count, 1): wakes up to count waiters, rest counted
]
TOC = 0x34FBB0
TEXT_END = len(D)


def mask_of(ins):
    op, ra = ins >> 26, (ins >> 16) & 31
    if op == 18:
        return 0xFC000003           # b/bl: displacement
    if op == 16:
        return 0xFFFF0003           # bc: displacement
    if op in (14, 15, 32, 33, 34, 35, 36, 37, 38, 39, 40, 41, 42, 44, 45, 48, 50, 52, 54, 58, 62) and ra == 2:
        return 0xFFFF0000           # TOC-relative immediate
    if op == 15 and ra == 0:
        return 0xFFFF0000           # lis: absolute address half
    return 0xFFFFFFFF


def matches(words, masks):
    """word indices where the masked pattern matches"""
    first_m, first_v = masks[0], words[0] & masks[0]
    n = len(words)
    out = []
    for i in range(len(W) - n):
        if W[i] & first_m != first_v:
            continue
        for j in range(1, n):
            if W[i + j] & masks[j] != words[j] & masks[j]:
                break
        else:
            out.append(i)
            if len(out) > 1:
                break
    return out


def make_pattern(target):
    """shortest unique masked pattern around target (start <= target); -> (start, words, masks)"""
    for n in range(6, 49, 2):
        for back in range(0, 25):
            s = target - 4 * back
            if 4 * back >= 4 * n:
                break
            words = list(W[s // 4:s // 4 + n])
            masks = [mask_of(x) for x in words]
            if sum(1 for m in masks if m == 0xFFFFFFFF) < n // 2:
                continue
            m = matches(words, masks)
            if m == [s // 4]:
                return s, words, masks
    sys.exit(f'no unique pattern at {target:#x}')


def opd_of(code, toc=TOC):
    """descriptors {code, TOC}; aliases exist (same function, several OPDs): the last one is used"""
    return [a for a in range(0, len(D) - 15, 8) if q(a) == K + code and q(a + 8) == K + toc]


def opd_cands(code):
    return [(a, q(a + 8) - K) for a in range(0, len(D) - 15, 8) if q(a) == K + code and q(a + 8) >> 32 == 0x80000000]


pats, recs = [], []
for name, kind, exp in SYMS:
    if kind in ('toc', 'sctable', 'enosys'):
        recs.append((name, kind, -1, 0, exp))
        continue
    if kind == 'opd':
        code = q(exp) - K
        o = opd_of(code)
        assert o and o[-1] == exp, f'{name}: OPD of {code:#x} is {o}'
        target = code
    elif kind == 'tocptr':
        slots = [a for a in range(TOC - 0x8000, TOC + 0x8000, 8) if q(a) == K + exp]
        target = None
        for s in slots:
            ds = (s - TOC) & 0xFFFF
            for i, x in enumerate(W[:0x300000 // 4]):
                if x >> 26 == 58 and (x >> 16) & 31 == 2 and x & 3 == 0 and x & 0xFFFF == ds:
                    target = 4 * i
                    break
            if target is not None:
                break
        assert target is not None, f'{name}: no ld from its TOC slot'
    elif kind == 'brtarget':
        target = None   # uses the previous symbol's pattern
    else:
        target = exp
    if kind == 'brtarget':
        p, s0 = len(pats) - 1, recs[-1][3]
        ins_at = pats[p][0] + recs[-1][3]
        recs.append((name, kind, p, recs[-1][3], exp))
        continue
    s, words, masks = make_pattern(target)
    pats.append((s, words, masks))
    recs.append((name, kind, len(pats) - 1, target - s, exp))


# ---- reference resolver (same algorithm as src/rt5370/loader/syms.c) ----
def resolve():
    hit = []
    for s, words, masks in pats:
        m = matches(words, masks)
        assert len(m) == 1, f'pattern at {s:#x}: {len(m)} matches'
        hit.append(4 * m[0])
    out = {}
    codes = {}
    for name, kind, p, delta, exp in recs:
        if kind in ('opd', 'code', 'tocptr'):
            codes[name] = hit[p] + delta
    # OPDs: {K+code, K+TOC}; the TOC is the second word all of them share (vote), and of
    # several descriptors of one function the last is taken
    cand = {name: opd_cands(codes[name]) for name, kind, p, delta, exp in recs if kind == 'opd'}
    votes = {}
    for c in cand.values():
        for t in set(t for a, t in c):
            votes[t] = votes.get(t, 0) + 1
    toc = max(votes, key=votes.get)
    assert votes[toc] == len(cand), 'not every OPD has the common TOC'
    for name, c in cand.items():
        out[name] = [a for a, t in c if t == toc][-1]
    out['TOC'] = toc
    # syscall table: the word holding the SHUTDOWN OPD is entry 379; check 726 and the ENOSYS fill
    cands = [a - 379 * 8 for a in range(0, len(D) - 7, 8) if q(a) == K + out['SHUTDOWN']]
    good = [t for t in cands if q(t + 726 * 8) == K + out['SC726'] and q(t) == q(t + 1023 * 8)
            and sum(1 for n in range(1024) if q(t + 8 * n) == q(t)) >= 200]
    assert len(good) == 1, f'syscall table candidates {good}'
    out['SC_TABLE'] = good[0]
    out['ENOSYS'] = q(good[0]) - K
    for name, kind, p, delta, exp in recs:
        if kind == 'code':
            out[name] = codes[name]
        elif kind == 'tocptr':
            ins = W[codes[name] // 4]
            ds = (ins & 0xFFFC) - (0x10000 if ins & 0x8000 else 0)
            out[name] = q(toc + ds) - K
        elif kind == 'brtarget':
            a = hit[p] + delta
            ins = W[a // 4]
            bd = (ins & 0xFFFC) - (0x10000 if ins & 0x8000 else 0)
            assert ins >> 26 == 16, f'{name}: not a bc at {a:#x}'
            out[name] = a + bd
    return out


res = resolve()
bad = [(n, res[n], e) for n, k, p, d, e in recs if res[n] != e]
for n, got, e in bad:
    print(f'MISMATCH {n}: {got:#x} != {e:#x}')
if bad:
    sys.exit(1)

# ---- headers ----
KINDS = {'toc': 0, 'sctable': 1, 'enosys': 2, 'opd': 3, 'code': 4, 'tocptr': 5, 'brtarget': 6}
h = ['/* Generated by tools/gen_syms.py: kernel symbols the driver resolves at load time. */',
     '#ifndef RT_SYMS_H', '#define RT_SYMS_H', 'enum rt_sym {']
h += [f'\tSYM_{n},' for n, *_ in recs] + ['\tSYM_N', '};', '#endif', '']
open(os.path.join(ROOT, 'src/rt5370/drv/syms.h'), 'w', newline='\n').write('\n'.join(h))

words, masks, pt = [], [], []
for s, w, m in pats:
    pt.append(f'\t{{{len(words)}, {len(w)}}},')
    words += w
    masks += m
fmt = lambda a: ',\n'.join('\t' + ', '.join(f'0x{x:08x}' for x in a[i:i + 6]) for i in range(0, len(a), 6))
c = ['/* Generated by tools/gen_syms.py from LV2 4.84 CEX: masked code patterns (branch',
     ' * displacements, TOC offsets and lis immediates masked) and how each symbol follows',
     ' * from them. Checked against the dump: every pattern unique, every symbol as in 4.84. */',
     'enum { SK_TOC, SK_SCTABLE, SK_ENOSYS, SK_OPD, SK_CODE, SK_TOCPTR, SK_BRTARGET };',
     f'#define SYM_NPAT {len(pats)}',
     f'static const u32 sym_words[{len(words)}] = {{\n{fmt(words)}\n}};',
     f'static const u32 sym_masks[{len(masks)}] = {{\n{fmt(masks)}\n}};',
     'static const struct { u16 first, n; } sym_pat[SYM_NPAT] = {', *pt, '};',
     'static const struct { u8 kind; s8 pat; s16 delta; } sym_rec[SYM_N] = {']
for n, k, p, d, e in recs:
    c.append(f'\t{{{KINDS[k]}, {p}, {d}}},   /* {n} */')
c += ['};', '/* LV2 4.84 CEX, tried first (offsets from 0x8000000000000000) */',
      'static const u32 sym_484cex[SYM_N] = {']
c += [f'\t0x{e:06x},   /* {n} */' for n, k, p, d, e in recs] + ['};']
c += ['static const u32 sym_484hit[SYM_NPAT] = {'] + [f'\t0x{s:06x},' for s, w, m in pats] + ['};', '']
open(os.path.join(ROOT, 'src/rt5370/loader/syms_pat.h'), 'w', newline='\n').write('\n'.join(c))
print(f'{len(recs)} symbols, {len(pats)} patterns ({len(words)} words), all resolve to the 4.84 addresses')
