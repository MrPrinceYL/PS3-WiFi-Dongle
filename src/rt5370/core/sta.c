/*
 * 802.11 station for the RT5370: probe, open authentication, association,
 * WPA2-PSK 4-way handshake (IEEE 802.11-2020 12.7.6) and group key update,
 * CCMP done by the hardware (keys via rt5370_set_key).
 */
#include "linux_shim.h"
#include "rt5370_core.h"
#include "wpa_crypto.h"
#include "sta.h"

#define FC_PROBE_REQ 0x0040
#define FC_PROBE_RESP 0x0050
#define FC_AUTH 0x00B0
#define FC_ASSOC_REQ 0x0000
#define FC_ASSOC_RESP 0x0010
#define FC_DEAUTH 0x00C0
#define FC_DISASSOC 0x00A0

unsigned int rt5370_sta_rx_self, rt5370_sta_self_fc, rt5370_sta_last_deauth;
static const u8 rates_ie[] = {1, 8, 0x82, 0x84, 0x8b, 0x96, 0x0c, 0x12, 0x18, 0x24, 50, 4, 0x30, 0x48, 0x60, 0x6c};
static const u8 llc_snap[6] = {0xaa, 0xaa, 0x03, 0, 0, 0};
static const u8 bcast[6] = {0xff, 0xff, 0xff, 0xff, 0xff, 0xff};
static u8 txb[2400];

struct rxf { const u8 *fr; unsigned int len, hl; u32 rxd; u16 fc; s8 rssi; };

static int eq(const u8 *a, const u8 *b, unsigned int n)
{
	while (n--)
		if (*a++ != *b++)
			return 0;
	return 1;
}

static void put16le(u8 *p, unsigned int v) { p[0] = (u8)v; p[1] = (u8)(v >> 8); }
static void put16be(u8 *p, unsigned int v) { p[0] = (u8)(v >> 8); p[1] = (u8)v; }
static unsigned int get16le(const u8 *p) { return p[0] | p[1] << 8; }
static unsigned int get16be(const u8 *p) { return p[0] << 8 | p[1]; }

static unsigned int mgmt_hdr(u8 *p, unsigned int fc, const u8 *da, const u8 *sa, const u8 *bssid)
{
	put16le(p, fc);
	put16le(p + 2, 0x013a);
	memcpy(p + 4, da, 6);
	memcpy(p + 10, sa, 6);
	memcpy(p + 16, bssid, 6);
	put16le(p + 22, 0);
	return 24;
}

/* next received frame (decoded RXINFO/RXWI/RXD), 0 or <0 on timeout */
static int rx_next(struct rt2x00_dev *d, struct rxf *f, unsigned int ms)
{
	int n;
	const u8 *b = rt5370_rx(d, ms, &n);
	if (n < 0)
		return n;
	if (n < 24)
		return -5;
	unsigned int plen = get16le(b), mpdu = (b[6] | b[7] << 8) & 0xFFF;
	if (4 + plen + 4 > (unsigned int)n || 20 + mpdu > 4 + plen || mpdu < 10)
		return -5;
	const u8 *r = b + 4 + plen;
	f->rxd = (u32)r[0] | r[1] << 8 | r[2] << 16 | (u32)r[3] << 24;
	f->fr = b + 20;
	f->len = mpdu;
	f->fc = (u16)get16le(f->fr);
	f->rssi = (s8)b[12];
	f->hl = 24 + (((f->fc & 0x0C) == 0x08 && (f->fc & 0x80)) ? 2 : 0);
	if ((f->rxd & 0x4000) && (f->hl & 3)) {   /* RXD_W0_L2PAD: 2 bytes after the header */
		f->hl += 2;
		f->len += 2;
	}
	return 0;
}

/* waits for a management frame of type fc addressed to us (from bssid unless NULL) */
static int wait_mgmt(struct rt2x00_dev *d, struct rt5370_sta *s, unsigned int fc, const u8 *from,
                     unsigned int ms, struct rxf *f)
{
	unsigned long long end = rt5370_time_us() + ms * 1000ULL;
	for (;;) {
		unsigned long long now = rt5370_time_us();
		if (now >= end)
			return -110;
		if (rx_next(d, f, (unsigned int)((end - now) / 1000) + 1))
			continue;
		s->rx_frames++;
		if ((f->fc & 0xFC) == fc && f->len >= 24 && eq(f->fr + 4, s->me, 6) && (!from || eq(f->fr + 10, from, 6)))
			return 0;
	}
}

static const u8 *find_ie(const u8 *p, unsigned int len, u8 id)
{
	for (unsigned int i = 0; i + 2 <= len && i + 2 + p[i + 1] <= len; i += 2 + p[i + 1])
		if (p[i] == id)
			return p + i;
	return 0;
}

/* ---- EAPOL-Key (offsets inside the EAPOL frame) ---- */
#define EK_INFO 5
#define EK_REPLAY 9
#define EK_NONCE 17
#define EK_MIC 81
#define EK_DLEN 97
#define EK_DATA 99

static void eapol_mic(const u8 *kck, const u8 *k, unsigned int len, u8 out[16])
{
	static u8 tmp[512];
	u8 h[20];
	memcpy(tmp, k, len);
	memset(tmp + EK_MIC, 0, 16);
	const wc_u8 *p[1] = {tmp};
	wc_hmac_sha1(kck, 16, p, &len, 1, h);
	memcpy(out, h, 16);
}

static int send_eapol(struct rt2x00_dev *d, struct rt5370_sta *s, u8 ver, unsigned int info, const u8 *replay,
                      const u8 *nonce, const u8 *data, unsigned int dlen)
{
	u8 *p = txb;
	unsigned int h = mgmt_hdr(p, 0x0108, s->bssid, s->me, s->bssid);  /* data, ToDS */
	memcpy(p + h, llc_snap, 6);
	put16be(p + h + 6, 0x888e);
	u8 *k = p + h + 8;
	unsigned int klen = EK_DATA + dlen;
	memset(k, 0, klen);
	k[0] = ver;
	k[1] = 3;
	put16be(k + 2, klen - 4);
	k[4] = 2;  /* RSN key descriptor */
	put16be(k + EK_INFO, info);
	memcpy(k + EK_REPLAY, replay, 8);
	if (nonce)
		memcpy(k + EK_NONCE, nonce, 32);
	put16be(k + EK_DLEN, dlen);
	memcpy(k + EK_DATA, data, dlen);
	eapol_mic(s->ptk, k, klen, k + EK_MIC);
	return rt5370_tx(d, p, h + 8 + klen, RT5370_TX_ACK, 0, 0, 0);
}

/* EAPOL-Key frame for us from the AP, or <0 */
static int wait_eapol(struct rt2x00_dev *d, struct rt5370_sta *s, unsigned int ms, const u8 **key, unsigned int *klen)
{
	unsigned long long end = rt5370_time_us() + ms * 1000ULL;
	struct rxf f;
	for (;;) {
		unsigned long long now = rt5370_time_us();
		if (now >= end)
			return -110;
		if (rx_next(d, &f, (unsigned int)((end - now) / 1000) + 1))
			continue;
		if ((f.fc & 0x0C) != 0x08 || !eq(f.fr + 4, s->me, 6) || f.len < f.hl + 8 + EK_DATA)
			continue;
		const u8 *l = f.fr + f.hl;
		if (!eq(l, llc_snap, 6) || get16be(l + 6) != 0x888e || l[9] != 3)
			continue;
		*key = l + 8;
		*klen = 4 + get16be(l + 10);
		if (*klen > f.len - f.hl - 8)
			continue;
		return 0;
	}
}

/* GTK KDE from decrypted key data: dd len 00-0f-ac 01 keyid rsvd gtk */
static int take_gtk(struct rt5370_sta *s, const u8 *kd, unsigned int len)
{
	for (unsigned int i = 0; i + 2 <= len && kd[i]; i += 2 + kd[i + 1]) {
		unsigned int l = kd[i + 1];
		if (kd[i] == 0xdd && l >= 6 + 16 && kd[i + 2] == 0 && kd[i + 3] == 0x0f && kd[i + 4] == 0xac && kd[i + 5] == 1) {
			s->gtk_id = kd[i + 6] & 3;
			memcpy(s->gtk, kd + i + 8, 16);
			return 0;
		}
	}
	return -1;
}

static int unwrap_keydata(struct rt5370_sta *s, const u8 *k, u8 *out, unsigned int *olen)
{
	unsigned int dl = get16be(k + EK_DLEN);
	if (dl < 24 || dl > 256 || dl % 8)
		return -1;
	if (wc_aes_unwrap(s->ptk + 16, k + EK_DATA, dl, out))
		return -1;
	*olen = dl - 8;
	return 0;
}

static void set_bssid_regs(struct rt2x00_dev *d, const u8 *b) { rt5370_set_bssid(d, b); }

int rt5370_sta_connect(struct rt2x00_dev *d, struct rt5370_sta *s, const u8 *ssid, unsigned int ssid_len,
                       unsigned int channel, const char *pass)
{
	struct rxf f;
	u8 *p = txb;
	unsigned int n;
	int r;

	if (ssid_len > 32)
		return -22;
	u8 me[6];
	memcpy(me, s->me, 6);
	memset(s, 0, sizeof *s);
	memcpy(s->ssid, ssid, ssid_len);
	s->ssid_len = (u8)ssid_len;
	s->channel = (u8)channel;
	if (me[0] | me[1] | me[2] | me[3] | me[4] | me[5])
		memcpy(s->me, me, 6);
	else
		rt5370_get_eeprom_mac(d, s->me);
	rt5370_set_mac(d, s->me);
	if ((r = rt5370_set_channel(d, (int)channel)))
		return r;
	wc_wpa_psk(pass, ssid, ssid_len, s->pmk);

	/* probe */
	r = -1;
	for (int i = 0; i < 4 && r; i++) {
		n = mgmt_hdr(p, FC_PROBE_REQ, bcast, s->me, bcast);
		p[n++] = 0; p[n++] = (u8)ssid_len; memcpy(p + n, ssid, ssid_len); n += ssid_len;
		memcpy(p + n, rates_ie, sizeof rates_ie); n += sizeof rates_ie;
		p[n++] = 3; p[n++] = 1; p[n++] = (u8)channel;
		rt5370_tx(d, p, n, 0, 0, 0, 0);
		for (unsigned long long end = rt5370_time_us() + 300000; r && rt5370_time_us() < end;) {
			if (wait_mgmt(d, s, FC_PROBE_RESP, 0, 300, &f))
				break;
			const u8 *e = find_ie(f.fr + 36, f.len - 36, 0);
			if (e && e[1] == ssid_len && eq(e + 2, ssid, ssid_len))
				r = 0;
		}
	}
	if (r)
		return STA_ERR_PROBE;
	memcpy(s->bssid, f.fr + 16, 6);
	s->rssi = f.rssi;
	const u8 *rsn = find_ie(f.fr + 36, f.len - 36, 48);
	/* need RSN with CCMP pairwise and PSK; group cipher is taken over as announced (CCMP only here) */
	static const u8 ccmp[4] = {0, 0x0f, 0xac, 4};
	if (!rsn || rsn[1] < 18 || !eq(rsn + 4, ccmp, 4))
		return STA_ERR_CIPHER;
	static const u8 my_rsn[22] = {48, 20, 1, 0, 0, 0x0f, 0xac, 4, 1, 0, 0, 0x0f, 0xac, 4, 1, 0, 0, 0x0f, 0xac, 2, 0, 0};
	memcpy(s->rsn_ie, my_rsn, 22);
	set_bssid_regs(d, s->bssid);

	/* open system authentication */
	r = -1;
	for (int i = 0; i < 3 && r; i++) {
		n = mgmt_hdr(p, FC_AUTH, s->bssid, s->me, s->bssid);
		put16le(p + n, 0); put16le(p + n + 2, 1); put16le(p + n + 4, 0);
		rt5370_tx(d, p, n + 6, RT5370_TX_ACK, 0, 0, 0);
		if (!wait_mgmt(d, s, FC_AUTH, s->bssid, 500, &f) && f.len >= 30 && get16le(f.fr + 26) == 2)
			r = (int)(s->status = (u16)get16le(f.fr + 28));
	}
	if (r)
		return STA_ERR_AUTH;

	/* association */
	r = -1;
	for (int i = 0; i < 3 && r; i++) {
		n = mgmt_hdr(p, FC_ASSOC_REQ, s->bssid, s->me, s->bssid);
		put16le(p + n, 0x0431); put16le(p + n + 2, 10); n += 4;
		p[n++] = 0; p[n++] = (u8)ssid_len; memcpy(p + n, ssid, ssid_len); n += ssid_len;
		memcpy(p + n, rates_ie, sizeof rates_ie); n += sizeof rates_ie;
		memcpy(p + n, s->rsn_ie, 22); n += 22;
		rt5370_tx(d, p, n, RT5370_TX_ACK, 0, 0, 0);
		if (!wait_mgmt(d, s, FC_ASSOC_RESP, s->bssid, 500, &f) && f.len >= 30) {
			r = (int)(s->status = (u16)get16le(f.fr + 26));
			s->aid = (u16)(get16le(f.fr + 28) & 0x3fff);
		}
	}
	if (r)
		return STA_ERR_ASSOC;

	/* 4-way handshake */
	const u8 *k;
	unsigned int klen;
	u8 snonce[32], kd[256];
	if (wait_eapol(d, s, 2000, &k, &klen) || (get16be(k + EK_INFO) & 0x01C8) != 0x0088)
		return STA_ERR_MSG1;   /* expect ack + pairwise, no MIC */
	rt5370_random(snonce, 32);
	wc_ptk(s->pmk, s->bssid, s->me, k + EK_NONCE, snonce, s->ptk);
	u8 ver = k[0], replay[8];
	memcpy(replay, k + EK_REPLAY, 8);
	send_eapol(d, s, ver, 0x010a, replay, snonce, s->rsn_ie, 22);
	unsigned long long end = rt5370_time_us() + 2000000;
	for (;;) {
		if (rt5370_time_us() >= end)
			return STA_ERR_MSG3;
		if (wait_eapol(d, s, 500, &k, &klen))
			continue;
		unsigned int info = get16be(k + EK_INFO);
		if ((info & 0x0148) == 0x0148)   /* MIC + install + pairwise: message 3 */
			break;
		if ((info & 0x01C8) == 0x0088) { /* message 1 repeated: answer it again */
			memcpy(replay, k + EK_REPLAY, 8);
			wc_ptk(s->pmk, s->bssid, s->me, k + EK_NONCE, snonce, s->ptk);
			send_eapol(d, s, ver, 0x010a, replay, snonce, s->rsn_ie, 22);
		}
	}
	u8 mic[16];
	eapol_mic(s->ptk, k, klen, mic);
	if (!eq(mic, k + EK_MIC, 16))
		return STA_ERR_MIC;   /* wrong passphrase */
	if (unwrap_keydata(s, k, kd, &n) || take_gtk(s, kd, n))
		return STA_ERR_KEYDATA;
	memcpy(replay, k + EK_REPLAY, 8);
	send_eapol(d, s, ver, 0x030a, replay, 0, 0, 0);
	rt5370_udelay(20000);   /* message 4 leaves unencrypted before the keys are active */
	rt5370_set_key(d, 1, RT5370_WCID_AP, 0, s->bssid, s->ptk + 32);
	rt5370_set_key(d, 0, 0, s->gtk_id, bcast, s->gtk);
	s->pn = 1;
	s->connected = 1;
	return 0;
}

int rt5370_sta_send_eth(struct rt2x00_dev *d, struct rt5370_sta *s, const u8 *eth, unsigned int len)
{
	if (!s->connected)
		return -107;
	if (len < 14 || len - 14 + 32 > sizeof txb)
		return -22;
	u8 *p = txb;
	unsigned int h = mgmt_hdr(p, 0x4108, s->bssid, s->me, eth);   /* data, ToDS, protected; addr3 = DA */
	memcpy(p + 10, eth + 6, 6);                                      /* SA */
	memcpy(p + h, llc_snap, 6);
	memcpy(p + h + 6, eth + 12, 2);
	memcpy(p + h + 8, eth + 14, len - 14);
	u64 pn = s->pn++;
	u32 iv = (u32)(pn & 0xFF) | (u32)((pn >> 8) & 0xFF) << 8 | 0x20u << 24;  /* PN0 PN1 rsvd ExtIV|key 0 */
	u32 eiv = (u32)(pn >> 16);
	s->tx_eth++;
	return rt5370_tx(d, p, h + 8 + len - 14, RT5370_TX_ACK | RT5370_TX_FAST, RT5370_WCID_AP, iv, eiv); /* always unicast to the AP */
}

/* group key handshake message 1 -> install GTK, answer message 2 */
static void group_rekey(struct rt2x00_dev *d, struct rt5370_sta *s, const u8 *k, unsigned int klen)
{
	u8 mic[16], kd[256];
	unsigned int n;
	eapol_mic(s->ptk, k, klen, mic);
	if (!eq(mic, k + EK_MIC, 16) || unwrap_keydata(s, k, kd, &n) || take_gtk(s, kd, n))
		return;
	send_eapol(d, s, k[0], 0x0302, k + EK_REPLAY, 0, 0, 0);   /* MIC | secure | ver 2, group */
	rt5370_set_key(d, 0, 0, s->gtk_id, bcast, s->gtk);
	s->rekeys++;
}

int rt5370_sta_recv_eth(struct rt2x00_dev *d, struct rt5370_sta *s, u8 *out, unsigned int maxlen,
                        unsigned int ms)
{
	unsigned long long end = rt5370_time_us() + ms * 1000ULL;
	struct rxf f;
	for (;;) {
		unsigned long long now = rt5370_time_us();
		if (now >= end)
			return -110;
		if (rx_next(d, &f, (unsigned int)((end - now) / 1000) + 1))
			continue;
		s->rx_frames++;
		if (f.len >= 16 && (f.fc & 0x0C) != 0x04 && eq(f.fr + 10, s->me, 6)) {
			rt5370_sta_rx_self++;    /* our address as transmitter: another radio */
			rt5370_sta_self_fc = f.fc;
		}
		if ((f.fc & 0xFC) == FC_DEAUTH || (f.fc & 0xFC) == FC_DISASSOC) {
			if (eq(f.fr + 10, s->bssid, 6) && eq(f.fr + 4, s->me, 6)) {
				s->deauth = (u32)(f.fc & 0xF0) << 16 | (f.len >= 26 ? get16le(f.fr + 24) : 0);
				rt5370_sta_last_deauth = s->deauth;
				s->connected = 0;
				return -104;
			}
			continue;
		}
		/* data from the AP (FromDS), not null data, decrypted by the hardware or EAPOL */
		if ((f.fc & 0x0C) != 0x08 || (f.fc & 0x0300) != 0x0200 || (f.fc & 0x40) || !eq(f.fr + 10, s->bssid, 6))
			continue;
		if (!(f.fr[4] & 1) && !eq(f.fr + 4, s->me, 6))
			continue;   /* unicast for another station */
		if ((f.fr[4] & 1) && eq(f.fr + 16, s->me, 6))
			continue;   /* our own broadcast relayed back by the AP */
		if (!(f.fr[4] & 1))
			s->rx_ucast++;
		if (f.fc & 0x4000 && !(f.rxd & 0x10000)) {
			s->rx_undec++;
			continue;   /* protected but not decrypted */
		}
		if (f.len < f.hl + 8)
			continue;
		const u8 *l = f.fr + f.hl;
		if (!eq(l, llc_snap, 6))
			continue;
		unsigned int type = get16be(l + 6);
		if (f.fc & 0x4000 && !(f.rxd & 0x10000))
			continue;   /* protected but not decrypted */
		if (type == 0x888e && (f.fc & 0x4000)) {
			unsigned int klen = 4 + get16be(l + 10);
			if (l[9] == 3 && klen <= f.len - f.hl - 8 && !(get16be(l + 8 + EK_INFO) & 0x0008))
				group_rekey(d, s, l + 8, klen);
			continue;
		}
		if (!(f.fc & 0x4000))
			continue;   /* only accept encrypted data once connected */
		unsigned int plen = f.len - f.hl - 8;
		if (14 + plen > maxlen)
			return -90;
		memcpy(out, f.fr + 4, 6);        /* DA = addr1 */
		memcpy(out + 6, f.fr + 16, 6);   /* SA = addr3 */
		memcpy(out + 12, l + 6, 2);
		memcpy(out + 14, l + 8, plen);
		s->rx_eth++;
		if (f.fr[4] & 1)
			s->rx_mcast_ok++;
		return (int)(14 + plen);
	}
}

void rt5370_sta_disconnect(struct rt2x00_dev *d, struct rt5370_sta *s)
{
	if (s->connected) {
		unsigned int n = mgmt_hdr(txb, FC_DEAUTH, s->bssid, s->me, s->bssid);
		put16le(txb + n, 3);   /* reason: station is leaving */
		rt5370_tx(d, txb, n + 2, RT5370_TX_ACK, 0, 0, 0);
	}
	s->connected = 0;
}

/* IEs a scan entry keeps: what netctl needs to show and join a network. Vendor IEs only
 * for WPA and WMM (00:50:F2 type 1/2); WPS and the like would crowd out other networks. */
static int scan_keep_ie(const u8 *ie)
{
	switch (ie[0]) {
	case 0: case 1: case 3: case 6: case 7: case 42: case 45: case 48: case 50: case 61:
		return 1;
	case 221:
		return ie[1] >= 4 && ie[2] == 0x00 && ie[3] == 0x50 && ie[4] == 0xF2 && (ie[5] == 1 || ie[5] == 2);
	}
	return 0;
}

/* stores one beacon / probe response with the IEs netctl needs */
static unsigned int scan_store(const struct rxf *f, unsigned int cur_ch, struct rt5370_bss *out,
                               unsigned int n, unsigned int max)
{
	const u8 *b = f->fr + 24;
	unsigned int blen = f->len - 24;
	const u8 *ds = find_ie(b + 12, blen - 12, 3);
	unsigned int i;
	for (i = 0; i < n; i++)
		if (eq(out[i].bssid, f->fr + 16, 6))
			break;
	if (i == n) {
		if (n == max)
			return n;
		n++;
	} else if ((f->fc & 0xFC) == 0x80 && (u8)out[i].rssi <= (u8)f->rssi) {   /* raw: lower = stronger */
		return n;   /* keep what we have unless the new frame is stronger */
	}
	struct rt5370_bss *e = &out[i];
	memcpy(e->bssid, f->fr + 16, 6);
	e->rssi = f->rssi;
	e->channel = (u8)(ds && ds[1] >= 1 ? ds[2] : cur_ch);
	memcpy(e->body, b, 12);   /* TSF, beacon interval, capability */
	unsigned int keep = 12;
	for (unsigned int k = 12; k + 2 <= blen && k + 2 + b[k + 1] <= blen; k += 2 + b[k + 1])
		if (scan_keep_ie(b + k) && keep + 2 + b[k + 1] <= RT5370_BSS_BODY) {
			memcpy(e->body + keep, b + k, 2 + b[k + 1]);
			keep += 2 + b[k + 1];
		}
	e->blen = (u16)keep;
	return n;
}

unsigned int rt5370_scan(struct rt2x00_dev *d, const u8 *me, const u8 *ssid, unsigned int ssid_len,
                         const u8 *chans, unsigned int nch, unsigned int dwell_ms, int hop,
                         struct rt5370_bss *out, unsigned int max)
{
	struct rxf f;
	unsigned int n = 0;
	if (ssid_len > 32)
		ssid_len = 0;
	for (unsigned int c = 0; c < nch; c++) {
		if (hop && rt5370_set_channel(d, chans[c]))
			continue;
		u8 *p = txb;
		unsigned int k = mgmt_hdr(p, FC_PROBE_REQ, bcast, me, bcast);
		p[k++] = 0; p[k++] = (u8)ssid_len; memcpy(p + k, ssid, ssid_len); k += ssid_len;
		memcpy(p + k, rates_ie, sizeof rates_ie); k += sizeof rates_ie;
		p[k++] = 3; p[k++] = 1; p[k++] = chans[c];
		rt5370_tx(d, p, k, 0, 0, 0, 0);
		unsigned long long end = rt5370_time_us() + dwell_ms * 1000ULL;
		for (;;) {
			unsigned long long now = rt5370_time_us();
			if (now >= end)
				break;
			if (rx_next(d, &f, (unsigned int)((end - now) / 1000) + 1))
				continue;
			unsigned int fc = f.fc & 0xFC;
			if ((fc != 0x80 && fc != 0x50) || f.len < 36)
				continue;
			if (fc == 0x50 && !eq(f.fr + 4, me, 6))
				continue;   /* probe response for someone else */
			if (ssid_len) {
				const u8 *e = find_ie(f.fr + 36, f.len - 36, 0);
				if (!e || e[1] != ssid_len || !eq(e + 2, ssid, ssid_len))
					continue;
			}
			n = scan_store(&f, chans[c], out, n, max);
		}
	}
	return n;
}
