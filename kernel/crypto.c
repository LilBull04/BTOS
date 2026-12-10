/* BTOS — cryptographie écrite de zéro, d'après les spécifications publiques :
 * SHA-256 (FIPS 180-4), HMAC (RFC 2104), HKDF (RFC 5869 / RFC 8446), X25519 (RFC 7748),
 * ChaCha20-Poly1305 (RFC 8439), AES-128-GCM (FIPS 197 / SP 800-38D). */
#include "crypto.h"

#ifdef CRYPTO_TEST
#include <string.h>
#else
#include "kernel.h"
#endif

static inline uint32_t ror(uint32_t x, int n) { return (x >> n) | (x << (32 - n)); }
static inline uint32_t rol(uint32_t x, int n) { return (x << n) | (x >> (32 - n)); }
static inline uint32_t be32(const uint8_t *p) { return (uint32_t)p[0] << 24 | p[1] << 16 | p[2] << 8 | p[3]; }
static inline void put_be32(uint8_t *p, uint32_t v) { p[0] = v >> 24; p[1] = v >> 16; p[2] = v >> 8; p[3] = v; }
static inline uint32_t le32(const uint8_t *p) { return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24; }
static inline void put_le32(uint8_t *p, uint32_t v) { p[0] = v; p[1] = v >> 8; p[2] = v >> 16; p[3] = v >> 24; }

/* ================================================================ SHA-256 */
static const uint32_t K256[64] = {
    0x428a2f98,0x71374491,0xb5c0fbcf,0xe9b5dba5,0x3956c25b,0x59f111f1,0x923f82a4,0xab1c5ed5,
    0xd807aa98,0x12835b01,0x243185be,0x550c7dc3,0x72be5d74,0x80deb1fe,0x9bdc06a7,0xc19bf174,
    0xe49b69c1,0xefbe4786,0x0fc19dc6,0x240ca1cc,0x2de92c6f,0x4a7484aa,0x5cb0a9dc,0x76f988da,
    0x983e5152,0xa831c66d,0xb00327c8,0xbf597fc7,0xc6e00bf3,0xd5a79147,0x06ca6351,0x14292967,
    0x27b70a85,0x2e1b2138,0x4d2c6dfc,0x53380d13,0x650a7354,0x766a0abb,0x81c2c92e,0x92722c85,
    0xa2bfe8a1,0xa81a664b,0xc24b8b70,0xc76c51a3,0xd192e819,0xd6990624,0xf40e3585,0x106aa070,
    0x19a4c116,0x1e376c08,0x2748774c,0x34b0bcb5,0x391c0cb3,0x4ed8aa4a,0x5b9cca4f,0x682e6ff3,
    0x748f82ee,0x78a5636f,0x84c87814,0x8cc70208,0x90befffa,0xa4506ceb,0xbef9a3f7,0xc67178f2,
};

static void sha256_block(sha256_t *c, const uint8_t *p) {
    uint32_t w[64], a, b, d, e, f, g, h, cc;
    for (int i = 0; i < 16; i++) w[i] = be32(p + 4 * i);
    for (int i = 16; i < 64; i++) {
        uint32_t s0 = ror(w[i - 15], 7) ^ ror(w[i - 15], 18) ^ (w[i - 15] >> 3);
        uint32_t s1 = ror(w[i - 2], 17) ^ ror(w[i - 2], 19) ^ (w[i - 2] >> 10);
        w[i] = w[i - 16] + s0 + w[i - 7] + s1;
    }
    a = c->h[0]; b = c->h[1]; cc = c->h[2]; d = c->h[3]; e = c->h[4]; f = c->h[5]; g = c->h[6]; h = c->h[7];
    for (int i = 0; i < 64; i++) {
        uint32_t t1 = h + (ror(e, 6) ^ ror(e, 11) ^ ror(e, 25)) + ((e & f) ^ (~e & g)) + K256[i] + w[i];
        uint32_t t2 = (ror(a, 2) ^ ror(a, 13) ^ ror(a, 22)) + ((a & b) ^ (a & cc) ^ (b & cc));
        h = g; g = f; f = e; e = d + t1; d = cc; cc = b; b = a; a = t1 + t2;
    }
    c->h[0] += a; c->h[1] += b; c->h[2] += cc; c->h[3] += d; c->h[4] += e; c->h[5] += f; c->h[6] += g; c->h[7] += h;
}

void sha256_init(sha256_t *c) {
    static const uint32_t iv[8] = { 0x6a09e667,0xbb67ae85,0x3c6ef372,0xa54ff53a,0x510e527f,0x9b05688c,0x1f83d9ab,0x5be0cd19 };
    memcpy(c->h, iv, sizeof iv);
    c->n = 0; c->len_lo = c->len_hi = 0;
}

void sha256_update(sha256_t *c, const void *data, size_t len) {
    const uint8_t *p = data;
    uint32_t old = c->len_lo;
    c->len_lo += len;
    if (c->len_lo < old) c->len_hi++;
    while (len) {
        if (c->n == 0 && len >= 64) { sha256_block(c, p); p += 64; len -= 64; continue; }
        int k = 64 - c->n; if ((size_t)k > len) k = len;
        memcpy(c->buf + c->n, p, k);
        c->n += k; p += k; len -= k;
        if (c->n == 64) { sha256_block(c, c->buf); c->n = 0; }
    }
}

void sha256_final(sha256_t *c, uint8_t out[32]) {
    uint32_t hi = (c->len_hi << 3) | (c->len_lo >> 29), lo = c->len_lo << 3;
    uint8_t pad = 0x80, z = 0, lenb[8];
    sha256_update(c, &pad, 1);
    while (c->n != 56) sha256_update(c, &z, 1);
    put_be32(lenb, hi); put_be32(lenb + 4, lo);
    sha256_update(c, lenb, 8);
    for (int i = 0; i < 8; i++) put_be32(out + 4 * i, c->h[i]);
}

void sha256(const void *data, size_t len, uint8_t out[32]) {
    sha256_t c; sha256_init(&c); sha256_update(&c, data, len); sha256_final(&c, out);
}

/* ================================================================ HMAC / HKDF */
void hmac_sha256(const uint8_t *key, size_t klen, const void *msg, size_t mlen, uint8_t out[32]) {
    uint8_t k[64] = {0}, pad[64], inner[32];
    if (klen > 64) sha256(key, klen, k); else memcpy(k, key, klen);
    sha256_t c;
    for (int i = 0; i < 64; i++) pad[i] = k[i] ^ 0x36;
    sha256_init(&c); sha256_update(&c, pad, 64); sha256_update(&c, msg, mlen); sha256_final(&c, inner);
    for (int i = 0; i < 64; i++) pad[i] = k[i] ^ 0x5c;
    sha256_init(&c); sha256_update(&c, pad, 64); sha256_update(&c, inner, 32); sha256_final(&c, out);
}

void hkdf_extract(const uint8_t *salt, size_t slen, const uint8_t *ikm, size_t ilen, uint8_t out[32]) {
    uint8_t zero[32] = {0};
    if (!salt) { salt = zero; slen = 32; }
    hmac_sha256(salt, slen, ikm, ilen, out);
}

void hkdf_expand_label(const uint8_t secret[32], const char *label, const uint8_t *ctx, size_t clen, uint8_t *out, size_t olen) {
    uint8_t info[300], t[32 + 300 + 1], prev[32];
    size_t ll = strlen(label), n = 0;
    info[n++] = olen >> 8; info[n++] = olen;
    info[n++] = 6 + ll;
    memcpy(info + n, "tls13 ", 6); n += 6;
    memcpy(info + n, label, ll); n += ll;
    info[n++] = clen;
    memcpy(info + n, ctx, clen); n += clen;
    size_t done = 0, plen = 0;
    for (uint8_t i = 1; done < olen; i++) {
        memcpy(t, prev, plen);
        memcpy(t + plen, info, n);
        t[plen + n] = i;
        hmac_sha256(secret, 32, t, plen + n + 1, prev);
        plen = 32;
        size_t k = olen - done < 32 ? olen - done : 32;
        memcpy(out + done, prev, k);
        done += k;
    }
}

/* ================================================================ X25519 */
/* Élément du corps GF(2^255 - 19) : 16 « membres » de 16 bits dans des entiers 64 bits signés. */
typedef int64_t fe[16];

static void fe_carry(fe o) {
    for (int i = 0; i < 16; i++) {
        int64_t c = o[i] >> 16;               /* décalage arithmétique = division par excès vers -inf */
        o[i] -= c * 65536;
        if (i < 15) o[i + 1] += c; else o[0] += 38 * c;
    }
}
static void fe_add(fe o, const fe a, const fe b) { for (int i = 0; i < 16; i++) o[i] = a[i] + b[i]; }
static void fe_sub(fe o, const fe a, const fe b) { for (int i = 0; i < 16; i++) o[i] = a[i] - b[i]; }
static void fe_mul(fe o, const fe a, const fe b) {
    int64_t t[31] = {0};
    for (int i = 0; i < 16; i++) for (int j = 0; j < 16; j++) t[i + j] += a[i] * b[j];
    for (int i = 0; i < 15; i++) t[i] += 38 * t[i + 16];
    for (int i = 0; i < 16; i++) o[i] = t[i];
    fe_carry(o); fe_carry(o);
}
static void fe_sq(fe o, const fe a) { fe_mul(o, a, a); }
static void fe_cswap(fe p, fe q, int bit) {
    int64_t m = -(int64_t)bit;
    for (int i = 0; i < 16; i++) { int64_t t = m & (p[i] ^ q[i]); p[i] ^= t; q[i] ^= t; }
}
static void fe_inv(fe o, const fe a) {
    fe c; for (int i = 0; i < 16; i++) c[i] = a[i];
    for (int k = 253; k >= 0; k--) {             /* a^(p-2) */
        fe_sq(c, c);
        if (k != 2 && k != 4) fe_mul(c, c, a);
    }
    for (int i = 0; i < 16; i++) o[i] = c[i];
}
static void fe_unpack(fe o, const uint8_t *n) {
    for (int i = 0; i < 16; i++) o[i] = n[2 * i] | (int64_t)n[2 * i + 1] << 8;
    o[15] &= 0x7fff;
}
static void fe_pack(uint8_t *out, const fe a) {
    fe t, m;
    for (int i = 0; i < 16; i++) t[i] = a[i];
    fe_carry(t); fe_carry(t); fe_carry(t);
    for (int pass = 0; pass < 2; pass++) {       /* soustraction conditionnelle de p */
        m[0] = t[0] - 0xffed;
        for (int i = 1; i < 15; i++) { m[i] = t[i] - 0xffff - ((m[i - 1] >> 16) & 1); m[i - 1] &= 0xffff; }
        m[15] = t[15] - 0x7fff - ((m[14] >> 16) & 1);
        int borrow = (m[15] >> 16) & 1;
        m[14] &= 0xffff;
        fe_cswap(t, m, 1 - borrow);
    }
    for (int i = 0; i < 16; i++) { out[2 * i] = t[i] & 0xff; out[2 * i + 1] = t[i] >> 8; }
}

void x25519(uint8_t out[32], const uint8_t scalar[32], const uint8_t point[32]) {
    uint8_t k[32];
    memcpy(k, scalar, 32);
    k[0] &= 248; k[31] &= 127; k[31] |= 64;
    fe x1, x2 = {1}, z2 = {0}, x3, z3 = {1}, a, aa, b, bb, e, c, d, da, cb, t;
    static const fe a24 = { 0xdb41, 1 };
    fe_unpack(x1, point);
    for (int i = 0; i < 16; i++) x3[i] = x1[i];
    int swap = 0;
    for (int pos = 254; pos >= 0; pos--) {
        int bit = (k[pos >> 3] >> (pos & 7)) & 1;
        swap ^= bit;
        fe_cswap(x2, x3, swap); fe_cswap(z2, z3, swap);
        swap = bit;
        fe_add(a, x2, z2); fe_sq(aa, a);
        fe_sub(b, x2, z2); fe_sq(bb, b);
        fe_sub(e, aa, bb);
        fe_add(c, x3, z3); fe_sub(d, x3, z3);
        fe_mul(da, d, a); fe_mul(cb, c, b);
        fe_add(t, da, cb); fe_sq(x3, t);
        fe_sub(t, da, cb); fe_sq(t, t); fe_mul(z3, x1, t);
        fe_mul(x2, aa, bb);
        fe_mul(t, a24, e); fe_add(t, aa, t); fe_mul(z2, e, t);
    }
    fe_cswap(x2, x3, swap); fe_cswap(z2, z3, swap);
    fe_inv(z2, z2);
    fe_mul(x2, x2, z2);
    fe_pack(out, x2);
}

void x25519_base(uint8_t out[32], const uint8_t scalar[32]) {
    static const uint8_t nine[32] = { 9 };
    x25519(out, scalar, nine);
}

/* ================================================================ ChaCha20 */
#define QR(a, b, c, d) a += b; d ^= a; d = rol(d, 16); c += d; b ^= c; b = rol(b, 12); \
                       a += b; d ^= a; d = rol(d, 8);  c += d; b ^= c; b = rol(b, 7);

static void chacha_block(const uint8_t key[32], uint32_t counter, const uint8_t nonce[12], uint8_t out[64]) {
    uint32_t s[16], x[16];
    s[0] = 0x61707865; s[1] = 0x3320646e; s[2] = 0x79622d32; s[3] = 0x6b206574;
    for (int i = 0; i < 8; i++) s[4 + i] = le32(key + 4 * i);
    s[12] = counter;
    for (int i = 0; i < 3; i++) s[13 + i] = le32(nonce + 4 * i);
    memcpy(x, s, sizeof s);
    for (int i = 0; i < 10; i++) {
        QR(x[0], x[4], x[8], x[12]) QR(x[1], x[5], x[9], x[13]) QR(x[2], x[6], x[10], x[14]) QR(x[3], x[7], x[11], x[15])
        QR(x[0], x[5], x[10], x[15]) QR(x[1], x[6], x[11], x[12]) QR(x[2], x[7], x[8], x[13]) QR(x[3], x[4], x[9], x[14])
    }
    for (int i = 0; i < 16; i++) put_le32(out + 4 * i, x[i] + s[i]);
}

static void chacha_xor(const uint8_t key[32], uint32_t counter, const uint8_t nonce[12], const uint8_t *in, uint8_t *out, size_t len) {
    uint8_t ks[64];
    while (len) {
        chacha_block(key, counter++, nonce, ks);
        size_t n = len < 64 ? len : 64;
        for (size_t i = 0; i < n; i++) out[i] = in[i] ^ ks[i];
        in += n; out += n; len -= n;
    }
}

/* ================================================================ Poly1305 (5 membres de 26 bits) */
typedef struct { uint32_t r[5], s[4], h[5]; } poly_t;

static void poly_init(poly_t *p, const uint8_t key[32]) {
    uint32_t t0 = le32(key), t1 = le32(key + 4), t2 = le32(key + 8), t3 = le32(key + 12);
    p->r[0] = t0 & 0x3ffffff;
    p->r[1] = ((t0 >> 26) | (t1 << 6)) & 0x3ffff03;
    p->r[2] = ((t1 >> 20) | (t2 << 12)) & 0x3ffc0ff;
    p->r[3] = ((t2 >> 14) | (t3 << 18)) & 0x3f03fff;
    p->r[4] = (t3 >> 8) & 0x00fffff;
    for (int i = 0; i < 4; i++) p->s[i] = le32(key + 16 + 4 * i);
    for (int i = 0; i < 5; i++) p->h[i] = 0;
}

static void poly_block(poly_t *p, const uint8_t *m, uint32_t hibit) {
    uint32_t r0 = p->r[0], r1 = p->r[1], r2 = p->r[2], r3 = p->r[3], r4 = p->r[4];
    uint32_t s1 = r1 * 5, s2 = r2 * 5, s3 = r3 * 5, s4 = r4 * 5;
    uint32_t t0 = le32(m), t1 = le32(m + 4), t2 = le32(m + 8), t3 = le32(m + 12);
    uint32_t h0 = p->h[0] + (t0 & 0x3ffffff);
    uint32_t h1 = p->h[1] + (((t0 >> 26) | (t1 << 6)) & 0x3ffffff);
    uint32_t h2 = p->h[2] + (((t1 >> 20) | (t2 << 12)) & 0x3ffffff);
    uint32_t h3 = p->h[3] + (((t2 >> 14) | (t3 << 18)) & 0x3ffffff);
    uint32_t h4 = p->h[4] + ((t3 >> 8) | hibit);
    uint64_t d0 = (uint64_t)h0 * r0 + (uint64_t)h1 * s4 + (uint64_t)h2 * s3 + (uint64_t)h3 * s2 + (uint64_t)h4 * s1;
    uint64_t d1 = (uint64_t)h0 * r1 + (uint64_t)h1 * r0 + (uint64_t)h2 * s4 + (uint64_t)h3 * s3 + (uint64_t)h4 * s2;
    uint64_t d2 = (uint64_t)h0 * r2 + (uint64_t)h1 * r1 + (uint64_t)h2 * r0 + (uint64_t)h3 * s4 + (uint64_t)h4 * s3;
    uint64_t d3 = (uint64_t)h0 * r3 + (uint64_t)h1 * r2 + (uint64_t)h2 * r1 + (uint64_t)h3 * r0 + (uint64_t)h4 * s4;
    uint64_t d4 = (uint64_t)h0 * r4 + (uint64_t)h1 * r3 + (uint64_t)h2 * r2 + (uint64_t)h3 * r1 + (uint64_t)h4 * r0;
    uint32_t c;
    c = d0 >> 26; h0 = d0 & 0x3ffffff; d1 += c;
    c = d1 >> 26; h1 = d1 & 0x3ffffff; d2 += c;
    c = d2 >> 26; h2 = d2 & 0x3ffffff; d3 += c;
    c = d3 >> 26; h3 = d3 & 0x3ffffff; d4 += c;
    c = d4 >> 26; h4 = d4 & 0x3ffffff;
    h0 += c * 5; c = h0 >> 26; h0 &= 0x3ffffff; h1 += c;
    p->h[0] = h0; p->h[1] = h1; p->h[2] = h2; p->h[3] = h3; p->h[4] = h4;
}

static void poly_update(poly_t *p, const uint8_t *m, size_t len) {     /* complète à 16 octets avec des zéros */
    while (len >= 16) { poly_block(p, m, 1 << 24); m += 16; len -= 16; }
    if (len) { uint8_t b[16] = {0}; memcpy(b, m, len); poly_block(p, b, 1 << 24); }
}

static void poly_final(poly_t *p, uint8_t tag[16]) {
    uint32_t h0 = p->h[0], h1 = p->h[1], h2 = p->h[2], h3 = p->h[3], h4 = p->h[4], c;
    c = h1 >> 26; h1 &= 0x3ffffff; h2 += c;
    c = h2 >> 26; h2 &= 0x3ffffff; h3 += c;
    c = h3 >> 26; h3 &= 0x3ffffff; h4 += c;
    c = h4 >> 26; h4 &= 0x3ffffff; h0 += c * 5;
    c = h0 >> 26; h0 &= 0x3ffffff; h1 += c;
    uint32_t g0 = h0 + 5; c = g0 >> 26; g0 &= 0x3ffffff;
    uint32_t g1 = h1 + c; c = g1 >> 26; g1 &= 0x3ffffff;
    uint32_t g2 = h2 + c; c = g2 >> 26; g2 &= 0x3ffffff;
    uint32_t g3 = h3 + c; c = g3 >> 26; g3 &= 0x3ffffff;
    uint32_t g4 = h4 + c - (1 << 26);
    uint32_t mask = (g4 >> 31) - 1;            /* tout à 1 si h >= p */
    h0 = (h0 & ~mask) | (g0 & mask); h1 = (h1 & ~mask) | (g1 & mask); h2 = (h2 & ~mask) | (g2 & mask);
    h3 = (h3 & ~mask) | (g3 & mask); h4 = (h4 & ~mask) | (g4 & mask);
    uint32_t w0 = h0 | (h1 << 26), w1 = (h1 >> 6) | (h2 << 20), w2 = (h2 >> 12) | (h3 << 14), w3 = (h3 >> 18) | (h4 << 8);
    uint64_t f;
    f = (uint64_t)w0 + p->s[0]; put_le32(tag, f);
    f = (uint64_t)w1 + p->s[1] + (f >> 32); put_le32(tag + 4, f);
    f = (uint64_t)w2 + p->s[2] + (f >> 32); put_le32(tag + 8, f);
    f = (uint64_t)w3 + p->s[3] + (f >> 32); put_le32(tag + 12, f);
}

static void chachapoly_tag(const uint8_t key[32], const uint8_t nonce[12], const uint8_t *ad, size_t adlen,
                           const uint8_t *ct, size_t len, uint8_t tag[16]) {
    uint8_t otk[64], lens[16];
    chacha_block(key, 0, nonce, otk);
    poly_t p; poly_init(&p, otk);
    poly_update(&p, ad, adlen);
    poly_update(&p, ct, len);
    put_le32(lens, adlen); put_le32(lens + 4, 0); put_le32(lens + 8, len); put_le32(lens + 12, 0);
    poly_block(&p, lens, 1 << 24);
    poly_final(&p, tag);
}

/* ================================================================ AES-128 */
static const uint8_t SBOX[256] = {
    0x63,0x7c,0x77,0x7b,0xf2,0x6b,0x6f,0xc5,0x30,0x01,0x67,0x2b,0xfe,0xd7,0xab,0x76,
    0xca,0x82,0xc9,0x7d,0xfa,0x59,0x47,0xf0,0xad,0xd4,0xa2,0xaf,0x9c,0xa4,0x72,0xc0,
    0xb7,0xfd,0x93,0x26,0x36,0x3f,0xf7,0xcc,0x34,0xa5,0xe5,0xf1,0x71,0xd8,0x31,0x15,
    0x04,0xc7,0x23,0xc3,0x18,0x96,0x05,0x9a,0x07,0x12,0x80,0xe2,0xeb,0x27,0xb2,0x75,
    0x09,0x83,0x2c,0x1a,0x1b,0x6e,0x5a,0xa0,0x52,0x3b,0xd6,0xb3,0x29,0xe3,0x2f,0x84,
    0x53,0xd1,0x00,0xed,0x20,0xfc,0xb1,0x5b,0x6a,0xcb,0xbe,0x39,0x4a,0x4c,0x58,0xcf,
    0xd0,0xef,0xaa,0xfb,0x43,0x4d,0x33,0x85,0x45,0xf9,0x02,0x7f,0x50,0x3c,0x9f,0xa8,
    0x51,0xa3,0x40,0x8f,0x92,0x9d,0x38,0xf5,0xbc,0xb6,0xda,0x21,0x10,0xff,0xf3,0xd2,
    0xcd,0x0c,0x13,0xec,0x5f,0x97,0x44,0x17,0xc4,0xa7,0x7e,0x3d,0x64,0x5d,0x19,0x73,
    0x60,0x81,0x4f,0xdc,0x22,0x2a,0x90,0x88,0x46,0xee,0xb8,0x14,0xde,0x5e,0x0b,0xdb,
    0xe0,0x32,0x3a,0x0a,0x49,0x06,0x24,0x5c,0xc2,0xd3,0xac,0x62,0x91,0x95,0xe4,0x79,
    0xe7,0xc8,0x37,0x6d,0x8d,0xd5,0x4e,0xa9,0x6c,0x56,0xf4,0xea,0x65,0x7a,0xae,0x08,
    0xba,0x78,0x25,0x2e,0x1c,0xa6,0xb4,0xc6,0xe8,0xdd,0x74,0x1f,0x4b,0xbd,0x8b,0x8a,
    0x70,0x3e,0xb5,0x66,0x48,0x03,0xf6,0x0e,0x61,0x35,0x57,0xb9,0x86,0xc1,0x1d,0x9e,
    0xe1,0xf8,0x98,0x11,0x69,0xd9,0x8e,0x94,0x9b,0x1e,0x87,0xe9,0xce,0x55,0x28,0xdf,
    0x8c,0xa1,0x89,0x0d,0xbf,0xe6,0x42,0x68,0x41,0x99,0x2d,0x0f,0xb0,0x54,0xbb,0x16,
};

static void aes_expand(uint32_t rk[44], const uint8_t key[16]) {
    static const uint8_t rcon[10] = { 1, 2, 4, 8, 16, 32, 64, 128, 0x1b, 0x36 };
    for (int i = 0; i < 4; i++) rk[i] = be32(key + 4 * i);
    for (int i = 4; i < 44; i++) {
        uint32_t t = rk[i - 1];
        if (i % 4 == 0) {
            t = (uint32_t)SBOX[(t >> 16) & 255] << 24 | SBOX[(t >> 8) & 255] << 16 | SBOX[t & 255] << 8 | SBOX[t >> 24];
            t ^= (uint32_t)rcon[i / 4 - 1] << 24;
        }
        rk[i] = rk[i - 4] ^ t;
    }
}

static inline uint8_t xtime(uint8_t x) { return (x << 1) ^ ((x >> 7) * 0x1b); }

static void aes_encrypt(const uint32_t rk[44], const uint8_t in[16], uint8_t out[16]) {
    uint8_t s[16];
    for (int i = 0; i < 16; i++) s[i] = in[i] ^ (rk[i / 4] >> (24 - 8 * (i % 4)));
    for (int round = 1; round <= 10; round++) {
        uint8_t t[16];
        for (int i = 0; i < 16; i++) t[i] = SBOX[s[i]];
        /* ShiftRows (l'état est rangé colonne par colonne) */
        for (int c = 0; c < 4; c++) for (int r = 0; r < 4; r++) s[c * 4 + r] = t[((c + r) % 4) * 4 + r];
        if (round != 10)
            for (int c = 0; c < 4; c++) {        /* MixColumns */
                uint8_t *col = s + 4 * c, a0 = col[0], a1 = col[1], a2 = col[2], a3 = col[3], x = a0 ^ a1 ^ a2 ^ a3;
                col[0] ^= x ^ xtime(a0 ^ a1); col[1] ^= x ^ xtime(a1 ^ a2);
                col[2] ^= x ^ xtime(a2 ^ a3); col[3] ^= x ^ xtime(a3 ^ a0);
            }
        for (int i = 0; i < 16; i++) s[i] ^= rk[round * 4 + i / 4] >> (24 - 8 * (i % 4));
    }
    memcpy(out, s, 16);
}

/* ================================================================ GCM */
static void gf_mul(uint8_t x[16], const uint8_t h[16]) {   /* x = x · h dans GF(2^128) */
    uint32_t z[4] = {0}, v[4] = { be32(h), be32(h + 4), be32(h + 8), be32(h + 12) };
    for (int i = 0; i < 128; i++) {
        if ((x[i >> 3] >> (7 - (i & 7))) & 1) { z[0] ^= v[0]; z[1] ^= v[1]; z[2] ^= v[2]; z[3] ^= v[3]; }
        uint32_t lsb = v[3] & 1;
        v[3] = (v[3] >> 1) | (v[2] << 31); v[2] = (v[2] >> 1) | (v[1] << 31);
        v[1] = (v[1] >> 1) | (v[0] << 31); v[0] >>= 1;
        if (lsb) v[0] ^= 0xe1000000;
    }
    for (int i = 0; i < 4; i++) put_be32(x + 4 * i, z[i]);
}

static void ghash_update(uint8_t y[16], const uint8_t h[16], const uint8_t *d, size_t len) {
    while (len) {
        size_t n = len < 16 ? len : 16;
        for (size_t i = 0; i < n; i++) y[i] ^= d[i];
        gf_mul(y, h);
        d += n; len -= n;
    }
}

static void gcm_ctr(const uint32_t rk[44], const uint8_t nonce[12], const uint8_t *in, uint8_t *out, size_t len) {
    uint8_t ctr[16], ks[16];
    memcpy(ctr, nonce, 12);
    uint32_t n = 2;
    while (len) {
        put_be32(ctr + 12, n++);
        aes_encrypt(rk, ctr, ks);
        size_t k = len < 16 ? len : 16;
        for (size_t i = 0; i < k; i++) out[i] = in[i] ^ ks[i];
        in += k; out += k; len -= k;
    }
}

static void gcm_tag(aead_t *a, const uint8_t nonce[12], const uint8_t *ad, size_t adlen, const uint8_t *ct, size_t len, uint8_t tag[16]) {
    uint8_t y[16] = {0}, lens[16] = {0}, j0[16], ek[16];
    ghash_update(y, a->h, ad, adlen);
    ghash_update(y, a->h, ct, len);
    put_be32(lens + 4, adlen << 3); put_be32(lens + 12, len << 3);
    put_be32(lens, adlen >> 29); put_be32(lens + 8, len >> 29);
    ghash_update(y, a->h, lens, 16);
    memcpy(j0, nonce, 12); put_be32(j0 + 12, 1);
    aes_encrypt(a->rk, j0, ek);
    for (int i = 0; i < 16; i++) tag[i] = y[i] ^ ek[i];
}

/* ================================================================ AEAD */
void aead_init(aead_t *a, int alg, const uint8_t *key) {
    a->alg = alg;
    if (alg == AEAD_AES128_GCM) {
        uint8_t z[16] = {0};
        memcpy(a->key, key, 16);
        aes_expand(a->rk, key);
        aes_encrypt(a->rk, z, a->h);
    } else memcpy(a->key, key, 32);
}

void aead_seal(aead_t *a, const uint8_t nonce[12], const uint8_t *ad, size_t adlen, const uint8_t *in, size_t len, uint8_t *out) {
    if (a->alg == AEAD_AES128_GCM) { gcm_ctr(a->rk, nonce, in, out, len); gcm_tag(a, nonce, ad, adlen, out, len, out + len); }
    else { chacha_xor(a->key, 1, nonce, in, out, len); chachapoly_tag(a->key, nonce, ad, adlen, out, len, out + len); }
}

bool aead_open(aead_t *a, const uint8_t nonce[12], const uint8_t *ad, size_t adlen, const uint8_t *in, size_t len, uint8_t *out) {
    if (len < 16) return false;
    len -= 16;
    uint8_t tag[16], diff = 0;
    if (a->alg == AEAD_AES128_GCM) gcm_tag(a, nonce, ad, adlen, in, len, tag);
    else chachapoly_tag(a->key, nonce, ad, adlen, in, len, tag);
    for (int i = 0; i < 16; i++) diff |= tag[i] ^ in[len + i];
    if (diff) return false;
    if (a->alg == AEAD_AES128_GCM) gcm_ctr(a->rk, nonce, in, out, len);
    else chacha_xor(a->key, 1, nonce, in, out, len);
    return true;
}

/* ================================================================ aléa */
#ifndef CRYPTO_TEST
static bool has_rdrand(void) {
    uint32_t a = 1, b, c, d;
    __asm__ volatile("cpuid" : "+a"(a), "=b"(b), "=c"(c), "=d"(d));
    return (c >> 30) & 1;
}
#endif

void random_bytes(uint8_t *out, size_t n) {
    static uint8_t pool[32]; static uint32_t counter;
    while (n) {
        uint32_t mix[12];
#ifndef CRYPTO_TEST
        for (int i = 0; i < 8; i++) {
            uint32_t lo, hi;
            __asm__ volatile("rdtsc" : "=a"(lo), "=d"(hi));
            mix[i] = lo ^ (hi << 16) ^ (ticks << 8);
        }
        static int rd = -1; if (rd < 0) rd = has_rdrand();
        for (int i = 8; i < 12; i++) {
            uint32_t v = 0;
            if (rd) __asm__ volatile("1: rdrand %0; jnc 1b" : "=r"(v));
            mix[i] = v;
        }
#else
        for (int i = 0; i < 12; i++) mix[i] = i * 2654435761u + counter;
#endif
        uint8_t buf[32 + sizeof mix + 4];
        memcpy(buf, pool, 32); memcpy(buf + 32, mix, sizeof mix); memcpy(buf + 32 + sizeof mix, &counter, 4);
        counter++;
        sha256(buf, sizeof buf, pool);
        uint8_t o[32];
        sha256(pool, 32, o);                     /* la sortie ne révèle pas l'état interne */
        size_t k = n < 32 ? n : 32;
        memcpy(out, o, k);
        out += k; n -= k;
    }
}
