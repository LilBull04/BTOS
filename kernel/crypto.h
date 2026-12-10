/* BTOS — primitives cryptographiques écrites de zéro (pour TLS 1.3) */
#pragma once
#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>

/* SHA-256 */
typedef struct { uint32_t h[8]; uint8_t buf[64]; uint32_t len_lo, len_hi; int n; } sha256_t;
void sha256_init(sha256_t *c);
void sha256_update(sha256_t *c, const void *data, size_t len);
void sha256_final(sha256_t *c, uint8_t out[32]);
void sha256(const void *data, size_t len, uint8_t out[32]);

/* HMAC / HKDF (SHA-256) */
void hmac_sha256(const uint8_t *key, size_t klen, const void *msg, size_t mlen, uint8_t out[32]);
void hkdf_extract(const uint8_t *salt, size_t slen, const uint8_t *ikm, size_t ilen, uint8_t out[32]);
void hkdf_expand_label(const uint8_t secret[32], const char *label, const uint8_t *ctx, size_t clen, uint8_t *out, size_t olen);

/* X25519 (échange de clés) */
void x25519(uint8_t out[32], const uint8_t scalar[32], const uint8_t point[32]);
void x25519_base(uint8_t out[32], const uint8_t scalar[32]);

/* AEAD : chiffrement authentifié. Renvoie false si l'étiquette ne correspond pas. */
enum { AEAD_AES128_GCM, AEAD_CHACHA20_POLY1305 };
typedef struct { int alg; uint8_t key[32]; uint32_t rk[44]; uint8_t h[16]; } aead_t;
void aead_init(aead_t *a, int alg, const uint8_t *key);
void aead_seal(aead_t *a, const uint8_t nonce[12], const uint8_t *ad, size_t adlen,
               const uint8_t *in, size_t len, uint8_t *out /* len + 16 */);
bool aead_open(aead_t *a, const uint8_t nonce[12], const uint8_t *ad, size_t adlen,
               const uint8_t *in, size_t len /* avec l'étiquette */, uint8_t *out);

/* aléa */
void random_bytes(uint8_t *out, size_t n);
