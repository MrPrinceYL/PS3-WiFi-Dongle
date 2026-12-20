/* Platform services the RT5370 core (rt5370_core.c) needs. Implemented by the backend
 * hw_rt5370.c on top of os.h, and by the PC test harness (src/rt5370/host, mailbox). */
#ifndef RT5370_OS_H
#define RT5370_OS_H
struct rt2x00_dev;
/* Synchronous control transfer; type 0xC0 = vendor IN, 0x40 = vendor OUT.
 * Returns 0 on success. */
int rt5370_ctrl(struct rt2x00_dev *d, unsigned int type, unsigned int req, unsigned int value,
                unsigned int index, void *buf, unsigned int len);
void rt5370_udelay(unsigned int us);
/* level 1 info, 2 warning, 3 error; what is a literal (may be dropped on targets without strings) */
void rt5370_log(struct rt2x00_dev *d, int level, const char *what, unsigned int a, unsigned int b);
#endif
