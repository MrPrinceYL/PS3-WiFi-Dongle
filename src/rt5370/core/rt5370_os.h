/* Platform services the RT5370 core needs. Implemented by the PS3 kernel
 * payload (control pipe via usbd) and by the PC test harness (mailbox). */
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
/* Bulk TX of one 802.11 frame (see mod.c tx_frame for flags/wcid/iv). 0 on success. */
int rt5370_tx(struct rt2x00_dev *d, const unsigned char *frame, unsigned int len, unsigned int flags,
              unsigned int wcid, unsigned int iv, unsigned int eiv);
#define RT5370_TX_ACK 1
#define RT5370_TX_FAST 4   /* OFDM 54 Mbit/s, the chip falls back per retry (LG_FBK_CFG) */
/* Next raw RX transfer (RXINFO + RXWI + frame + RXD); *len = bytes or <0 error/timeout.
 * The buffer stays valid until the next call. */
const unsigned char *rt5370_rx(struct rt2x00_dev *d, unsigned int ms, int *len);
unsigned long long rt5370_time_us(void);
void rt5370_random(unsigned char *buf, unsigned int n);
#endif
