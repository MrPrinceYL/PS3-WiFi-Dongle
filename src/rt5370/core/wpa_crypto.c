/*
 * SHA-1 (FIPS 180-4), HMAC (RFC 2104), PBKDF2 (RFC 8018), IEEE 802.11 PRF,
 * AES-128 (FIPS 197) and AES key wrap (RFC 3394) for the WPA2-PSK handshake.
 * Written for this project; small and table-light rather than fast.
 */
#include "wpa_crypto.h"

static void cpy(wc_u8 *d, const wc_u8 *s, unsigned int n) { while (n--) *d++ = *s++; }
static void zero(wc_u8 *d, unsigned int n) { while (n--) *d++ = 0; }
static wc_u32 rol(wc_u32 x, int n) { return x << n | x >> (32 - n); }

/* ---- SHA-1 ---- */
struct sha1 { wc_u32 h[5]; wc_u8 buf[64]; unsigned int used; unsigned long long total; };

static void sha1_block(struct sha1 *s, const wc_u8 *p)
{
	wc_u32 w[80], a = s->h[0], b = s->h[1], c = s->h[2], d = s->h[3], e = s->h[4];
	for (int i = 0; i < 16; i++)
		w[i] = (wc_u32)p[4 * i] << 24 | (wc_u32)p[4 * i + 1] << 16 | (wc_u32)p[4 * i + 2] << 8 | p[4 * i + 3];
	for (int i = 16; i < 80; i++)
		w[i] = rol(w[i - 3] ^ w[i - 8] ^ w[i - 14] ^ w[i - 16], 1);
	for (int i = 0; i < 80; i++) {
		wc_u32 f, k;
		if (i < 20) { f = (b & c) | (~b & d); k = 0x5A827999; }
		else if (i < 40) { f = b ^ c ^ d; k = 0x6ED9EBA1; }
		else if (i < 60) { f = (b & c) | (b & d) | (c & d); k = 0x8F1BBCDC; }
		else { f = b ^ c ^ d; k = 0xCA62C1D6; }
		wc_u32 t = rol(a, 5) + f + e + k + w[i];
		e = d; d = c; c = rol(b, 30); b = a; a = t;
	}
	s->h[0] += a; s->h[1] += b; s->h[2] += c; s->h[3] += d; s->h[4] += e;
}

static void sha1_init(struct sha1 *s)
{
	s->h[0] = 0x67452301; s->h[1] = 0xEFCDAB89; s->h[2] = 0x98BADCFE; s->h[3] = 0x10325476; s->h[4] = 0xC3D2E1F0;
	s->used = 0;
	s->total = 0;
}

static void sha1_add(struct sha1 *s, const wc_u8 *p, unsigned int n)
{
	s->total += n;
	while (n--) {
		s->buf[s->used++] = *p++;
		if (s->used == 64) {
			sha1_block(s, s->buf);
			s->used = 0;
		}
	}
}

static void sha1_end(struct sha1 *s, wc_u8 out[20])
{
	unsigned long long bits = s->total * 8;
	wc_u8 pad = 0x80, z = 0, len[8];
	sha1_add(s, &pad, 1);
	while (s->used != 56)
		sha1_add(s, &z, 1);
	for (int i = 0; i < 8; i++)
		len[i] = (wc_u8)(bits >> (56 - 8 * i));
	sha1_add(s, len, 8);
	for (int i = 0; i < 20; i++)
		out[i] = (wc_u8)(s->h[i / 4] >> (24 - 8 * (i % 4)));
}

void wc_sha1(const wc_u8 *const *parts, const unsigned int *lens, int n, wc_u8 out[20])
{
	struct sha1 s;
	sha1_init(&s);
	for (int i = 0; i < n; i++)
		sha1_add(&s, parts[i], lens[i]);
	sha1_end(&s, out);
}

void wc_hmac_sha1(const wc_u8 *key, unsigned int klen, const wc_u8 *const *parts, const unsigned int *lens, int n,
                  wc_u8 out[20])
{
	wc_u8 k[64], pad[64], inner[20];
	struct sha1 s;
	zero(k, 64);
	if (klen > 64) {
		const wc_u8 *p[1] = {key};
		wc_sha1(p, &klen, 1, k);
	} else {
		cpy(k, key, klen);
	}
	for (int i = 0; i < 64; i++)
		pad[i] = k[i] ^ 0x36;
	sha1_init(&s);
	sha1_add(&s, pad, 64);
	for (int i = 0; i < n; i++)
		sha1_add(&s, parts[i], lens[i]);
	sha1_end(&s, inner);
	for (int i = 0; i < 64; i++)
		pad[i] = k[i] ^ 0x5c;
	sha1_init(&s);
	sha1_add(&s, pad, 64);
	sha1_add(&s, inner, 20);
	sha1_end(&s, out);
}

void wc_wpa_psk(const char *pass, const wc_u8 *ssid, unsigned int ssid_len, wc_u8 pmk[32])
{
	unsigned int plen = 0;
	while (pass[plen])
		plen++;
	for (wc_u32 blk = 1; blk <= 2; blk++) {
		wc_u8 cnt[4] = {0, 0, 0, (wc_u8)blk}, u[20], t[20];
		const wc_u8 *p[2] = {ssid, cnt};
		unsigned int l[2] = {ssid_len, 4};
		wc_hmac_sha1((const wc_u8 *)pass, plen, p, l, 2, u);
		cpy(t, u, 20);
		for (int i = 1; i < 4096; i++) {
			const wc_u8 *q[1] = {u};
			unsigned int ql = 20;
			wc_hmac_sha1((const wc_u8 *)pass, plen, q, &ql, 1, u);
			for (int k = 0; k < 20; k++)
				t[k] ^= u[k];
		}
		cpy(pmk + 20 * (blk - 1), t, blk == 1 ? 20 : 12);
	}
}

void wc_prf(const wc_u8 *key, unsigned int klen, const char *label, const wc_u8 *data, unsigned int dlen,
            wc_u8 *out, unsigned int n)
{
	unsigned int llen = 0;
	while (label[llen])
		llen++;
	for (wc_u8 i = 0; n; i++) {
		wc_u8 z = 0, h[20];
		const wc_u8 *p[4] = {(const wc_u8 *)label, &z, data, &i};
		unsigned int l[4] = {llen, 1, dlen, 1};
		wc_hmac_sha1(key, klen, p, l, 4, h);
		unsigned int c = n < 20 ? n : 20;
		cpy(out, h, c);
		out += c;
		n -= c;
	}
}

static int lt(const wc_u8 *a, const wc_u8 *b, unsigned int n)
{
	for (unsigned int i = 0; i < n; i++)
		if (a[i] != b[i])
			return a[i] < b[i];
	return 0;
}

void wc_ptk(const wc_u8 pmk[32], const wc_u8 aa[6], const wc_u8 spa[6], const wc_u8 anonce[32],
            const wc_u8 snonce[32], wc_u8 ptk[48])
{
	wc_u8 d[76];
	int a_first = lt(aa, spa, 6), n_first = lt(anonce, snonce, 32);
	cpy(d, a_first ? aa : spa, 6);
	cpy(d + 6, a_first ? spa : aa, 6);
	cpy(d + 12, n_first ? anonce : snonce, 32);
	cpy(d + 44, n_first ? snonce : anonce, 32);
	wc_prf(pmk, 32, "Pairwise key expansion", d, 76, ptk, 48);
}

/* ---- AES-128 ---- */
static wc_u8 sbox[256], inv_sbox[256];

static wc_u8 xt(wc_u8 x) { return (wc_u8)(x << 1 ^ ((x & 0x80) ? 0x1b : 0)); }

static wc_u8 gmul(wc_u8 a, wc_u8 b)
{
	wc_u8 r = 0;
	while (b) {
		if (b & 1)
			r ^= a;
		a = xt(a);
		b >>= 1;
	}
	return r;
}

static void aes_tables(void)
{
	if (sbox[0] == 0x63)
		return;
	for (int i = 0; i < 256; i++) {
		wc_u8 inv = 0;  /* multiplicative inverse in GF(2^8), 0 -> 0 */
		for (int j = 1; j < 256 && i; j++)
			if (gmul((wc_u8)i, (wc_u8)j) == 1) { inv = (wc_u8)j; break; }
		wc_u8 s = inv;
		for (int k = 1; k < 5; k++)
			s ^= (wc_u8)(inv << k | inv >> (8 - k));
		s ^= 0x63;
		sbox[i] = s;
		inv_sbox[s] = (wc_u8)i;
	}
}

static void aes_expand(const wc_u8 key[16], wc_u8 rk[176])
{
	wc_u8 rcon = 1;
	cpy(rk, key, 16);
	for (int i = 16; i < 176; i += 4) {
		wc_u8 t[4] = {rk[i - 4], rk[i - 3], rk[i - 2], rk[i - 1]};
		if (i % 16 == 0) {
			wc_u8 u = t[0];
			t[0] = sbox[t[1]] ^ rcon; t[1] = sbox[t[2]]; t[2] = sbox[t[3]]; t[3] = sbox[u];
			rcon = xt(rcon);
		}
		for (int k = 0; k < 4; k++)
			rk[i + k] = rk[i - 16 + k] ^ t[k];
	}
}

static void aes_encrypt(const wc_u8 rk[176], wc_u8 b[16])
{
	for (int k = 0; k < 16; k++)
		b[k] ^= rk[k];
	for (int r = 1; r <= 10; r++) {
		wc_u8 t[16];
		for (int k = 0; k < 16; k++)     /* SubBytes + ShiftRows */
			t[k] = sbox[b[(k + 4 * (k % 4)) % 16]];
		for (int c = 0; c < 4 && r < 10; c++) {  /* MixColumns */
			wc_u8 *s = t + 4 * c, a0 = s[0], a1 = s[1], a2 = s[2], a3 = s[3];
			s[0] = xt(a0) ^ xt(a1) ^ a1 ^ a2 ^ a3;
			s[1] = a0 ^ xt(a1) ^ xt(a2) ^ a2 ^ a3;
			s[2] = a0 ^ a1 ^ xt(a2) ^ xt(a3) ^ a3;
			s[3] = xt(a0) ^ a0 ^ a1 ^ a2 ^ xt(a3);
		}
		for (int k = 0; k < 16; k++)
			b[k] = t[k] ^ rk[16 * r + k];
	}
}

static void aes_decrypt(const wc_u8 rk[176], wc_u8 b[16])
{
	for (int k = 0; k < 16; k++)
		b[k] ^= rk[160 + k];
	for (int r = 9; r >= 0; r--) {
		wc_u8 t[16];
		for (int k = 0; k < 16; k++)     /* InvShiftRows + InvSubBytes */
			t[(k + 4 * (k % 4)) % 16] = inv_sbox[b[k]];
		for (int k = 0; k < 16; k++)
			t[k] ^= rk[16 * r + k];
		for (int c = 0; c < 4 && r > 0; c++) {  /* InvMixColumns */
			wc_u8 *s = t + 4 * c, a0 = s[0], a1 = s[1], a2 = s[2], a3 = s[3];
			s[0] = gmul(a0, 14) ^ gmul(a1, 11) ^ gmul(a2, 13) ^ gmul(a3, 9);
			s[1] = gmul(a0, 9) ^ gmul(a1, 14) ^ gmul(a2, 11) ^ gmul(a3, 13);
			s[2] = gmul(a0, 13) ^ gmul(a1, 9) ^ gmul(a2, 14) ^ gmul(a3, 11);
			s[3] = gmul(a0, 11) ^ gmul(a1, 13) ^ gmul(a2, 9) ^ gmul(a3, 14);
		}
		cpy(b, t, 16);
	}
}

void wc_aes_wrap(const wc_u8 kek[16], const wc_u8 *in, unsigned int inlen, wc_u8 *out)
{
	wc_u8 rk[176], a[8], b[16];
	unsigned int n = inlen / 8;
	aes_tables();
	aes_expand(kek, rk);
	for (int i = 0; i < 8; i++)
		a[i] = 0xA6;
	cpy(out + 8, in, inlen);
	for (unsigned int j = 0; j < 6; j++)
		for (unsigned int i = 1; i <= n; i++) {
			cpy(b, a, 8);
			cpy(b + 8, out + 8 * i, 8);
			aes_encrypt(rk, b);
			unsigned int t = n * j + i;
			cpy(a, b, 8);
			a[7] ^= (wc_u8)t; a[6] ^= (wc_u8)(t >> 8); a[5] ^= (wc_u8)(t >> 16); a[4] ^= (wc_u8)(t >> 24);
			cpy(out + 8 * i, b + 8, 8);
		}
	cpy(out, a, 8);
}

int wc_aes_unwrap(const wc_u8 kek[16], const wc_u8 *in, unsigned int inlen, wc_u8 *out)
{
	wc_u8 rk[176], a[8], b[16];
	unsigned int n = inlen / 8 - 1;
	aes_tables();
	aes_expand(kek, rk);
	cpy(a, in, 8);
	cpy(out, in + 8, 8 * n);
	for (int j = 5; j >= 0; j--)
		for (unsigned int i = n; i >= 1; i--) {
			unsigned int t = n * (unsigned int)j + i;
			cpy(b, a, 8);
			b[7] ^= (wc_u8)t; b[6] ^= (wc_u8)(t >> 8); b[5] ^= (wc_u8)(t >> 16); b[4] ^= (wc_u8)(t >> 24);
			cpy(b + 8, out + 8 * (i - 1), 8);
			aes_decrypt(rk, b);
			cpy(a, b, 8);
			cpy(out + 8 * (i - 1), b + 8, 8);
		}
	for (int i = 0; i < 8; i++)
		if (a[i] != 0xA6)
			return -1;
	return 0;
}

static int eq(const wc_u8 *a, const wc_u8 *b, unsigned int n)
{
	while (n--)
		if (*a++ != *b++)
			return 0;
	return 1;
}

int wc_selftest(void)
{
	/* IEEE 802.11i Annex H.4: passphrase "password", SSID "IEEE" */
	static const wc_u8 psk_ok[32] = {0xf4, 0x2c, 0x6f, 0xc5, 0x2d, 0xf0, 0xeb, 0xef, 0x9e, 0xbb, 0x4b, 0x90, 0xb3,
		0x8a, 0x5f, 0x90, 0x2e, 0x83, 0xfe, 0x1b, 0x13, 0x5a, 0x70, 0xe2, 0x3a, 0xed, 0x76, 0x2e, 0x97, 0x10, 0xa1, 0x2e};
	/* RFC 3394 4.1 */
	static const wc_u8 kek[16] = {0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15};
	static const wc_u8 key[16] = {0x00, 0x11, 0x22, 0x33, 0x44, 0x55, 0x66, 0x77, 0x88, 0x99, 0xaa, 0xbb, 0xcc,
		0xdd, 0xee, 0xff};
	static const wc_u8 wrapped[24] = {0x1f, 0xa6, 0x8b, 0x0a, 0x81, 0x12, 0xb4, 0x47, 0xae, 0xf3, 0x4b, 0xd8, 0xfb,
		0x5a, 0x7b, 0x82, 0x9d, 0x3e, 0x86, 0x23, 0x71, 0xd2, 0xcf, 0xe5};
	/* FIPS 180 "abc" */
	static const wc_u8 abc_ok[20] = {0xa9, 0x99, 0x3e, 0x36, 0x47, 0x06, 0x81, 0x6a, 0xba, 0x3e, 0x25, 0x71, 0x78,
		0x50, 0xc2, 0x6c, 0x9c, 0xd0, 0xd8, 0x9d};
	wc_u8 out[32], w[24];
	const wc_u8 *p[1] = {(const wc_u8 *)"abc"};
	unsigned int l = 3;
	wc_sha1(p, &l, 1, out);
	if (!eq(out, abc_ok, 20))
		return 1;
	wc_wpa_psk("password", (const wc_u8 *)"IEEE", 4, out);
	if (!eq(out, psk_ok, 32))
		return 2;
	wc_aes_wrap(kek, key, 16, w);
	if (!eq(w, wrapped, 24))
		return 3;
	if (wc_aes_unwrap(kek, wrapped, 24, out) || !eq(out, key, 16))
		return 4;
	return 0;
}
