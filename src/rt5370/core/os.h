/* Platform services for the chip backends (hw_*.c) and the station code (sta.c).
 * Implemented by the PS3 kernel module (src/rt5370/mod/mod.c: usbd pipes, timebase). */
#ifndef WL_OS_H
#define WL_OS_H
#define OS_TXBUF 0x1000   /* bytes per TX slot */
/* Synchronous control transfer on the default pipe; type 0xC0 = vendor IN, 0x40 = vendor OUT.
 * At most 512 bytes. Returns 0 on success. */
int os_ctrl(unsigned int type, unsigned int req, unsigned int value, unsigned int index,
            void *buf, unsigned int len);
void os_udelay(unsigned int us);
/* level 1 info, 2 warning, 3 error; what is a literal */
void os_log(int level, const char *what, unsigned int a, unsigned int b);
unsigned long long os_time_us(void);
void os_random(unsigned char *buf, unsigned int n);
/* Bulk endpoints of the attached dongle: address of the first bulk IN in *in_ep, the
 * numbers (without direction bit) of up to max bulk OUTs in out. Returns the OUT count. */
int os_endpoints(unsigned char *in_ep, unsigned char *out, int max);
/* Asynchronous TX ring: os_tx_buf returns the next slot (OS_TXBUF bytes, DMA-capable),
 * waiting for it if it is still in flight; 0 on error. os_tx_submit sends len bytes of
 * that slot to bulk-out endpoint number ep. */
unsigned char *os_tx_buf(void);
int os_tx_submit(unsigned int ep, unsigned int len);
/* Next bulk-in transfer from endpoint address ep; *len = bytes or <0 error/timeout.
 * The buffer stays valid until the next call. */
const unsigned char *os_rx(unsigned int ep, unsigned int ms, int *len);
#endif
