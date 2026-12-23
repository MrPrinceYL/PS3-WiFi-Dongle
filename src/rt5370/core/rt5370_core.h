/* Public interface of the RT5370 core (rt5370_core.c). */
#ifndef RT5370_CORE_H
#define RT5370_CORE_H
#define RT5370_RX_ENTRIES 8
/* firmware: the 4096-byte RT3070+ half of rt2870.bin; before rt5370_probe */
int rt5370_load_firmware(struct rt2x00_dev *d, const u8 *fw, unsigned int len);
int rt5370_probe(struct rt2x00_dev *d);
int rt5370_enable_radio(struct rt2x00_dev *d);
int rt5370_set_channel(struct rt2x00_dev *d, int channel);
void rt5370_link(struct rt2x00_dev *d, int rssi);
void rt5370_set_mac(struct rt2x00_dev *d, const u8 *mac);
void rt5370_get_eeprom_mac(struct rt2x00_dev *d, u8 *mac);
void rt5370_set_bssid(struct rt2x00_dev *d, const u8 *bssid);
void rt5370_set_filter(struct rt2x00_dev *d, unsigned int fif);
#define RT5370_WCID_AP 33 /* WCID_START in rt2800: below are the shared-key entries */
void rt5370_set_key(struct rt2x00_dev *d, int pairwise, unsigned int wcid, unsigned int keyidx,
                    const u8 *mac, const u8 *key);
#endif
