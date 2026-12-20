/* Finding the kernel symbols on any firmware (see tools/gen_syms.py). Never guesses: every
 * pattern must match exactly once, the OPDs must share one TOC and the syscall table must
 * hold the two known syscalls and the ENOSYS fill. */
#include "syms.h"
#include "syms_pat.h"

#define KB 0x8000000000000000ULL
#define CHUNK 2048            /* words read per step */
#define OVER 64               /* > longest pattern */
_Static_assert(SYM_NPAT <= 32, "sym_set.hit");

/* reads only inside the searched image: an address outside it is never touched */
static sym_rd_fn raw;
static u64 rd(u64 off)
{
	return off <= SYM_SPACE - 8 ? raw(off) : 0;
}

static u32 ins_at(u64 off)
{
	u64 v = rd(off & ~7ULL);
	return (off & 4) ? (u32)v : (u32)(v >> 32);
}

static int pat_at(int p, u64 off)
{
	for (u32 j = 0; j < sym_pat[p].n; j++) {
		u32 k = sym_pat[p].first + j;
		if ((ins_at(off + 4 * j) & sym_masks[k]) != (sym_words[k] & sym_masks[k]))
			return 0;
	}
	return 1;
}

static s64 simm(u32 ins)   /* low 16 bits, signed, low 2 bits cleared (DS / BD) */
{
	return (s64)(s16)(ins & 0xFFFC);
}

u32 sym_tables_hash(void)
{
	u32 h = 2166136261u;
	for (u32 i = 0; i < sizeof sym_words / 4; i++)
		h = (h ^ sym_words[i] ^ sym_masks[i]) * 16777619u;
	for (int i = 0; i < SYM_N; i++)
		h = (h ^ (u32)(sym_rec[i].kind << 24 | (u8)sym_rec[i].pat << 16 | (u16)sym_rec[i].delta)) * 16777619u;
	return h;
}

void sym_builtin_484(struct sym_set *s)
{
	for (int i = 0; i < SYM_N; i++)
		s->sym[i] = KB + sym_484cex[i];
	for (int p = 0; p < SYM_NPAT; p++)
		s->hit[p] = sym_484hit[p];
}

static u64 code_of(const struct sym_set *s, int i)
{
	return s->hit[(int)sym_rec[i].pat] + sym_rec[i].delta;
}

/* everything that follows from the pattern hits, checked against the kernel */
static int check_derived(const struct sym_set *s)
{
	u64 toc = s->sym[SYM_TOC] - KB, t = s->sym[SYM_SC_TABLE] - KB;
	for (int i = 0; i < SYM_N; i++) {
		u64 v = s->sym[i];
		if ((v >> 32) != 0x80000000u || (v - KB) >= SYM_SPACE)
			return -(i + 1);
		u64 a = code_of(s, i);
		switch (sym_rec[i].kind) {
		case SK_OPD:
			if (rd(v - KB) != KB + a || rd(v - KB + 8) != KB + toc)
				return -(i + 1);
			break;
		case SK_CODE:
			if (v != KB + a)
				return -(i + 1);
			break;
		case SK_TOCPTR: {
			u32 ins = ins_at(a);
			if ((ins >> 26) != 58 || ((ins >> 16) & 31) != 2 || rd(toc + simm(ins)) != v)
				return -(i + 1);
			break;
		}
		case SK_BRTARGET: {
			u32 ins = ins_at(a);
			if ((ins >> 26) != 16 || v != KB + a + simm(ins))
				return -(i + 1);
			break;
		}
		}
	}
	if (rd(t + 379 * 8) != s->sym[SYM_SHUTDOWN] || rd(t + 726 * 8) != s->sym[SYM_SC726] ||
	    rd(t) != s->sym[SYM_ENOSYS] || rd(t + 1023 * 8) != s->sym[SYM_ENOSYS])
		return -(SYM_SC_TABLE + 1);
	return 0;
}

int sym_verify(sym_rd_fn rdf, const struct sym_set *s)
{
	raw = rdf;
	for (int p = 0; p < SYM_NPAT; p++)
		if (s->hit[p] >= SYM_SPACE || !pat_at(p, s->hit[p]))
			return -100 - p;
	return check_derived(s);
}

int sym_resolve(sym_rd_fn rdf, struct sym_set *s)
{
	raw = rdf;
	static u32 buf[CHUNK + OVER];
	u32 nhit[32] = {0};
	/* pass 1: every pattern over the whole image */
	for (u64 base = 0; base < SYM_SPACE; base += 4 * CHUNK) {
		u32 n = CHUNK + OVER;
		if (base + 4 * n > SYM_SPACE)
			n = (u32)((SYM_SPACE - base) / 4);
		for (u32 i = 0; i < n; i += 2) {
			u64 v = rd(base + 4 * i);
			buf[i] = (u32)(v >> 32);
			buf[i + 1] = (u32)v;
		}
		for (u32 i = 0; i < CHUNK && i < n; i++)
			for (int p = 0; p < SYM_NPAT; p++) {
				u32 f = sym_pat[p].first, len = sym_pat[p].n, j;
				if ((buf[i] & sym_masks[f]) != (sym_words[f] & sym_masks[f]) || i + len > n)
					continue;
				for (j = 1; j < len; j++)
					if ((buf[i + j] & sym_masks[f + j]) != (sym_words[f + j] & sym_masks[f + j]))
						break;
				if (j == len && nhit[p]++ == 0)
					s->hit[p] = base + 4 * i;
			}
	}
	for (int p = 0; p < SYM_NPAT; p++)
		if (nhit[p] != 1)
			return -100 - p;   /* missing or ambiguous: this firmware differs */
	/* pass 2: descriptors {code, TOC} of the OPD symbols, the TOC by vote */
	enum { NC = 8 };
	static u64 ca[SYM_N][NC], ct[SYM_N][NC];
	u32 cn[SYM_N] = {0};
	for (u64 a = 0; a + 16 <= SYM_SPACE; a += 8) {
		u64 v = rd(a);
		if ((v >> 32) != 0x80000000u)
			continue;
		for (int i = 0; i < SYM_N; i++)
			if (sym_rec[i].kind == SK_OPD && v == KB + code_of(s, i) && cn[i] < NC) {
				u64 t = rd(a + 8);
				if ((t >> 32) == 0x80000000u) {
					ca[i][cn[i]] = a;
					ct[i][cn[i]++] = t;
				}
			}
	}
	u64 toc = 0;
	for (int i = 0; i < SYM_N && !toc; i++)
		for (u32 k = 0; k < cn[i] && !toc; k++) {
			int all = 1;   /* a TOC every OPD symbol has a descriptor with */
			for (int j = 0; j < SYM_N && all; j++) {
				if (sym_rec[j].kind != SK_OPD)
					continue;
				int has = 0;
				for (u32 m = 0; m < cn[j]; m++)
					has |= ct[j][m] == ct[i][k];
				all = has;
			}
			if (all)
				toc = ct[i][k];
		}
	if (!toc)
		return -(SYM_TOC + 1);
	s->sym[SYM_TOC] = toc;
	for (int i = 0; i < SYM_N; i++) {
		if (sym_rec[i].kind != SK_OPD)
			continue;
		for (u32 m = 0; m < cn[i]; m++)
			if (ct[i][m] == toc)
				s->sym[i] = KB + ca[i][m];   /* the last descriptor */
	}
	/* pass 3: the syscall table holds the shutdown OPD at entry 379 */
	s->sym[SYM_SC_TABLE] = 0;
	int ntab = 0;
	for (u64 a = 379 * 8; a + (1024 - 379) * 8 <= SYM_SPACE; a += 8) {
		if (rd(a) != s->sym[SYM_SHUTDOWN])
			continue;
		u64 t = a - 379 * 8, e = rd(t);
		if (rd(t + 726 * 8) != s->sym[SYM_SC726] || rd(t + 1023 * 8) != e)
			continue;
		int fill = 0;
		for (int k = 0; k < 1024; k++)
			fill += rd(t + 8 * k) == e;
		if (fill >= 200) {
			s->sym[SYM_SC_TABLE] = KB + t;
			s->sym[SYM_ENOSYS] = e;
			ntab++;
		}
	}
	if (ntab != 1)
		return -(SYM_SC_TABLE + 1);
	/* the rest follows from the hits */
	for (int i = 0; i < SYM_N; i++) {
		u64 a = code_of(s, i);
		u32 ins = ins_at(a);
		if (sym_rec[i].kind == SK_CODE)
			s->sym[i] = KB + a;
		else if (sym_rec[i].kind == SK_TOCPTR)
			s->sym[i] = rd(toc - KB + simm(ins));
		else if (sym_rec[i].kind == SK_BRTARGET)
			s->sym[i] = KB + a + simm(ins);
	}
	return check_derived(s);
}
