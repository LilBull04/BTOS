/* BTOS — moteur graphique 2D écrit de zéro : formes anti-aliasées, flou, texte */
#include "gfx.h"
#include "font_ui.h"
#include "font_bold.h"
#include "font_mono.h"
#include "font_big.h"
#include "font_h2.h"

surface_t screen;
const font_t *font_ui = &ui14, *font_bold = &bold15, *font_mono = &mono14, *font_big = &big28, *font_h2 = &h2f20;

static uint8_t *fb;
static uint32_t fb_pitch, fb_bpp;

void gfx_init(multiboot_info_t *mb) {
    if (!(mb->flags & (1 << 12))) panic("pas de framebuffer graphique");
    fb = (uint8_t *)(uintptr_t)mb->fb_addr;
    fb_pitch = mb->fb_pitch;
    fb_bpp = mb->fb_bpp;
    screen.w = mb->fb_width;
    screen.h = mb->fb_height;
    screen.px = kmalloc(screen.w * screen.h * 4);
    reset_clip(&screen);
    kprintf("Ecran : %ux%u, %u bpp\n", screen.w, screen.h, fb_bpp);
}

/* ---------------------------------------------------------------- changement de résolution
 * La carte graphique standard de QEMU (et celles de Bochs et VirtualBox) a des registres « BGA » :
 * port 0x1CE = numéro du registre, port 0x1CF = valeur. 0 = identifiant, 1 = largeur, 2 = hauteur,
 * 3 = bits par pixel, 4 = activation (1 = actif, 0x40 = mémoire linéaire). La mémoire d'écran ne bouge pas. */
static inline void outw(uint16_t p, uint16_t v) { __asm__ volatile("outw %0,%1" :: "a"(v), "Nd"(p)); }
static inline uint16_t inw(uint16_t p) { uint16_t v; __asm__ volatile("inw %1,%0" : "=a"(v) : "Nd"(p)); return v; }
static uint16_t bga_read(int i) { outw(0x1CE, i); return inw(0x1CF); }
static void bga_write(int i, uint16_t v) { outw(0x1CE, i); outw(0x1CF, v); }

bool gfx_can_set_mode(void) {
    uint16_t id = bga_read(0);
    return id >= 0xB0C2 && id <= 0xB0CF;              /* version 2 ou plus : 32 bits par pixel */
}

static void gfx_oublier(void);
bool gfx_set_mode(int w, int h) {
    if (!gfx_can_set_mode() || w < 640 || h < 480 || w > 2560 || h > 1600) return false;
    uint32_t *px = kmalloc((size_t)w * h * 4);
    if (!px) return false;
    bga_write(4, 0);                                   /* désactive pendant le changement */
    bga_write(1, w);
    bga_write(2, h);
    bga_write(3, 32);
    bga_write(6, w);                                   /* largeur virtuelle = largeur : pas de décalage */
    bga_write(8, 0); bga_write(9, 0);
    bga_write(4, 0x41);                                /* actif + mémoire linéaire */
    if (bga_read(1) != w || bga_read(2) != h) {        /* refusé (trop grand pour la mémoire vidéo ?) */
        bga_write(4, 0);
        bga_write(1, screen.w); bga_write(2, screen.h); bga_write(3, 32); bga_write(6, screen.w);
        bga_write(4, 0x41);
        kfree(px);
        return false;
    }
    kfree(screen.px);
    screen.px = px; screen.w = w; screen.h = h;
    memset(screen.px, 0, (size_t)w * h * 4);
    fb_pitch = w * 4; fb_bpp = 32;
    gfx_oublier();
    reset_clip(&screen);
    kprintf("Ecran : %dx%d\n", w, h);
    return true;
}

static uint32_t *envoye;                 /* copie de la dernière image envoyée */
static int envoye_l, envoye_h;
static uint8_t force[2160];              /* lignes à renvoyer : le curseur y a été dessiné */

static void gfx_oublier(void) { envoye_l = 0; }        /* nouvelle résolution : tout renvoyer */

static inline bool memes_pixels(const uint32_t *a, const uint32_t *b, uint32_t n) {
    bool egal;
    __asm__ volatile("cld; repe cmpsl" : "=@ccz"(egal), "+S"(a), "+D"(b), "+c"(n) :: "memory");
    return egal;
}

static void ligne_vers_ecran(int y) {
    const uint32_t *s = screen.px + y * screen.w;
    if (fb_bpp == 32) memcpy(fb + y * fb_pitch, s, screen.w * 4);
    else {
        uint8_t *d = fb + y * fb_pitch;
        for (int x = 0; x < screen.w; x++) { d[0] = s[x]; d[1] = s[x] >> 8; d[2] = s[x] >> 16; d += 3; }
    }
}

void gfx_present(void) {
    bool tout = false;
    if (envoye_l != screen.w || envoye_h != screen.h) {
        if (envoye) kfree(envoye);
        envoye = kmalloc((size_t)screen.w * screen.h * 4);
        envoye_l = screen.w; envoye_h = screen.h;
        tout = true;
    }
    for (int y = 0; y < screen.h; y++) {
        const uint32_t *s = screen.px + y * screen.w;
        if (envoye) {
            uint32_t *a = envoye + y * screen.w;
            if (!tout && !(y < 2160 && force[y]) && memes_pixels(s, a, screen.w)) continue;
            memcpy(a, s, screen.w * 4);
        }
        if (y < 2160) force[y] = 0;
        ligne_vers_ecran(y);
    }
}

/* comme gfx_present, pour les seules lignes d'une zone redessinée */
void gfx_present_zone(rect_t r) {
    if (!envoye || envoye_l != screen.w || envoye_h != screen.h) { gfx_present(); return; }
    int x0 = r.x < 0 ? 0 : r.x, y0 = r.y < 0 ? 0 : r.y;
    int x1 = r.x + r.w > screen.w ? screen.w : r.x + r.w, y1 = r.y + r.h > screen.h ? screen.h : r.y + r.h;
    if (x1 <= x0 || y1 <= y0) return;
    for (int y = y0; y < y1; y++) {
        const uint32_t *s = screen.px + y * screen.w + x0;
        uint32_t *a = envoye + y * screen.w + x0;
        bool efface = y < 2160 && force[y];                      /* le curseur a été dessiné sur cette ligne */
        if (!efface && memes_pixels(s, a, x1 - x0)) continue;
        memcpy(a, s, (x1 - x0) * 4);
        if (efface) { force[y] = 0; memcpy(envoye + y * screen.w, screen.px + y * screen.w, screen.w * 4); ligne_vers_ecran(y); }
        else gfx_present_rect(x0, y, x1 - x0, 1);
    }
}

/* recopie une zone du tampon vers l'écran (sert à effacer l'ancien curseur sans tout redessiner) */
void gfx_present_rect(int x, int y, int w, int h) {
    if (x < 0) { w += x; x = 0; }
    if (y < 0) { h += y; y = 0; }
    if (x + w > screen.w) w = screen.w - x;
    if (y + h > screen.h) h = screen.h - y;
    if (w <= 0 || h <= 0) return;
    for (int j = y; j < y + h; j++) {
        uint32_t *s = screen.px + j * screen.w + x;
        if (fb_bpp == 32) memcpy(fb + j * fb_pitch + x * 4, s, w * 4);
        else { uint8_t *d = fb + j * fb_pitch + x * 3; for (int i = 0; i < w; i++) { d[0] = s[i]; d[1] = s[i] >> 8; d[2] = s[i] >> 16; d += 3; } }
    }
}

/* écrit un pixel directement à l'écran (curseur dessiné par-dessus l'image composée) */
void gfx_fb_plot(int x, int y, uint32_t c) {
    if (x < 0 || y < 0 || x >= screen.w || y >= screen.h) return;
    if (y < 2160) force[y] = 1;
    if (fb_bpp == 32) *(uint32_t *)(fb + y * fb_pitch + x * 4) = c;
    else { uint8_t *d = fb + y * fb_pitch + x * 3; d[0] = c; d[1] = c >> 8; d[2] = c >> 16; }
}

surface_t *surface_new(int w, int h) {
    surface_t *s = kmalloc(sizeof *s);
    s->w = w; s->h = h;
    s->nuit = 0;                               /* sinon un reste de mémoire assombrissait le dessin */
    s->px = kcalloc(w * h * 4);
    reset_clip(s);
    return s;
}

void surface_free(surface_t *s) { if (s) { kfree(s->px); kfree(s); } }

/* Quand une seule partie de l'écran change, on pose une limite : tout ce qui est dessiné à côté est ignoré. */
static rect_t limite;
static bool limitee;

void set_clip(surface_t *s, rect_t r) {
    int x0 = r.x < 0 ? 0 : r.x, y0 = r.y < 0 ? 0 : r.y;
    int x1 = r.x + r.w > s->w ? s->w : r.x + r.w, y1 = r.y + r.h > s->h ? s->h : r.y + r.h;
    if (limitee && s->px == screen.px) {
        if (x0 < limite.x) x0 = limite.x;
        if (y0 < limite.y) y0 = limite.y;
        if (x1 > limite.x + limite.w) x1 = limite.x + limite.w;
        if (y1 > limite.y + limite.h) y1 = limite.y + limite.h;
    }
    s->clip = (rect_t){ x0, y0, x1 > x0 ? x1 - x0 : 0, y1 > y0 ? y1 - y0 : 0 };
}
void reset_clip(surface_t *s) { set_clip(s, (rect_t){ 0, 0, s->w, s->h }); }
void gfx_limiter(rect_t r) { limitee = false; set_clip(&screen, r); limite = screen.clip; limitee = true; }
void gfx_liberer(void) { limitee = false; reset_clip(&screen); }

/* Apparence sombre des applications dessinées en clair : les surfaces pâles deviennent foncées,
 * le texte et les traits foncés deviennent clairs ; les couleurs vives ne bougent pas. */
static uint32_t assombrir(uint32_t c, bool ecriture) {
    int r = (c >> 16) & 255, g = (c >> 8) & 255, b = c & 255, a = c >> 24;
    int mx = r > g ? r : g, mn = r < g ? r : g;
    if (b > mx) mx = b;
    if (b < mn) mn = b;
    if (mx - mn > (ecriture ? 90 : 70)) return c;
    int l = (r * 3 + g * 6 + b) / 10;
    if (ecriture) return l < 140 ? (c & 0xFF000000u) | 0xE8EAF6 : c;
    if (l > 150) { int v = (255 - l) / 4; return ((uint32_t)a << 24) | ((34 + v) << 16) | ((37 + v) << 8) | (54 + v); }
    if (l < 80 && a < 160) return ((uint32_t)a << 24) | 0xD8DCFF;
    return c;
}
#define NUIT(s, c) do { if ((s)->nuit) (c) = assombrir((c), false); } while (0)

uint32_t blend(uint32_t d, uint32_t s, int a) {
    if (a >= 255) return s | 0xFF000000u;
    if (a <= 0) return d;
    uint32_t rb = ((s & 0xFF00FF) * a + (d & 0xFF00FF) * (255 - a)) >> 8;
    uint32_t g  = ((s & 0x00FF00) * a + (d & 0x00FF00) * (255 - a)) >> 8;
    return 0xFF000000u | (rb & 0xFF00FF) | (g & 0x00FF00);
}

static inline void plot(surface_t *s, int x, int y, uint32_t c, int a) {
    rect_t k = s->clip;
    if (x < k.x || y < k.y || x >= k.x + k.w || y >= k.y + k.h) return;
    uint32_t *p = &s->px[y * s->w + x];
    *p = blend(*p, c, a);
}

static void span(surface_t *s, int y, int x0, int x1, uint32_t c, int a) {
    rect_t k = s->clip;
    if (y < k.y || y >= k.y + k.h) return;
    if (x0 < k.x) x0 = k.x;
    if (x1 > k.x + k.w) x1 = k.x + k.w;
    uint32_t *p = &s->px[y * s->w];
    if (a >= 255) { uint32_t v = c | 0xFF000000u; for (int x = x0; x < x1; x++) p[x] = v; }
    else if (a > 0) {
        /* même calcul que blend(), mais la part de la couleur est préparée une fois pour toute la ligne */
        uint32_t inv = 255 - a, rb = (c & 0xFF00FF) * a, g = (c & 0x00FF00) * a;
        for (int x = x0; x < x1; x++) {
            uint32_t d = p[x];
            p[x] = 0xFF000000u | ((((d & 0xFF00FF) * inv + rb) >> 8) & 0xFF00FF) | ((((d & 0x00FF00) * inv + g) >> 8) & 0x00FF00);
        }
    }
}

void fill_rect(surface_t *s, int x, int y, int w, int h, uint32_t c) {
    NUIT(s, c);
    int a = c >> 24;
    for (int j = y; j < y + h; j++) span(s, j, x, x + w, c, a);
}

static float fsqrt(float v) { float r; __asm__("fsqrt" : "=t"(r) : "0"(v)); return r; }

/* couverture (0..255) d'un pixel dans un coin arrondi de rayon r */
static int corner_cov(float dx, float dy, float r) {
    float d2 = dx * dx + dy * dy, dedans = r - 0.5f, dehors = r + 0.5f;
    if (dedans > 0 && d2 <= dedans * dedans) return 255;
    if (d2 >= dehors * dehors) return 0;
    float d = fsqrt(d2);
    float c = r - d + 0.5f;
    if (c <= 0) return 0;
    if (c >= 1) return 255;
    return (int)(c * 255);
}

void fill_round(surface_t *s, int x, int y, int w, int h, int r, uint32_t c) {
    fill_round_grad(s, x, y, w, h, r, c, c);
}

void fill_round_grad(surface_t *s, int x, int y, int w, int h, int r, uint32_t top, uint32_t bot) {
    if (r * 2 > h) r = h / 2;
    if (r * 2 > w) r = w / 2;
    if (y + h <= s->clip.y || y >= s->clip.y + s->clip.h || x + w <= s->clip.x || x >= s->clip.x + s->clip.w) return;
    NUIT(s, top); NUIT(s, bot);
    for (int j = 0; j < h; j++) {
        uint32_t c = top == bot ? top : blend(top, bot, h > 1 ? j * 255 / (h - 1) : 0);
        int a = top == bot ? (int)(top >> 24) : (int)(top >> 24) + ((int)(bot >> 24) - (int)(top >> 24)) * j / (h > 1 ? h - 1 : 1);
        int cy = j < r ? r : (j >= h - r ? h - r - 1 : -1);
        if (cy < 0) { span(s, y + j, x, x + w, c, a); continue; }
        float dy = j < r ? (r - (j + 0.5f)) : ((j + 0.5f) - (h - r));
        for (int i = 0; i < r; i++) {
            float dx = r - (i + 0.5f);
            int cov = corner_cov(dx, dy, r);
            if (cov) {
                plot(s, x + i, y + j, c, cov * a / 255);
                plot(s, x + w - 1 - i, y + j, c, cov * a / 255);
            }
        }
        span(s, y + j, x + r, x + w - r, c, a);
    }
}

void stroke_round(surface_t *s, int x, int y, int w, int h, int r, uint32_t c) {
    NUIT(s, c);
    int a = c >> 24;
    if (r * 2 > h) r = h / 2;
    if (r * 2 > w) r = w / 2;
    span(s, y, x + r, x + w - r, c, a);
    span(s, y + h - 1, x + r, x + w - r, c, a);
    for (int j = r; j < h - r; j++) { plot(s, x, y + j, c, a); plot(s, x + w - 1, y + j, c, a); }
    for (int j = 0; j < r; j++)
        for (int i = 0; i < r; i++) {
            float dx = r - (i + 0.5f), dy = r - (j + 0.5f);
            float d2 = dx * dx + dy * dy;
            if (d2 >= (r + 0.5f) * (r + 0.5f) || (r > 1 && d2 <= (r - 1.5f) * (r - 1.5f))) continue;   /* hors du trait */
            float d = fsqrt(d2);
            float cov = 1.0f - __builtin_fabsf(d - (r - 0.5f));
            if (cov <= 0) continue;
            int aa = (int)(cov * a);
            plot(s, x + i, y + j, c, aa);
            plot(s, x + w - 1 - i, y + j, c, aa);
            plot(s, x + i, y + h - 1 - j, c, aa);
            plot(s, x + w - 1 - i, y + h - 1 - j, c, aa);
        }
}

void fill_circle(surface_t *s, int cx, int cy, int r, uint32_t c) {
    fill_round(s, cx - r, cy - r, r * 2, r * 2, r, c);
}

void gradient_v(surface_t *s, int x, int y, int w, int h, uint32_t t, uint32_t b) {
    for (int j = 0; j < h; j++) {
        int k = h > 1 ? j * 255 / (h - 1) : 0;
        uint32_t c = blend(t, b, k);
        int at = t >> 24, ab = b >> 24;
        span(s, y + j, x, x + w, c, at + (ab - at) * k / 255);
    }
}

void draw_line(surface_t *s, int x0, int y0, int x1, int y1, uint32_t c) {
    int dx = x1 > x0 ? x1 - x0 : x0 - x1, dy = y1 > y0 ? y0 - y1 : y1 - y0;
    NUIT(s, c);
    int sx = x0 < x1 ? 1 : -1, sy = y0 < y1 ? 1 : -1, err = dx + dy, a = c >> 24;
    for (;;) {
        plot(s, x0, y0, c, a);
        if (x0 == x1 && y0 == y1) break;
        int e2 = 2 * err;
        if (e2 >= dy) { err += dy; x0 += sx; }
        if (e2 <= dx) { err += dx; y0 += sy; }
    }
}

void blit(surface_t *d, surface_t *src, int dx, int dy) {
    rect_t k = d->clip;
    for (int y = 0; y < src->h; y++) {
        int ty = dy + y;
        if (ty < k.y || ty >= k.y + k.h) continue;
        int x0 = 0, x1 = src->w;
        if (dx + x0 < k.x) x0 = k.x - dx;
        if (dx + x1 > k.x + k.w) x1 = k.x + k.w - dx;
        if (x1 > x0) memcpy(&d->px[ty * d->w + dx + x0], &src->px[y * src->w + x0], (x1 - x0) * 4);
    }
}

void blit_round_from(surface_t *d, surface_t *src, int x, int y, int w, int h, int r) {
    rect_t k = d->clip;
    int gauche = x < k.x ? k.x : x, droite = x + w;
    if (droite > k.x + k.w) droite = k.x + k.w;
    if (droite > src->w) droite = src->w;
    for (int j = 0; j < h; j++) {
        int ty = y + j;
        if (ty < k.y || ty >= k.y + k.h || ty >= src->h) continue;
        float dy = -1;
        if (j < r) dy = r - (j + 0.5f);
        else if (j >= h - r) dy = (j + 0.5f) - (h - r);
        /* le milieu de la ligne est recopié d'un bloc ; seuls les coins arrondis se calculent point par point */
        int a = gauche, b = droite;
        if (dy >= 0) { if (a < x + r) a = x + r; if (b > x + w - r) b = x + w - r; }
        if (b > a) memcpy(&d->px[ty * d->w + a], &src->px[ty * src->w + a], (b - a) * 4);
        if (dy < 0) continue;
        for (int cote = 0; cote < 2; cote++) {
            int i0 = cote ? w - r : 0;
            if (i0 < 0) i0 = 0;
            for (int i = i0; i < i0 + r && i < w; i++) {
                int tx = x + i;
                if (tx < gauche || tx >= droite) continue;
                float dx = i < r ? r - (i + 0.5f) : (i + 0.5f) - (w - r);
                int cov = corner_cov(dx, dy, r);
                if (!cov) continue;
                uint32_t *p = &d->px[ty * d->w + tx];
                *p = blend(*p, src->px[ty * src->w + tx], cov);
            }
        }
    }
}

void shadow(surface_t *s, int x, int y, int w, int h, int r, int size, int strength) {
    for (int i = 1; i <= size; i++) {
        int a = strength * (size - i + 1) * (size - i + 1) / (size * size);
        stroke_round(s, x - i, y - i + size / 3, w + 2 * i, h + 2 * i, r + i, RGBA(0, 0, 0, a));
    }
}

/* flou « boîte » séparable ; 3 passes donnent un rendu proche d'un flou gaussien */
static void blur_line(uint32_t *p, int n, int step, int r, uint32_t *tmp) {
    for (int i = 0; i < n; i++) tmp[i] = p[i * step];
    uint32_t sr = 0, sg = 0, sb = 0;
    int win = 2 * r + 1;
    for (int i = -r; i <= r; i++) {
        uint32_t c = tmp[i < 0 ? 0 : (i >= n ? n - 1 : i)];
        sr += (c >> 16) & 255; sg += (c >> 8) & 255; sb += c & 255;
    }
    for (int i = 0; i < n; i++) {
        p[i * step] = 0xFF000000u | ((sr / win) << 16) | ((sg / win) << 8) | (sb / win);
        int out = i - r, in = i + r + 1;
        uint32_t co = tmp[out < 0 ? 0 : out], ci = tmp[in >= n ? n - 1 : in];
        sr += ((ci >> 16) & 255) - ((co >> 16) & 255);
        sg += ((ci >> 8) & 255) - ((co >> 8) & 255);
        sb += (ci & 255) - (co & 255);
    }
}

void blur(surface_t *s, int r, int passes) {
    uint32_t *tmp = kmalloc((s->w > s->h ? s->w : s->h) * 4);
    while (passes--) {
        for (int y = 0; y < s->h; y++) blur_line(&s->px[y * s->w], s->w, 1, r, tmp);
        for (int x = 0; x < s->w; x++) blur_line(&s->px[x], s->h, s->w, r, tmp);
    }
    kfree(tmp);
}

/* ---------------- texte ---------------- */
int utf8_next(const char **pp) {
    const uint8_t *p = (const uint8_t *)*pp;
    int c = *p;
    if (c < 0x80) { *pp += 1; return c; }
    if ((c & 0xE0) == 0xC0 && (p[1] & 0xC0) == 0x80) { *pp += 2; return ((c & 0x1F) << 6) | (p[1] & 0x3F); }
    if ((c & 0xF0) == 0xE0 && (p[1] & 0xC0) == 0x80 && (p[2] & 0xC0) == 0x80) {
        *pp += 3;
        int cp = ((c & 0x0F) << 12) | ((p[1] & 0x3F) << 6) | (p[2] & 0x3F);
        if (cp == 0x2019) return '\'';
        if (cp == 0x2014 || cp == 0x2013) return '-';
        if (cp == 0x2022) return 0xB7;
        if (cp == 0x2026) return '.';
        if (cp == 0x201C || cp == 0x201D) return '"';
        if (cp == 0x2018) return '\'';
        if (cp == 0x2192) return '>';
        if (cp == 0x20AC) return 0xA4;
        return '?';
    }
    if ((c & 0xF8) == 0xF0 && (p[1] & 0xC0) == 0x80 && (p[2] & 0xC0) == 0x80 && (p[3] & 0xC0) == 0x80) { *pp += 4; return '?'; }   /* émojis */
    *pp += 1;
    return c;                          /* octet Latin-1 brut */
}

static const glyph_t *glyph(const font_t *f, int cp) {
    if (cp < 32 || cp > 255) cp = '?';
    return &f->glyphs[cp - 32];
}

int text_width(const font_t *f, const char *s) {
    int w = 0;
    while (*s) w += glyph(f, utf8_next(&s))->adv;
    return w;
}

void draw_text(surface_t *s, const font_t *f, int x, int y, const char *str, uint32_t c) {
    if (s->nuit) c = assombrir(c, true);
    int ca = c >> 24;
    rect_t k = s->clip;
    while (*str) {
        const glyph_t *g = glyph(f, utf8_next(&str));
        const uint8_t *bm = f->data + g->off;
        int gx = x + g->x0;
        int i0 = k.x > gx ? k.x - gx : 0, i1 = k.x + k.w - gx < g->w ? k.x + k.w - gx : g->w;
        int j0 = k.y > y ? k.y - y : 0, j1 = k.y + k.h - y < f->height ? k.y + k.h - y : f->height;
        for (int j = j0; j < j1; j++) {
            const uint8_t *ligne = bm + j * g->w;
            uint32_t *p = s->px + (y + j) * s->w + gx;
            for (int i = i0; i < i1; i++) {
                int a = ligne[i];
                if (!a) continue;
                if (ca != 255) a = a * ca / 255;
                p[i] = a >= 255 ? c | 0xFF000000u : blend(p[i], c, a);
            }
        }
        x += g->adv;
    }
}

void draw_text_center(surface_t *s, const font_t *f, rect_t r, const char *str, uint32_t c) {
    draw_text(s, f, r.x + (r.w - text_width(f, str)) / 2, r.y + (r.h - f->height) / 2, str, c);
}
