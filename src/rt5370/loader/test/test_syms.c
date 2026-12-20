/* Host test of the symbol resolver against the local LV2 4.84 CEX dump:
 *   gcc -O2 -o test_syms test_syms.c && ./test_syms ../../../../re/lv2_484CEX.bin */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
typedef unsigned char u8; typedef unsigned short u16; typedef unsigned int u32; typedef unsigned long long u64;
typedef signed char s8; typedef short s16; typedef int s32; typedef long long s64;
#define RT_HOST_TYPES
#include "../syms.c"

static u8 *img;
static long nrd;
static u64 dump_rd(u64 off)
{
	nrd++;
	u64 v = 0;
	for (int i = 0; i < 8; i++)
		v = v << 8 | img[off + i];
	return v;
}

int main(int argc, char **argv)
{
	FILE *f = fopen(argv[1], "rb");
	img = malloc(SYM_SPACE + 64);
	memset(img, 0, SYM_SPACE + 64);
	if (!f || fread(img, 1, SYM_SPACE, f) != SYM_SPACE) { puts("dump?"); return 1; }
	struct sym_set b, r;
	int fails = 0;
	sym_builtin_484(&b);
	int v = sym_verify(dump_rd, &b);
	printf("verify built-in 4.84: %d (%ld reads)\n", v, nrd);
	fails += v != 0;
	nrd = 0;
	clock_t t0 = clock();
	int e = sym_resolve(dump_rd, &r);
	printf("full search: %d, %ld reads, %.2f s\n", e, nrd, (double)(clock() - t0) / CLOCKS_PER_SEC);
	fails += e != 0;
	for (int i = 0; i < SYM_N; i++)
		if (r.sym[i] != b.sym[i]) { printf("  sym %d: %llx != %llx\n", i, r.sym[i], b.sym[i]); fails++; }
	for (int p = 0; p < 32 && p < (int)(sizeof r.hit / 8); p++)
		if (r.hit[p] != b.hit[p] && b.hit[p]) { printf("  hit %d differs\n", p); fails++; }
	/* a firmware where one function differs: must refuse, not guess */
	u64 at = b.hit[5] + 8;
	img[at] ^= 0x04;   /* opcode bit: never masked */
	e = sym_resolve(dump_rd, &r);
	printf("one pattern broken: %d (must be < 0)\n", e);
	fails += e >= 0;
	v = sym_verify(dump_rd, &b);
	printf("verify after the change: %d (must be < 0)\n", v);
	fails += v >= 0;
	img[at] ^= 0x04;   /* opcode bit: never masked */
	printf("%s\n", fails ? "FAILED" : "all checks passed");
	return fails != 0;
}
