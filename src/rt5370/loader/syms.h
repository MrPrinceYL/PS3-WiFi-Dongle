/* Kernel symbols at load time (tools/gen_syms.py makes the patterns). Shared by the loader
 * (PPU) and the host test; rd reads 8 bytes of the kernel at an offset from 0x8000000000000000. */
#ifndef RT_SYMS_RESOLVE_H
#define RT_SYMS_RESOLVE_H
#ifndef RT_HOST_TYPES   /* the host test brings its own */
#include <ppu-types.h>
#endif
#include "../drv/syms.h"

typedef u64 (*sym_rd_fn)(u64 off);
struct sym_set {
	u64 sym[SYM_N];   /* kernel addresses (0x8000...) */
	u64 hit[48];      /* where each pattern matched (offsets), for the quick check */
};
#define SYM_SPACE 0x800000ULL   /* LV2 image and data searched */

void sym_builtin_484(struct sym_set *s);
int sym_verify(sym_rd_fn rd, const struct sym_set *s);   /* 0: every symbol checks out */
int sym_resolve(sym_rd_fn rd, struct sym_set *s);        /* full search; 0 or -(SYM index + 1) */
u32 sym_tables_hash(void);                               /* changes with the pattern tables */
#endif
