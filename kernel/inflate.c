/* BTOS — Décompression DEFLATE écrite de zéro (voir inflate.h).
 * Un flux DEFLATE est une suite de blocs : copiés tels quels (type 0), ou codés avec des codes de Huffman
 * fixes (type 1) ou transmis dans le bloc (type 2). Les symboles sont des octets, des longueurs de
 * répétition (« recopier N octets situés D octets plus tôt ») ou la fin du bloc.
 * Les codes de Huffman sont « canoniques » : il suffit de connaître la longueur de chaque code pour les
 * reconstruire ; on décode bit par bit en comparant au premier code de chaque longueur. */
#include "inflate.h"
#include <stdbool.h>

#ifdef INFLATE_TEST
#include <string.h>
#include <stdlib.h>
#define kmalloc malloc
#define kfree free
#else
#include "kernel.h"
#endif

typedef struct {
    const uint8_t *in; int len, pos;
    uint32_t bitbuf; int bitcnt;
    uint8_t *out; int olen, ocap, omax;
    bool err;
} inf_t;

typedef struct { int16_t count[16]; int16_t symbol[320]; } huff_t;

static int bits(inf_t *s, int n) {
    while (s->bitcnt < n) {
        if (s->pos >= s->len) { s->err = true; return 0; }
        s->bitbuf |= (uint32_t)s->in[s->pos++] << s->bitcnt;
        s->bitcnt += 8;
    }
    int v = (int)(s->bitbuf & ((1u << n) - 1));
    s->bitbuf >>= n;
    s->bitcnt -= n;
    return v;
}

static bool put(inf_t *s, uint8_t c) {
    if (s->olen == s->ocap) {
        if (s->ocap >= s->omax) { s->err = true; return false; }
        int nc = s->ocap ? s->ocap * 2 : 65536;
        if (nc > s->omax) nc = s->omax;
        uint8_t *n = kmalloc(nc);
        if (!n) { s->err = true; return false; }
        if (s->out) { memcpy(n, s->out, s->olen); kfree(s->out); }
        s->out = n; s->ocap = nc;
    }
    s->out[s->olen++] = c;
    return true;
}

/* construit la table d'un code à partir des longueurs ; faux si les longueurs sont incohérentes */
static bool build(huff_t *h, const uint8_t *lens, int n) {
    int16_t offs[16];
    memset(h->count, 0, sizeof h->count);
    for (int i = 0; i < n; i++) h->count[lens[i]]++;
    h->count[0] = 0;
    int left = 1;
    for (int l = 1; l < 16; l++) { left <<= 1; left -= h->count[l]; if (left < 0) return false; }
    offs[1] = 0;
    for (int l = 1; l < 15; l++) offs[l + 1] = offs[l] + h->count[l];
    for (int i = 0; i < n; i++) if (lens[i]) h->symbol[offs[lens[i]]++] = i;
    return true;
}

static int decode(inf_t *s, const huff_t *h) {
    int code = 0, first = 0, index = 0;
    for (int l = 1; l < 16; l++) {
        code |= bits(s, 1);
        if (s->err) return -1;
        int c = h->count[l];
        if (code - first < c) return h->symbol[index + (code - first)];
        index += c;
        first = (first + c) << 1;
        code <<= 1;
    }
    s->err = true;
    return -1;
}

static const int16_t lbase[29] = { 3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 15, 17, 19, 23, 27, 31, 35, 43, 51, 59, 67, 83, 99, 115,
                                   131, 163, 195, 227, 258 };
static const uint8_t lext[29] = { 0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2, 3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0 };
static const uint16_t dbase[30] = { 1, 2, 3, 4, 5, 7, 9, 13, 17, 25, 33, 49, 65, 97, 129, 193, 257, 385, 513, 769, 1025, 1537,
                                    2049, 3073, 4097, 6145, 8193, 12289, 16385, 24577 };
static const uint8_t dext[30] = { 0, 0, 0, 0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 6, 6, 7, 7, 8, 8, 9, 9, 10, 10, 11, 11, 12, 12, 13, 13 };

/* décode les symboles d'un bloc jusqu'au symbole de fin (256) */
static bool codes(inf_t *s, const huff_t *lit, const huff_t *dist) {
    for (;;) {
        int sym = decode(s, lit);
        if (sym < 0) return false;
        if (sym < 256) { if (!put(s, sym)) return false; continue; }
        if (sym == 256) return true;
        sym -= 257;
        if (sym >= 29) return false;
        int n = lbase[sym] + bits(s, lext[sym]);
        int ds = decode(s, dist);
        if (ds < 0 || ds >= 30) return false;
        int d = dbase[ds] + bits(s, dext[ds]);
        if (s->err || d > s->olen) return false;
        while (n--) if (!put(s, s->out[s->olen - d])) return false;
    }
}

static bool block_stored(inf_t *s) {
    s->bitbuf = 0; s->bitcnt = 0;                         /* aligné sur l'octet suivant */
    if (s->pos + 4 > s->len) return false;
    int n = s->in[s->pos] | s->in[s->pos + 1] << 8;
    int nn = s->in[s->pos + 2] | s->in[s->pos + 3] << 8;
    s->pos += 4;
    if (n != (~nn & 0xFFFF) || s->pos + n > s->len) return false;
    while (n--) if (!put(s, s->in[s->pos++])) return false;
    return true;
}

static bool block_fixed(inf_t *s) {
    static huff_t lit, dist;
    static bool ready;
    if (!ready) {
        uint8_t l[288];
        int i = 0;
        for (; i < 144; i++) l[i] = 8;
        for (; i < 256; i++) l[i] = 9;
        for (; i < 280; i++) l[i] = 7;
        for (; i < 288; i++) l[i] = 8;
        build(&lit, l, 288);
        for (i = 0; i < 30; i++) l[i] = 5;
        build(&dist, l, 30);
        ready = true;
    }
    return codes(s, &lit, &dist);
}

static bool block_dynamic(inf_t *s) {
    static const uint8_t order[19] = { 16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15 };
    int nlen = bits(s, 5) + 257, ndist = bits(s, 5) + 1, ncode = bits(s, 4) + 4;
    if (s->err || nlen > 286 || ndist > 30) return false;
    uint8_t lens[320];
    memset(lens, 0, sizeof lens);
    for (int i = 0; i < ncode; i++) lens[order[i]] = bits(s, 3);
    huff_t lc, lit, dist;
    if (s->err || !build(&lc, lens, 19)) return false;
    int i = 0;
    while (i < nlen + ndist) {
        int sym = decode(s, &lc);
        if (sym < 0) return false;
        if (sym < 16) { lens[i++] = sym; continue; }
        int rep, val = 0;
        if (sym == 16) { if (!i) return false; val = lens[i - 1]; rep = 3 + bits(s, 2); }
        else if (sym == 17) rep = 3 + bits(s, 3);
        else rep = 11 + bits(s, 7);
        if (s->err || i + rep > nlen + ndist) return false;
        while (rep--) lens[i++] = val;
    }
    if (!lens[256]) return false;
    if (!build(&lit, lens, nlen)) return false;
    if (!build(&dist, lens + nlen, ndist)) {
        /* un seul code de distance (ou aucun) est permis : build refuse seulement les codes trop longs */
        int used = 0; for (int k = 0; k < ndist; k++) used += lens[nlen + k] != 0;
        if (used > 1) return false;
    }
    return codes(s, &lit, &dist);
}

static uint8_t *run(const uint8_t *in, int len, int *outlen, int max, int *consumed) {
    inf_t s;
    memset(&s, 0, sizeof s);
    s.in = in; s.len = len; s.omax = max;
    int last;
    do {
        last = bits(&s, 1);
        int type = bits(&s, 2);
        bool ok = !s.err && (type == 0 ? block_stored(&s) : type == 1 ? block_fixed(&s) : type == 2 ? block_dynamic(&s) : false);
        if (!ok || s.err) { if (s.out) kfree(s.out); return 0; }
    } while (!last);
    if (!s.out) s.out = kmalloc(1);
    *outlen = s.olen;
    if (consumed) *consumed = s.pos;
    return s.out;
}

uint8_t *inflate_raw(const uint8_t *in, int len, int *outlen, int max) { return run(in, len, outlen, max, 0); }

uint8_t *zlib_inflate(const uint8_t *in, int len, int *outlen, int max) {
    if (len < 2 || (in[0] & 15) != 8 || ((in[0] << 8) | in[1]) % 31 || (in[1] & 0x20)) return 0;
    return run(in + 2, len - 2, outlen, max, 0);
}

uint8_t *gzip_inflate(const uint8_t *in, int len, int *outlen, int max) {
    if (len < 18 || in[0] != 0x1F || in[1] != 0x8B || in[2] != 8) return 0;
    int flg = in[3], p = 10;
    if (flg & 4) { if (p + 2 > len) return 0; p += 2 + (in[p] | in[p + 1] << 8); }      /* champ supplémentaire */
    if (flg & 8) { while (p < len && in[p]) p++; p++; }                                 /* nom du fichier */
    if (flg & 16) { while (p < len && in[p]) p++; p++; }                                /* commentaire */
    if (flg & 2) p += 2;                                                                /* CRC de l'en-tête */
    if (p >= len) return 0;
    return run(in + p, len - p, outlen, max, 0);
}
