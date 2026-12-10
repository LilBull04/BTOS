/* BTOS — Décodeur PNG écrit de zéro (d'après la spécification PNG du W3C).
 * Un PNG est une suite de morceaux (« chunks ») : IHDR (taille, type), PLTE (palette), tRNS (transparence),
 * IDAT (pixels compressés avec DEFLATE, voir inflate.c). Chaque ligne de pixels commence par un octet
 * de « filtre » qui dit comment la ligne a été transformée avant la compression ; on l'inverse ici. */
#include "png.h"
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

static uint32_t be32(const uint8_t *p) { return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3]; }

typedef struct {
    int w, h, depth, ctype, chans, bpp;       /* bpp : octets par pixel pour les filtres (au moins 1) */
    uint32_t pal[256]; int npal;
    bool key; int kr, kg, kb;                 /* couleur transparente (tRNS des types 0 et 2) */
} png_t;

static int paeth(int a, int b, int c) {
    int p = a + b - c, pa = p > a ? p - a : a - p, pb = p > b ? p - b : b - p, pc = p > c ? p - c : c - p;
    return (pa <= pb && pa <= pc) ? a : pb <= pc ? b : c;
}

/* inverse les filtres d'une image (ou d'une passe entrelacée) de w x h pixels ; renvoie faux si invalide */
static bool unfilter(const png_t *g, uint8_t *d, int w, int h) {
    int stride = (w * g->chans * g->depth + 7) / 8;
    uint8_t *prev = 0;
    for (int y = 0; y < h; y++) {
        uint8_t *row = d + y * (stride + 1);
        int f = row[0];
        uint8_t *r = row + 1;
        for (int i = 0; i < stride; i++) {
            int a = i >= g->bpp ? r[i - g->bpp] : 0;
            int b = prev ? prev[i] : 0;
            int c = prev && i >= g->bpp ? prev[i - g->bpp] : 0;
            switch (f) {
            case 0: break;
            case 1: r[i] += a; break;
            case 2: r[i] += b; break;
            case 3: r[i] += (a + b) >> 1; break;
            case 4: r[i] += paeth(a, b, c); break;
            default: return false;
            }
        }
        prev = r;
    }
    return true;
}

/* échantillon n° k (canal) du pixel x d'une ligne, à sa profondeur d'origine */
static int sample(const png_t *g, const uint8_t *r, int x, int k) {
    if (g->depth == 8) return r[x * g->chans + k];
    if (g->depth == 16) return r[(x * g->chans + k) * 2] << 8 | r[(x * g->chans + k) * 2 + 1];
    int bit = (x * g->chans + k) * g->depth;          /* 1, 2 ou 4 bits, le plus significatif en premier */
    return (r[bit >> 3] >> (8 - g->depth - (bit & 7))) & ((1 << g->depth) - 1);
}

static int to8(const png_t *g, int v) {
    if (g->depth == 16) return v >> 8;
    if (g->depth == 8) return v;
    return v * 255 / ((1 << g->depth) - 1);
}

static uint32_t pixel(const png_t *g, const uint8_t *r, int x) {
    int a = 255, R, G, B;
    switch (g->ctype) {
    case 0: {
        int v = sample(g, r, x, 0);
        if (g->key && v == g->kr) a = 0;
        R = G = B = to8(g, v);
        break;
    }
    case 2: {
        int vr = sample(g, r, x, 0), vg = sample(g, r, x, 1), vb = sample(g, r, x, 2);
        if (g->key && vr == g->kr && vg == g->kg && vb == g->kb) a = 0;
        R = to8(g, vr); G = to8(g, vg); B = to8(g, vb);
        break;
    }
    case 3: {
        int i = sample(g, r, x, 0);
        return i < g->npal ? g->pal[i] : 0xFF000000u;
    }
    case 4: R = G = B = to8(g, sample(g, r, x, 0)); a = to8(g, sample(g, r, x, 1)); break;
    default: R = to8(g, sample(g, r, x, 0)); G = to8(g, sample(g, r, x, 1)); B = to8(g, sample(g, r, x, 2)); a = to8(g, sample(g, r, x, 3)); break;
    }
    return (uint32_t)a << 24 | (uint32_t)R << 16 | (uint32_t)G << 8 | (uint32_t)B;
}

uint32_t *png_decode(const uint8_t *d, int len, int *ow, int *oh) {
    static const uint8_t sig[8] = { 0x89, 'P', 'N', 'G', 13, 10, 26, 10 };
    if (len < 33 || memcmp(d, sig, 8)) return 0;
    png_t g;
    memset(&g, 0, sizeof g);
    int interlace = 0, idat_total = 0;
    bool hdr = false;
    /* premier passage : en-tête, palette, transparence, taille totale des données */
    for (int p = 8; p + 12 <= len; ) {
        uint32_t n = be32(d + p);
        const uint8_t *t = d + p + 4, *c = d + p + 8;
        if (n > (uint32_t)(len - p - 12)) break;
        if (!memcmp(t, "IHDR", 4) && n >= 13) {
            g.w = (int)be32(c); g.h = (int)be32(c + 4); g.depth = c[8]; g.ctype = c[9]; interlace = c[12];
            hdr = true;
        } else if (!memcmp(t, "PLTE", 4)) {
            g.npal = (int)n / 3 > 256 ? 256 : (int)n / 3;
            for (int i = 0; i < g.npal; i++) g.pal[i] = 0xFF000000u | (uint32_t)c[i * 3] << 16 | (uint32_t)c[i * 3 + 1] << 8 | c[i * 3 + 2];
        } else if (!memcmp(t, "tRNS", 4)) {
            if (g.ctype == 3) for (uint32_t i = 0; i < n && i < 256; i++) g.pal[i] = (g.pal[i] & 0xFFFFFF) | (uint32_t)c[i] << 24;
            else if (g.ctype == 0 && n >= 2) { g.key = true; g.kr = c[0] << 8 | c[1]; }
            else if (g.ctype == 2 && n >= 6) { g.key = true; g.kr = c[0] << 8 | c[1]; g.kg = c[2] << 8 | c[3]; g.kb = c[4] << 8 | c[5]; }
        } else if (!memcmp(t, "IDAT", 4)) idat_total += (int)n;
        else if (!memcmp(t, "IEND", 4)) break;
        p += 12 + (int)n;
    }
    if (!hdr || g.w <= 0 || g.h <= 0 || g.w > 8192 || g.h > 8192 || (int64_t)g.w * g.h > 16 * 1024 * 1024 || !idat_total) return 0;
    switch (g.ctype) { case 0: g.chans = 1; break; case 2: g.chans = 3; break; case 3: g.chans = 1; break;
                       case 4: g.chans = 2; break; case 6: g.chans = 4; break; default: return 0; }
    if (g.depth != 1 && g.depth != 2 && g.depth != 4 && g.depth != 8 && g.depth != 16) return 0;
    if (g.ctype == 3 && (g.depth == 16 || !g.npal)) return 0;
    if ((g.ctype == 2 || g.ctype == 4 || g.ctype == 6) && g.depth < 8) return 0;
    g.bpp = (g.chans * g.depth + 7) / 8;
    /* deuxième passage : on met bout à bout les morceaux IDAT */
    uint8_t *z = kmalloc(idat_total);
    if (!z) return 0;
    int zl = 0;
    for (int p = 8; p + 12 <= len; ) {
        uint32_t n = be32(d + p);
        if (n > (uint32_t)(len - p - 12)) break;
        if (!memcmp(d + p + 4, "IDAT", 4)) { memcpy(z + zl, d + p + 8, n); zl += (int)n; }
        p += 12 + (int)n;
    }
    /* taille attendue après décompression (7 passes si l'image est entrelacée) */
    static const int sx[7] = { 0, 4, 0, 2, 0, 1, 0 }, sy[7] = { 0, 0, 4, 0, 2, 0, 1 };
    static const int dx[7] = { 8, 8, 4, 4, 2, 2, 1 }, dy[7] = { 8, 8, 8, 4, 4, 2, 2 };
    int64_t need = 0;
    if (!interlace) need = (int64_t)g.h * ((g.w * g.chans * g.depth + 7) / 8 + 1);
    else for (int k = 0; k < 7; k++) {
        int pw = (g.w - sx[k] + dx[k] - 1) / dx[k], ph = (g.h - sy[k] + dy[k] - 1) / dy[k];
        if (pw > 0 && ph > 0) need += (int64_t)ph * ((pw * g.chans * g.depth + 7) / 8 + 1);
    }
    int rl;
    uint8_t *raw = zlib_inflate(z, zl, &rl, (int)need + 64);
    kfree(z);
    if (!raw || rl < need) { if (raw) kfree(raw); return 0; }
    uint32_t *px = kmalloc((size_t)g.w * g.h * 4);
    if (!px) { kfree(raw); return 0; }
    bool ok = true;
    if (!interlace) {
        int stride = (g.w * g.chans * g.depth + 7) / 8;
        ok = unfilter(&g, raw, g.w, g.h);
        for (int y = 0; ok && y < g.h; y++)
            for (int x = 0; x < g.w; x++) px[y * g.w + x] = pixel(&g, raw + y * (stride + 1) + 1, x);
    } else {
        uint8_t *q = raw;
        for (int k = 0; ok && k < 7; k++) {
            int pw = (g.w - sx[k] + dx[k] - 1) / dx[k], ph = (g.h - sy[k] + dy[k] - 1) / dy[k];
            if (pw <= 0 || ph <= 0) continue;
            int stride = (pw * g.chans * g.depth + 7) / 8;
            ok = unfilter(&g, q, pw, ph);
            for (int y = 0; ok && y < ph; y++)
                for (int x = 0; x < pw; x++)
                    px[(sy[k] + y * dy[k]) * g.w + sx[k] + x * dx[k]] = pixel(&g, q + y * (stride + 1) + 1, x);
            q += ph * (stride + 1);
        }
    }
    kfree(raw);
    if (!ok) { kfree(px); return 0; }
    *ow = g.w; *oh = g.h;
    return px;
}
