/* BTOS — capture d'écran (BMP) et visionneuse d'images (BMP, PNG, JPEG). */
#include "systeme.h"
#include "wm.h"
#include "vfs.h"
#include "png.h"
#include "jpeg.h"
#include "fichiers.h"
#include "images.h"

static void ecrire32(uint8_t *p, uint32_t v) { p[0] = v; p[1] = v >> 8; p[2] = v >> 16; p[3] = v >> 24; }
static uint32_t lire32(const uint8_t *p) { return p[0] | (p[1] << 8) | (p[2] << 16) | ((uint32_t)p[3] << 24); }

/* enregistre l'image dans /Images ; renvoie faux s'il n'y a pas assez de place */
bool image_enregistrer(const surface_t *s, const char *nom) {
    int w = s->w, h = s->h, ligne = (w * 3 + 3) & ~3;
    uint32_t taille = 54 + (uint32_t)ligne * h;
    size_t libre = heap_total() - heap_used();
    if (libre < taille * 3) return false;
    uint8_t *b = kcalloc(taille);
    if (!b) return false;
    b[0] = 'B'; b[1] = 'M';
    ecrire32(b + 2, taille); ecrire32(b + 10, 54); ecrire32(b + 14, 40);
    ecrire32(b + 18, w); ecrire32(b + 22, h);
    b[26] = 1; b[28] = 24;
    ecrire32(b + 34, taille - 54);
    for (int y = 0; y < h; y++) {
        uint8_t *d = b + 54 + (uint32_t)(h - 1 - y) * ligne;       /* les BMP vont de bas en haut */
        const uint32_t *src = s->px + (uint32_t)y * w;
        for (int x = 0; x < w; x++) { d[x * 3] = src[x]; d[x * 3 + 1] = src[x] >> 8; d[x * 3 + 2] = src[x] >> 16; }
    }
    char chemin[128];
    vfs_mkdir("/Images");
    nom_libre("/Images", nom, chemin, sizeof chemin);
    bool ok = vfs_write(chemin, b, taille) != 0;
    kfree(b);
    if (ok) { char m[160]; snprintf(m, sizeof m, "Image enregistrée : %s", chemin); wm_notify(m); }
    else wm_notify("Impossible d'enregistrer l'image.");
    return ok;
}

static uint32_t *bmp_decode(const uint8_t *d, int len, int *w, int *h) {
    if (len < 54 || d[0] != 'B' || d[1] != 'M') return 0;
    uint32_t debut = lire32(d + 10);
    int32_t l = lire32(d + 18), ht = lire32(d + 22);
    int bpp = d[28] | (d[29] << 8);
    bool bas_en_haut = ht > 0;
    if (ht < -4096) return 0;                  /* valeur absurde : la négation déborderait */
    if (ht < 0) ht = -ht;
    if (l <= 0 || ht <= 0 || l > 4096 || ht > 4096 || (bpp != 24 && bpp != 32) || lire32(d + 30) > 3) return 0;
    uint32_t ligne = ((uint32_t)l * (bpp / 8) + 3) & ~3u;
    if (debut > (uint32_t)len || (uint64_t)ligne * ht > (uint32_t)len - debut) return 0;
    uint32_t *px = kmalloc((size_t)l * ht * 4);
    if (!px) return 0;
    for (int y = 0; y < ht; y++) {
        const uint8_t *s = d + debut + (uint32_t)(bas_en_haut ? ht - 1 - y : y) * ligne;
        for (int x = 0; x < l; x++, s += bpp / 8) px[y * l + x] = RGB(s[2], s[1], s[0]);
    }
    *w = l; *h = ht;
    return px;
}

uint32_t *image_charger(const char *chemin, int *w, int *h) {
    vfs_file_t *f = vfs_find(chemin);
    if (!f || f->is_dir || f->size < 8) return 0;
    const uint8_t *d = f->data;
    if (d[0] == 0xFF && d[1] == 0xD8) return jpeg_decode(d, f->size, w, h);
    if (d[0] == 0x89 && d[1] == 'P') return png_decode(d, f->size, w, h);
    return bmp_decode(d, f->size, w, h);
}

/* dessine l'image dans le rectangle (réduite en moyennant, centrée ; « remplir » couvre tout) */
void image_dessiner(surface_t *s, rect_t r, const uint32_t *px, int iw, int ih, bool remplir) {
    if (iw <= 0 || ih <= 0 || r.w <= 0 || r.h <= 0) return;
    int dw, dh;
    bool large = (long long)iw * r.h > (long long)ih * r.w;
    if (large != remplir) { dw = r.w; dh = (int)((uint32_t)ih * r.w / iw); }
    else { dh = r.h; dw = (int)((uint32_t)iw * r.h / ih); }
    if (!remplir && iw <= r.w && ih <= r.h) { dw = iw; dh = ih; }
    if (dw < 1) dw = 1;
    if (dh < 1) dh = 1;
    int x0 = r.x + (r.w - dw) / 2, y0 = r.y + (r.h - dh) / 2;
    rect_t k = s->clip;
    for (int j = 0; j < dh; j++) {
        int y = y0 + j;
        if (y < k.y || y >= k.y + k.h || y < r.y || y >= r.y + r.h) continue;
        int sy = (uint32_t)j * ih / dh, sy2 = (uint32_t)(j + 1) * ih / dh;
        if (sy2 <= sy) sy2 = sy + 1;
        for (int i = 0; i < dw; i++) {
            int x = x0 + i;
            if (x < k.x || x >= k.x + k.w || x < r.x || x >= r.x + r.w) continue;
            int sx = (uint32_t)i * iw / dw, sx2 = (uint32_t)(i + 1) * iw / dw;
            if (sx2 <= sx) sx2 = sx + 1;
            uint32_t a = 0, rr = 0, g = 0, b = 0, n = 0;
            for (int v = sy; v < sy2; v++)
                for (int u = sx; u < sx2; u++) {
                    uint32_t c = px[v * iw + u];
                    a += c >> 24; rr += (c >> 16) & 255; g += (c >> 8) & 255; b += c & 255; n++;
                }
            uint32_t c = RGB(rr / n, g / n, b / n);
            uint32_t *p = &s->px[y * s->w + x];
            *p = a / n >= 255 ? c : blend(*p, c, a / n);
        }
    }
}

/* ================================================================ visionneuse */
typedef struct { char chemin[128]; uint32_t *px; int w, h; int survol; } vue_t;

static bool dans(rect_t r, int x, int y) { return x >= r.x && y >= r.y && x < r.x + r.w && y < r.y + r.h; }

static void charger(window_t *win, const char *chemin) {
    vue_t *v = win->data;
    if (v->px) { kfree(v->px); v->px = 0; }
    strncpy(v->chemin, chemin, sizeof v->chemin - 1);
    v->px = image_charger(v->chemin, &v->w, &v->h);
    snprintf(win->title, sizeof win->title, "Images - %s", vfs_basename(v->chemin));
    wm_dirty();
}

/* image précédente ou suivante du même dossier */
static void voisine(window_t *win, int sens) {
    vue_t *v = win->data;
    char dir[128]; strncpy(dir, v->chemin, sizeof dir);
    char *sl = 0; for (char *p = dir; *p; p++) if (*p == '/') sl = p;
    if (sl && sl != dir) *sl = 0; else strcpy(dir, "/");
    static const char *noms[128];
    int n = 0, ici = -1;
    for (int i = 0; i < vfs_count() && n < 128; i++) {
        vfs_file_t *f = vfs_get(i);
        if (f->is_dir || !vfs_in_dir(f->name, dir) || !est_image(f->name)) continue;
        if (!stricmp(f->name, v->chemin)) ici = n;
        noms[n++] = f->name;
    }
    if (n) charger(win, noms[(ici + sens + n) % n]);
}

static const char *BOUTONS[] = { "Précédente", "Suivante", "Fond d'écran", "Corbeille" };
static rect_t bouton(rect_t c, int i) { return (rect_t){ c.w / 2 - 250 + i * 126, c.h - 42, 118, 32 }; }

static void peindre(window_t *win, surface_t *s, rect_t c) {
    vue_t *v = win->data;
    const theme_t *T = theme_ui();
    fill_round(s, c.x, c.y, c.w, c.h, 10, RGB(18, 19, 27));
    rect_t z = { c.x + 8, c.y + 8, c.w - 16, c.h - 62 };
    if (v->px) image_dessiner(s, z, v->px, v->w, v->h, false);
    else draw_text_center(s, font_ui, z, "Image illisible", RGB(190, 194, 214));
    for (int i = 0; i < 4; i++) {
        rect_t r = bouton(c, i); r.x += c.x; r.y += c.y;
        fill_round(s, r.x, r.y, r.w, r.h, 9, v->survol == i + 1 ? accent() : T->carte);
        draw_text_center(s, font_ui, r, BOUTONS[i], v->survol == i + 1 ? RGB(255, 255, 255) : T->texte);
    }
}

static int sous(window_t *win, int x, int y) {
    rect_t c = wm_client(win);
    for (int i = 0; i < 4; i++) if (dans(bouton(c, i), x, y)) return i + 1;
    return 0;
}

static void souris(window_t *win, int ev, int x, int y) {
    if (ev != EV_DOWN && ev != EV_DBLCLICK) return;
    vue_t *v = win->data;
    switch (sous(win, x, y)) {
    case 1: voisine(win, -1); break;
    case 2: voisine(win, 1); break;
    case 3:
        strncpy(P.image, v->chemin, sizeof P.image - 1);
        P.fond = NB_FONDS;
        prefs_enregistrer();
        wm_refaire_fond();
        wm_notify("Fond d'écran changé.");
        break;
    case 4: {
        char c[128]; strncpy(c, v->chemin, sizeof c);
        voisine(win, 1);
        bool seule = !stricmp(c, v->chemin);
        jeter(c);
        wm_notify("Image mise à la corbeille.");
        if (seule) wm_close(win);
        break;
    }
    }
}

static bool survol(window_t *win, int x, int y) {
    vue_t *v = win->data;
    int i = sous(win, x, y);
    if (i == v->survol) return false;
    v->survol = i;
    return true;
}

static void touche(window_t *win, int k) {
    if (k == KEY_LEFT) voisine(win, -1);
    else if (k == KEY_RIGHT || k == ' ') voisine(win, 1);
}

static void fermeture(window_t *win) {
    vue_t *v = win->data;
    if (v->px) kfree(v->px);
    kfree(v);
    win->data = 0;
}

window_t *app_visionneuse(const char *chemin) {
    window_t *win = wm_open("Images", ICON_IMAGE, 700, 500);
    win->data = kcalloc(sizeof(vue_t));
    win->paint = peindre; win->mouse = souris; win->hover = survol; win->key = touche; win->on_close = fermeture;
    charger(win, chemin);
    return win;
}
