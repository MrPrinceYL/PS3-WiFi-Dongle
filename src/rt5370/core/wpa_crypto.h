/* WPA2-PSK key handling primitives (freestanding C, no allocation). */
#ifndef WPA_CRYPTO_H
#define WPA_CRYPTO_H
typedef unsigned char wc_u8;
typedef unsigned int wc_u32;

void wc_sha1(const wc_u8 *const *parts, const unsigned int *lens, int n, wc_u8 out[20]);
void wc_hmac_sha1(const wc_u8 *key, unsigned int klen, const wc_u8 *const *parts, const unsigned int *lens, int n,
                  wc_u8 out[20]);
/* PSK = PBKDF2-HMAC-SHA1(passphrase, ssid, 4096, 32) */
void wc_wpa_psk(const char *pass, const wc_u8 *ssid, unsigned int ssid_len, wc_u8 pmk[32]);
/* IEEE 802.11 PRF-n: label, then data, n bytes out */
void wc_prf(const wc_u8 *key, unsigned int klen, const char *label, const wc_u8 *data, unsigned int dlen,
            wc_u8 *out, unsigned int n);
/* PTK (48 bytes: KCK 16, KEK 16, TK 16) from PMK, both MACs and nonces */
void wc_ptk(const wc_u8 pmk[32], const wc_u8 aa[6], const wc_u8 spa[6], const wc_u8 anonce[32],
            const wc_u8 snonce[32], wc_u8 ptk[48]);
/* RFC 3394 AES key unwrap with a 128-bit KEK; in is (n+1)*8 bytes, out n*8. Returns 0 if the IV checks. */
int wc_aes_unwrap(const wc_u8 kek[16], const wc_u8 *in, unsigned int inlen, wc_u8 *out);
/* RFC 3394 key wrap (used for the self-test) */
void wc_aes_wrap(const wc_u8 kek[16], const wc_u8 *in, unsigned int inlen, wc_u8 *out);
/* 0 if all known-answer tests pass, else the number of the failing test */
int wc_selftest(void);
#endif
