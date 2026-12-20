/* Basic types for the chip-independent code (sta.c, net.c, mod.c). */
#ifndef WL_TYPES_H
#define WL_TYPES_H
typedef unsigned char u8;
typedef signed char s8;
typedef unsigned short u16;
typedef unsigned int u32;
typedef int s32;
typedef unsigned long long u64;
typedef long long s64;
typedef unsigned long size_t;
void *memset(void *d, int c, size_t n);   /* mod.c */
void *memcpy(void *d, const void *s, size_t n);
#endif
