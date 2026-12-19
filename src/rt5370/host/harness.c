/* PC test harness: runs the RT5370 core against the PS3 driver mailbox.
 * Platform hooks forward to callbacks set from Python (tools/rthost.py). */
#include <unistd.h>
#include "../core/linux_shim.h"
#include "../core/rt5370_core.h"
#include "../core/wpa_crypto.h"

typedef int (*ctrl_cb)(unsigned int, unsigned int, unsigned int, unsigned int, void *, unsigned int);
typedef void (*log_cb)(int, const char *, unsigned int, unsigned int);
static ctrl_cb py_ctrl;
static log_cb py_log;
static struct rt2x00_dev dev;

void h_set_callbacks(ctrl_cb c, log_cb l) { py_ctrl = c; py_log = l; }
struct rt2x00_dev *h_dev(void) { return &dev; }

int rt5370_ctrl(struct rt2x00_dev *d, unsigned int type, unsigned int req, unsigned int value,
                unsigned int index, void *buf, unsigned int len)
{
	(void)d;
	return py_ctrl(type, req, value, index, buf, len);
}

void rt5370_udelay(unsigned int us) { (void)us; /* each register access already takes ~0.1 s */ }

void rt5370_log(struct rt2x00_dev *d, int level, const char *what, unsigned int a, unsigned int b)
{
	(void)d;
	py_log(level, what, a, b);
}

int h_probe(void) { return rt5370_probe(&dev); }
int h_enable_radio(void) { return rt5370_enable_radio(&dev); }
int h_set_channel(int ch) { return rt5370_set_channel(&dev, ch); }
void h_set_filter(unsigned int f) { rt5370_set_filter(&dev, f); }
void h_eeprom_mac(u8 *mac) { rt5370_get_eeprom_mac(&dev, mac); }
void h_set_mac(const u8 *mac) { rt5370_set_mac(&dev, mac); }
unsigned int h_chip(void) { return (unsigned int)dev.chip.rt << 16 | dev.chip.rev; }
unsigned int h_rf(void) { return dev.chip.rf; }
unsigned int h_ant(void) { return dev.default_ant.rx_chain_num << 8 | dev.default_ant.tx_chain_num; }
const u16 *h_eeprom(void) { return dev.eeprom; }
