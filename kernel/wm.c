/* BTOS — gestionnaire de fenêtres « Verre » : fond d'écran, fenêtres translucides,
 * dock, menu Démarrer, icônes du bureau, curseur. Tout est redessiné à chaque image
 * dans un tampon hors écran puis copié vers l'écran. */
#include "acpi.h"
#include "wm.h"
#include "vfs.h"
#include "net.h"
#include "reglages.h"
#include "logo.h"
#include "systeme.h"
#include "surcouches.h"
#include "images.h"
#include "fichiers.h"
#include "creation.h"
#include "agenda.h"
#include "son.h"

static surface_t *wall, *wall_blur;
static window_t *windows;
static void anim_depart(window_t *w, bool vers_dock);
static void anim_ouvrir(window_t *w);
static void anim_oublier(window_t *w);
static bool plein_devant(void);
static bool dock_peut_rentrer(void);
static window_t *focused;
static int mx, my;
static uint8_t mbtn;
static bool dirty = true;
static bool dock_cache = true;     /* masquage automatique : le dock doit rentrer */
static int dock_pos = 1000;        /* 0 : sorti, 1000 : rentré sous l'écran */
static bool capture_demandee;
static uint32_t derniere_action;
static uint32_t repos, debut_mesure;
static int charge;
int wm_charge(void) { return charge; }
static int aimant;                /* zone visée pendant qu'on déplace une fenêtre */
static int last_minute = -1;

/* interactions en cours */
static window_t *drag_win, *resize_win, *capture_win;
static int drag_dx, drag_dy;
static int bords;                        /* bords tirés : 1 gauche, 2 droit, 4 bas */
static rect_t avant_taille;
static int hover_btn_win_id = -1;      /* bouton de barre de titre survolé */
static window_t *hover_win;
static int hover_dock = -1, hover_desk = -1;
static int sel_desk = -1;
static uint32_t last_click_tick; static int last_click_x, last_click_y;

static char notif[128]; static uint32_t notif_until;
char tz_name[8] = "Paris"; int tz_offset = 1;

static inline void outw(uint16_t p, uint16_t v) { __asm__ volatile("outw %0,%1" :: "a"(v), "Nd"(p)); }
void power_off(void) {
    acpi_off();                                          /* vrai PC */
    outw(0x604, 0x2000); outw(0xB004, 0x2000); outw(0x4004, 0x3400);
    wm_message_box("Arrêt", "Vous pouvez maintenant éteindre l'ordinateur.");
}
void reboot(void) {
    for (int i = 0; i < 100000 && (inb(0x64) & 2); i++) io_wait();   /* absent sur certains PC */
    outb(0x64, 0xFE);
    sleep_ms(200);
    acpi_reset();                               /* PC sans contrôleur clavier 8042 */
    outb(0xCF9, 0x06);                          /* puis le registre de réinitialisation du chipset */
    for (;;) __asm__ volatile("hlt");
}

void wm_dirty(void) { dirty = true; }

static void (*idle_fns[8])(void); static int nidle;
void wm_add_idle(void (*fn)(void)) { if (nidle < 8) idle_fns[nidle++] = fn; }
window_t *wm_focused(void) { return focused; }

bool wm_alive(window_t *w) {
    for (window_t *i = windows; i; i = i->next) if (i == w) return !w->closed;
    return false;
}

/* la fenêtre occupe tout l'écran (agrandie avec le réglage « plein écran ») */
static bool plein(const window_t *w) { return w->maximized && !w->x && !w->y && w->w == screen.w && w->h == screen.h; }

rect_t wm_client(window_t *w) {
    if (plein(w)) return (rect_t){ 0, TITLE_H, w->w, w->h - TITLE_H };
    return (rect_t){ w->x + 8, w->y + TITLE_H, w->w - 16, w->h - TITLE_H - 8 };
}

/* ======================================================= fond d'écran (fonds.c) */
void wm_refaire_fond(void) {
    if (!wall) wall = surface_new(screen.w, screen.h);
    if (!wall_blur) wall_blur = surface_new(screen.w, screen.h);
    bool image = false;
    if (P.fond == NB_FONDS) {
        int iw, ih;
        uint32_t *px = image_charger(P.image, &iw, &ih);
        if (px) {
            memset(wall->px, 0, screen.w * screen.h * 4);
            image_dessiner(wall, (rect_t){ 0, 0, screen.w, screen.h }, px, iw, ih, true);
            kfree(px);
            image = true;
        }
    }
    if (!image) fond_dessiner(wall, P.fond < NB_FONDS ? P.fond : 0);
    memcpy(wall_blur->px, wall->px, screen.w * screen.h * 4);
    blur(wall_blur, 22, 3);
    dirty = true;
}

/* panneau de verre aux couleurs du thème (uni si la transparence est coupée) */
void wm_verre(surface_t *s, rect_t r, int rayon) {
    shadow(s, r.x, r.y, r.w, r.h, rayon, 16, 60);
    if (P.transparence) {
        blit_round_from(s, wall_blur, r.x, r.y, r.w, r.h, rayon);
        fill_round(s, r.x, r.y, r.w, r.h, rayon, P.sombre ? RGBA(26, 28, 42, 212) : RGBA(248, 249, 255, 186));
    } else fill_round(s, r.x, r.y, r.w, r.h, rayon, theme_ui()->panneau);
    stroke_round(s, r.x, r.y, r.w, r.h, rayon, P.sombre ? RGBA(255, 255, 255, 40) : RGBA(255, 255, 255, 170));
}

/* ======================================================= icônes */
static void brush(surface_t *s, int x0, int y0, int x1, int y1, int r, uint32_t c) {
    int dx = x1 - x0, dy = y1 - y0;
    int n = (dx < 0 ? -dx : dx) > (dy < 0 ? -dy : dy) ? (dx < 0 ? -dx : dx) : (dy < 0 ? -dy : dy);
    if (!n) n = 1;
    for (int i = 0; i <= n; i++) fill_circle(s, x0 + dx * i / n, y0 + dy * i / n, r, c);
}

static void icon_base(surface_t *s, int x, int y, int sz, uint32_t top, uint32_t bot) {
    int r = sz * 26 / 100;
    fill_round_grad(s, x, y, sz, sz, r, top, bot);
    fill_round(s, x + 1, y + 1, sz - 2, sz / 2, r, RGBA(255, 255, 255, 40));
    stroke_round(s, x, y, sz, sz, r, RGBA(255, 255, 255, 90));
}

static void icone_dessin(surface_t *s, int type, int x, int y, int sz);
/* Dessiner une icône forme par forme coûte cher (coins lissés, traits). On la dessine une fois sur noir puis
 * une fois sur blanc : la différence donne sa transparence. Ensuite, il n'y a plus qu'à la recopier. */
#define ICONES_GARDEES 96
#define ICONE_MAX 96
typedef struct { int type, sz; uint32_t *px; uint32_t age; } icone_t;      /* px : couleurs prémultipliées + alpha */
static icone_t icones[ICONES_GARDEES];
static uint32_t icone_horloge;

static icone_t *icone_preparer(int type, int sz) {
    icone_t *libre = &icones[0];
    for (int i = 0; i < ICONES_GARDEES; i++) {
        icone_t *c = &icones[i];
        if (c->px && c->type == type && c->sz == sz) { c->age = ++icone_horloge; return c; }
        if (c->age < libre->age) libre = c;
    }
    int m = sz / 8 + 2, t = sz + 2 * m;
    surface_t *noir = surface_new(t, t), *blanc = surface_new(t, t);
    for (int i = 0; i < t * t; i++) { noir->px[i] = 0xFF000000u; blanc->px[i] = 0xFFFFFFFFu; }
    icone_dessin(noir, type, m, m, sz);
    icone_dessin(blanc, type, m, m, sz);
    for (int i = 0; i < t * t; i++) {
        int a = 255 - ((int)((blanc->px[i] >> 8) & 255) - (int)((noir->px[i] >> 8) & 255));
        a = a < 3 ? 0 : a > 252 ? 255 : a;
        noir->px[i] = (noir->px[i] & 0xFFFFFF) | ((uint32_t)a << 24);
    }
    if (libre->px) kfree(libre->px);
    libre->type = type; libre->sz = sz; libre->px = noir->px; libre->age = ++icone_horloge;
    noir->px = 0;
    kfree(noir);
    surface_free(blanc);
    return libre;
}

void draw_icon(surface_t *s, int type, int x, int y, int sz) {
    if (sz <= 0 || sz > ICONE_MAX) {                        /* les très grandes (rares) sont dessinées directement */
        int n = s->nuit;
        s->nuit = 0;
        icone_dessin(s, type, x, y, sz);
        s->nuit = n;
        return;
    }
    icone_t *c = icone_preparer(type, sz);
    int m = sz / 8 + 2, t = sz + 2 * m;
    rect_t k = s->clip;
    int ox = x - m, oy = y - m;
    int x0 = k.x > ox ? k.x - ox : 0, y0 = k.y > oy ? k.y - oy : 0;
    int x1 = k.x + k.w < ox + t ? k.x + k.w - ox : t, y1 = k.y + k.h < oy + t ? k.y + k.h - oy : t;
    for (int j = y0; j < y1; j++) {
        const uint32_t *src = c->px + j * t + x0;
        uint32_t *d = s->px + (oy + j) * s->w + ox + x0;
        for (int i = x0; i < x1; i++, src++, d++) {
            uint32_t p = *src, a = p >> 24;
            if (a == 255) *d = p;
            else if (a) {
                uint32_t inv = 255 - a, v = *d;
                uint32_t rb = (((v & 0xFF00FF) * inv) >> 8) & 0xFF00FF, g = (((v & 0x00FF00) * inv) >> 8) & 0x00FF00;
                *d = 0xFF000000u | ((rb + g) + (p & 0xFFFFFF));
            }
        }
    }
}
static void icone_dessin(surface_t *s, int type, int x, int y, int sz) {
    int u = sz;                         /* unité */
    int lw = sz / 20 > 1 ? sz / 20 : 1;
    switch (type) {
    case ICON_TERMINAL:
        icon_base(s, x, y, sz, RGB(58, 63, 92), RGB(20, 22, 36));
        brush(s, x + u * 24 / 100, y + u * 34 / 100, x + u * 42 / 100, y + u * 50 / 100, lw, RGB(126, 230, 186));
        brush(s, x + u * 42 / 100, y + u * 50 / 100, x + u * 24 / 100, y + u * 66 / 100, lw, RGB(126, 230, 186));
        brush(s, x + u * 50 / 100, y + u * 68 / 100, x + u * 74 / 100, y + u * 68 / 100, lw, RGB(220, 230, 255));
        break;
    case ICON_FILES:
        icon_base(s, x, y, sz, RGB(96, 165, 255), RGB(52, 92, 230));
        fill_round(s, x + u * 20 / 100, y + u * 28 / 100, u * 26 / 100, u * 14 / 100, u / 25 + 1, RGBA(255, 255, 255, 200));
        fill_round(s, x + u * 20 / 100, y + u * 34 / 100, u * 60 / 100, u * 40 / 100, u / 16 + 1, RGBA(255, 255, 255, 235));
        break;
    case ICON_FOLDER:
        fill_round(s, x + u * 8 / 100, y + u * 16 / 100, u * 38 / 100, u * 20 / 100, u / 14 + 1, RGB(240, 168, 40));
        fill_round(s, x + u * 8 / 100, y + u * 24 / 100, u * 84 / 100, u * 62 / 100, u / 10 + 1, RGB(255, 196, 70));
        fill_round(s, x + u * 8 / 100, y + u * 24 / 100, u * 84 / 100, u * 20 / 100, u / 10 + 1, RGBA(255, 255, 255, 60));
        break;
    case ICON_NOTES:
        icon_base(s, x, y, sz, RGB(255, 251, 235), RGB(244, 233, 200));
        fill_round(s, x + 1, y + 1, sz - 2, u * 22 / 100, sz * 26 / 100, RGB(255, 200, 60));
        fill_rect(s, x + 1, y + u * 12 / 100, sz - 2, u * 12 / 100, RGB(255, 200, 60));
        for (int i = 0; i < 4; i++)
            fill_rect(s, x + u * 20 / 100, y + u * (38 + i * 13) / 100, u * (i == 3 ? 36 : 60) / 100, lw, RGBA(90, 80, 60, 160));
        break;
    case ICON_ABOUT:
        icon_base(s, x, y, sz, RGB(178, 120, 255), RGB(102, 64, 220));
        fill_circle(s, x + u / 2, y + u * 30 / 100, u * 7 / 100 + 1, RGB(255, 255, 255));
        fill_round(s, x + u * 43 / 100, y + u * 44 / 100, u * 14 / 100 + 1, u * 34 / 100, u / 16 + 1, RGB(255, 255, 255));
        break;
    case ICON_EXE:
        icon_base(s, x, y, sz, RGB(80, 220, 230), RGB(30, 130, 200));
        fill_round(s, x + u * 18 / 100, y + u * 24 / 100, u * 64 / 100, u * 52 / 100, u / 14 + 1, RGBA(255, 255, 255, 235));
        fill_rect(s, x + u * 18 / 100, y + u * 36 / 100, u * 64 / 100, lw, RGBA(30, 130, 200, 200));
        fill_circle(s, x + u * 26 / 100, y + u * 30 / 100, u / 30 + 1, RGB(255, 95, 87));
        break;
    case ICON_TEXT:
    case ICON_FILE:
        fill_round(s, x + u * 18 / 100, y + u * 8 / 100, u * 64 / 100, u * 84 / 100, u / 12 + 1, RGB(250, 251, 255));
        stroke_round(s, x + u * 18 / 100, y + u * 8 / 100, u * 64 / 100, u * 84 / 100, u / 12 + 1, RGBA(0, 0, 0, 50));
        if (type == ICON_TEXT)
            for (int i = 0; i < 4; i++)
                fill_rect(s, x + u * 28 / 100, y + u * (30 + i * 14) / 100, u * (i == 3 ? 26 : 44) / 100, lw, RGBA(80, 100, 160, 170));
        break;
    case ICON_BROWSER: {
        icon_base(s, x, y, sz, RGB(90, 200, 255), RGB(70, 90, 240));
        int cx = x + u / 2, cy = y + u / 2, r = u * 30 / 100;
        uint32_t c = RGBA(255, 255, 255, 235);
        for (int k = 0; k < lw + 1; k++) stroke_round(s, cx - r + k, cy - r + k, 2 * (r - k), 2 * (r - k), r - k, c);
        for (int k = 0; k < lw; k++) stroke_round(s, cx - r * 45 / 100 + k, cy - r + k, 2 * (r * 45 / 100 - k), 2 * (r - k), r * 45 / 100 - k, c);
        fill_rect(s, cx - r, cy - lw / 2, 2 * r, lw, c);
        fill_rect(s, cx - lw / 2, cy - r, lw, 2 * r, c);
        fill_rect(s, cx - r * 85 / 100, cy - r / 2, r * 170 / 100, lw > 1 ? lw - 1 : 1, c);
        fill_rect(s, cx - r * 85 / 100, cy + r / 2, r * 170 / 100, lw > 1 ? lw - 1 : 1, c);
        break;
    }
    case ICON_SCREEN: {                     /* moniteur avec flèches d'agrandissement */
        icon_base(s, x, y, sz, RGB(120, 140, 170), RGB(60, 74, 110));
        fill_round(s, x + u * 18 / 100, y + u * 24 / 100, u * 64 / 100, u * 42 / 100, u / 20 + 1, RGBA(255, 255, 255, 235));
        fill_round(s, x + u * 23 / 100, y + u * 29 / 100, u * 54 / 100, u * 32 / 100, u / 30 + 1, RGB(90, 200, 255));
        fill_rect(s, x + u * 46 / 100, y + u * 66 / 100, u * 8 / 100 + 1, u * 8 / 100, RGBA(255, 255, 255, 235));
        fill_round(s, x + u * 34 / 100, y + u * 73 / 100, u * 32 / 100, u * 6 / 100 + 1, 2, RGBA(255, 255, 255, 235));
        break;
    }
    case ICON_DISK: {                       /* disque dur : boîtier gris + voyant bleu */
        icon_base(s, x, y, sz, RGB(150, 160, 180), RGB(80, 90, 112));
        fill_round(s, x + u * 18 / 100, y + u * 30 / 100, u * 64 / 100, u * 40 / 100, u / 12 + 1, RGBA(255, 255, 255, 235));
        fill_rect(s, x + u * 26 / 100, y + u * 52 / 100, u * 30 / 100, u * 4 / 100 + 1, RGB(150, 160, 180));
        fill_round(s, x + u * 64 / 100, y + u * 49 / 100, u * 9 / 100 + 1, u * 9 / 100 + 1, u * 5 / 100 + 1, RGB(80, 120, 255));
        break;
    }
    case ICON_YOUTUBE: {                    /* rectangle rouge arrondi + triangle « lecture » */
        icon_base(s, x, y, sz, RGB(255, 72, 72), RGB(200, 0, 0));
        int cx = x + u * 54 / 100, cy = y + u / 2, h = u * 34 / 100;
        for (int k = 0; k < h; k++) {               /* triangle pointe à droite */
            int half = (h - k) / 2;
            fill_rect(s, cx - h / 2 + k, cy - half, 1, 2 * half + 1, RGB(255, 255, 255));
        }
        break;
    }
    case ICON_REMOTE: {                     /* écran + flèche : affichage d'un autre ordinateur */
        icon_base(s, x, y, sz, RGB(255, 120, 120), RGB(210, 50, 80));
        fill_round(s, x + u * 18 / 100, y + u * 24 / 100, u * 64 / 100, u * 42 / 100, u / 16 + 1, RGBA(255, 255, 255, 240));
        fill_rect(s, x + u * 44 / 100, y + u * 66 / 100, u * 12 / 100, u * 8 / 100, RGBA(255, 255, 255, 240));
        fill_rect(s, x + u * 32 / 100, y + u * 74 / 100, u * 36 / 100, lw, RGBA(255, 255, 255, 240));
        int cx = x + u / 2, cy = y + u * 45 / 100;
        for (int k = 0; k <= u * 12 / 100; k++) fill_rect(s, cx - u * 5 / 100, cy - u * 12 / 100 + k, k * 2 / 3 + 1, 1, RGB(210, 50, 80));
        for (int k = 0; k <= u * 12 / 100; k++) fill_rect(s, cx - u * 5 / 100, cy + u * 12 / 100 - k, k * 2 / 3 + 1, 1, RGB(210, 50, 80));
        break;
    }
    case ICON_AI: {                         /* bulle de discussion avec une étincelle */
        icon_base(s, x, y, sz, RGB(120, 230, 200), RGB(40, 150, 200));
        fill_round(s, x + u * 16 / 100, y + u * 20 / 100, u * 68 / 100, u * 48 / 100, u / 7 + 1, RGBA(255, 255, 255, 240));
        for (int k = 0; k < u * 14 / 100; k++) fill_rect(s, x + u * 26 / 100, y + u * 66 / 100 + k, u * 14 / 100 - k, 1, RGBA(255, 255, 255, 240));
        int cx = x + u / 2, cy = y + u * 44 / 100, r = u * 13 / 100;
        for (int k = -r; k <= r; k++) { int ww = (r - (k < 0 ? -k : k)) / 3 + 1; fill_rect(s, cx - ww, cy + k, ww * 2 + 1, 1, RGB(40, 150, 200)); fill_rect(s, cx + k, cy - ww, 1, ww * 2 + 1, RGB(40, 150, 200)); }
        break;
    }
    case ICON_REGLAGES: {                    /* roue dentée */
        icon_base(s, x, y, sz, RGB(150, 156, 176), RGB(78, 84, 104));
        int cx = x + u / 2, cy = y + u / 2, r = u * 25 / 100, d = u * 9 / 100 + 1;
        uint32_t c = RGB(244, 245, 250);
        static const int px[8] = { 0, 71, 100, 71, 0, -71, -100, -71 }, py[8] = { -100, -71, 0, 71, 100, 71, 0, -71 };
        for (int k = 0; k < 8; k++) fill_circle(s, cx + px[k] * r / 100, cy + py[k] * r / 100, d / 2 + 1, c);
        fill_circle(s, cx, cy, r, c);
        fill_circle(s, cx, cy, u * 10 / 100 + 1, RGB(96, 102, 122));
        break;
    }
    case ICON_CALC: {
        icon_base(s, x, y, sz, RGB(70, 74, 92), RGB(24, 26, 36));
        fill_round(s, x + u * 18 / 100, y + u * 16 / 100, u * 64 / 100, u * 18 / 100, u / 20 + 1, RGB(214, 236, 222));
        for (int l = 0; l < 3; l++)
            for (int k = 0; k < 3; k++)
                fill_round(s, x + u * (18 + k * 23) / 100, y + u * (42 + l * 15) / 100, u * 18 / 100 + 1, u * 11 / 100 + 1, u / 30 + 1,
                           k == 2 ? RGB(255, 160, 50) : RGB(210, 214, 228));
        break;
    }
    case ICON_MONITEUR: {                    /* courbe d'activité */
        icon_base(s, x, y, sz, RGB(40, 46, 60), RGB(14, 16, 24));
        static const int px[7] = { 14, 30, 40, 50, 60, 70, 86 }, py[7] = { 58, 58, 30, 76, 42, 58, 58 };
        for (int k = 0; k < 6; k++) brush(s, x + u * px[k] / 100, y + u * py[k] / 100, x + u * px[k + 1] / 100, y + u * py[k + 1] / 100, lw, RGB(90, 230, 150));
        break;
    }
    case ICON_IMAGE: {                       /* paysage dans un cadre */
        icon_base(s, x, y, sz, RGB(250, 251, 255), RGB(212, 220, 240));
        fill_round(s, x + u * 14 / 100, y + u * 18 / 100, u * 72 / 100, u * 64 / 100, u / 14 + 1, RGB(120, 190, 245));
        fill_circle(s, x + u * 66 / 100, y + u * 34 / 100, u * 8 / 100 + 1, RGB(255, 214, 90));
        for (int k = 0; k < u * 30 / 100; k++)
            fill_rect(s, x + u * 38 / 100 - k * 4 / 5, y + u * 50 / 100 + k, k * 8 / 5 + 1, 1, RGB(70, 150, 110));
        for (int k = 0; k < u * 22 / 100; k++)
            fill_rect(s, x + u * 62 / 100 - k, y + u * 58 / 100 + k, k * 2 + 1, 1, RGB(50, 120, 90));
        fill_rect(s, x + u * 14 / 100, y + u * 78 / 100, u * 72 / 100, u * 4 / 100 + 1, RGB(50, 120, 90));
        break;
    }
    case ICON_CORBEILLE: {
        icon_base(s, x, y, sz, RGB(206, 212, 226), RGB(140, 148, 170));
        fill_round(s, x + u * 30 / 100, y + u * 32 / 100, u * 40 / 100, u * 48 / 100, u / 14 + 1, RGB(250, 251, 255));
        fill_round(s, x + u * 24 / 100, y + u * 24 / 100, u * 52 / 100, u * 7 / 100 + 1, 2, RGB(250, 251, 255));
        fill_round(s, x + u * 41 / 100, y + u * 18 / 100, u * 18 / 100 + 1, u * 7 / 100 + 1, 2, RGB(250, 251, 255));
        for (int k = 0; k < 3; k++) fill_rect(s, x + u * (39 + k * 10) / 100, y + u * 40 / 100, lw, u * 32 / 100, RGB(150, 158, 182));
        break;
    }
    case ICON_JEUX: {                        /* manette */
        icon_base(s, x, y, sz, RGB(255, 140, 90), RGB(214, 60, 110));
        fill_round(s, x + u * 12 / 100, y + u * 30 / 100, u * 76 / 100, u * 40 / 100, u / 5 + 1, RGB(252, 252, 255));
        fill_rect(s, x + u * 24 / 100, y + u * 47 / 100, u * 20 / 100, u * 6 / 100 + 1, RGB(214, 60, 110));
        fill_rect(s, x + u * 31 / 100, y + u * 40 / 100, u * 6 / 100 + 1, u * 20 / 100, RGB(214, 60, 110));
        fill_circle(s, x + u * 66 / 100, y + u * 45 / 100, u * 5 / 100 + 1, RGB(70, 90, 220));
        fill_circle(s, x + u * 74 / 100, y + u * 56 / 100, u * 5 / 100 + 1, RGB(30, 160, 100));
        break;
    }
    case ICON_DESSIN: {                      /* palette et pinceau */
        icon_base(s, x, y, sz, RGB(255, 236, 190), RGB(244, 196, 120));
        fill_round(s, x + u * 12 / 100, y + u * 24 / 100, u * 66 / 100, u * 56 / 100, u * 28 / 100, RGB(255, 252, 244));
        fill_circle(s, x + u * 28 / 100, y + u * 42 / 100, u * 7 / 100 + 1, RGB(226, 60, 60));
        fill_circle(s, x + u * 46 / 100, y + u * 36 / 100, u * 7 / 100 + 1, RGB(50, 110, 240));
        fill_circle(s, x + u * 30 / 100, y + u * 62 / 100, u * 7 / 100 + 1, RGB(46, 170, 80));
        brush(s, x + u * 52 / 100, y + u * 68 / 100, x + u * 86 / 100, y + u * 18 / 100, lw, RGB(120, 80, 50));
        fill_circle(s, x + u * 52 / 100, y + u * 68 / 100, u * 6 / 100 + 1, RGB(60, 50, 60));
        break;
    }
    case ICON_HORLOGE: {
        icon_base(s, x, y, sz, RGB(48, 50, 66), RGB(16, 18, 28));
        int cx = x + u / 2, cy = y + u / 2;
        fill_circle(s, cx, cy, u * 36 / 100, RGB(250, 251, 255));
        brush(s, cx, cy, cx, cy - u * 24 / 100, lw, RGB(20, 22, 34));
        brush(s, cx, cy, cx + u * 18 / 100, cy + u * 8 / 100, lw, RGB(20, 22, 34));
        fill_circle(s, cx, cy, u * 5 / 100 + 1, RGB(240, 140, 30));
        break;
    }
    case ICON_AGENDA: {                      /* page de calendrier */
        icon_base(s, x, y, sz, RGB(255, 255, 255), RGB(228, 232, 244));
        fill_round(s, x + 1, y + 1, sz - 2, u * 30 / 100, sz * 26 / 100, RGB(230, 70, 70));
        fill_rect(s, x + 1, y + u * 18 / 100, sz - 2, u * 13 / 100, RGB(230, 70, 70));
        for (int l = 0; l < 3; l++)
            for (int k = 0; k < 4; k++)
                fill_round(s, x + u * (16 + k * 19) / 100, y + u * (42 + l * 16) / 100, u * 11 / 100 + 1, u * 9 / 100 + 1, 2,
                           l == 1 && k == 2 ? RGB(230, 70, 70) : RGB(150, 156, 180));
        break;
    }
    case ICON_PIANO: {
        icon_base(s, x, y, sz, RGB(110, 70, 190), RGB(50, 30, 100));
        fill_round(s, x + u * 14 / 100, y + u * 28 / 100, u * 72 / 100, u * 46 / 100, u / 20 + 1, RGB(250, 250, 252));
        for (int k = 1; k < 4; k++) fill_rect(s, x + u * (14 + k * 18) / 100, y + u * 28 / 100, 1, u * 46 / 100, RGB(120, 120, 140));
        for (int k = 0; k < 3; k++) fill_rect(s, x + u * (27 + k * 18) / 100, y + u * 28 / 100, u * 10 / 100 + 1, u * 27 / 100, RGB(24, 22, 34));
        break;
    }
    case ICON_PRISM:                     /* le logo BTOS, sur une tuile sombre */
        icon_base(s, x, y, sz, RGB(44, 54, 104), RGB(14, 18, 44));
        logo_dessiner(s, x, y, sz);
        break;
    }
}

/* ======================================================= fenêtres */
int wm_bas_libre(void);
window_t *wm_open(const char *title, int icon, int w, int h) {
    window_t *win = kcalloc(sizeof *win);
    strncpy(win->title, title, sizeof win->title);
    win->icon = icon;
    int lmax = screen.w - 12, hmax = screen.h - 44 - wm_bas_libre();     /* toute fenêtre tient entre la pastille et le dock */
    if (w > lmax) w = lmax;
    if (h > hmax) h = hmax;
    win->w = w; win->h = h;
    static int cascade;
    win->x = (screen.w - w) / 2 + 40 + cascade * 30;
    win->y = (screen.h - h) / 2 - 70 + cascade * 26;
    if (win->x < 120) win->x = 120;
    if (win->x + w > screen.w - 10) win->x = screen.w - w - 10 > 10 ? screen.w - w - 10 : 10;
    if (win->y + h > screen.h - wm_bas_libre()) win->y = screen.h - wm_bas_libre() - h;
    if (win->y < 44) win->y = 44;               /* sinon la pastille du haut cache les boutons */
    cascade = (cascade + 1) % 6;
    win->resizable = true;
    anim_ouvrir(win);
    if (!windows) windows = win;
    else { window_t *t = windows; while (t->next) t = t->next; t->next = win; }
    focused = win;
    dirty = true;
    return win;
}

static void unlink(window_t *w) {
    if (windows == w) windows = w->next;
    else for (window_t *t = windows; t; t = t->next) if (t->next == w) { t->next = w->next; break; }
    w->next = 0;
}

static window_t *top_visible(void) {
    window_t *r = 0;
    for (window_t *t = windows; t; t = t->next) if (!t->minimized && !t->closed) r = t;
    return r;
}

void wm_close(window_t *w) {
    if (!wm_alive(w)) return;
    anim_depart(w, false);
    anim_oublier(w);
    w->closed = true;
    if (w->on_close) w->on_close(w);
    unlink(w);
    if (capture_win == w) capture_win = 0;
    if (drag_win == w) drag_win = 0;
    if (resize_win == w) resize_win = 0;
    if (hover_win == w) hover_win = 0;
    if (focused == w) focused = top_visible();
    /* La structure n'est pas libérée : un .exe ou une boîte modale peut encore la référencer. */
    dirty = true;
}

void wm_focus(window_t *w) {
    if (!w) return;
    if (w->minimized) anim_ouvrir(w);
    w->minimized = false;
    unlink(w);
    if (!windows) windows = w;
    else { window_t *t = windows; while (t->next) t = t->next; t->next = w; }
    focused = w;
    dirty = true;
}

static rect_t zone_travail(void);
static rect_t zone_aimant(int n);

/* change la taille de l'écran et réarrange le bureau ; faux si la carte graphique refuse */
bool wm_set_resolution(int w, int h) {
    if (w == screen.w && h == screen.h) return true;
    if (!gfx_set_mode(w, h)) return false;
    surface_free(wall); surface_free(wall_blur); wall = wall_blur = 0;
    wm_refaire_fond();
    for (window_t *t = windows; t; t = t->next) {
        if (t->maximized) { rect_t z = zone_aimant(3); t->x = z.x; t->y = z.y; t->w = z.w; t->h = z.h; continue; }
        if (t->w > screen.w - 12) t->w = screen.w - 12;
        if (t->h > screen.h - 86) t->h = screen.h - 86;
        if (t->x + t->w > screen.w - 6) t->x = screen.w - 6 - t->w;
        if (t->y + t->h > screen.h - 80) t->y = screen.h - 80 - t->h;
        if (t->x < 6) t->x = 6;
        if (t->y < 6) t->y = 6;
    }
    if (mx >= screen.w) mx = screen.w - 1;
    if (my >= screen.h) my = screen.h - 1;
    dirty = true;
    return true;
}

/* place disponible pour une fenêtre : sous la pastille du haut, au-dessus du dock */
int wm_bas_libre(void) { return P.masquer ? 8 : (P.dock == 0 ? 36 : P.dock == 1 ? 46 : 56) + 34; }
static rect_t zone_travail(void) { return (rect_t){ 6, 44, screen.w - 12, screen.h - 44 - wm_bas_libre() }; }

/* 1 gauche, 2 droite, 3 plein écran, 4 haut-gauche, 5 haut-droite, 6 bas-gauche, 7 bas-droite */
static rect_t zone_aimant(int n) {
    if (n == 3 && P.plein_ecran) return (rect_t){ 0, 0, screen.w, screen.h };
    rect_t z = zone_travail();
    int g = (z.w - 6) / 2, h = (z.h - 6) / 2;
    switch (n) {
    case 1: return (rect_t){ z.x, z.y, g, z.h };
    case 2: return (rect_t){ z.x + g + 6, z.y, z.w - g - 6, z.h };
    case 4: return (rect_t){ z.x, z.y, g, h };
    case 5: return (rect_t){ z.x + g + 6, z.y, z.w - g - 6, h };
    case 6: return (rect_t){ z.x, z.y + h + 6, g, z.h - h - 6 };
    case 7: return (rect_t){ z.x + g + 6, z.y + h + 6, z.w - g - 6, z.h - h - 6 };
    }
    return z;
}
static void placer(window_t *w, int n) {
    if (!w || !w->resizable || w->dialog) return;
    if (!w->maximized) { w->sx = w->x; w->sy = w->y; w->sw = w->w; w->sh = w->h; }
    rect_t z = zone_aimant(n);
    w->x = z.x; w->y = z.y; w->w = z.w; w->h = z.h;
    w->maximized = true;
    dirty = true;
}
static int aimant_en(int x, int y) {
    bool g = x <= 3, d = x >= screen.w - 4;
    if (g || d) return y < screen.h / 5 ? (g ? 4 : 5) : y > screen.h * 4 / 5 ? (g ? 6 : 7) : g ? 1 : 2;
    return y <= 3 ? 3 : 0;
}

static void toggle_max(window_t *w) {
    if (w->maximized) { w->x = w->sx; w->y = w->sy; w->w = w->sw; w->h = w->sh; w->maximized = false; }
    else {
        w->sx = w->x; w->sy = w->y; w->sw = w->w; w->sh = w->h;
        rect_t z = zone_aimant(3);
        w->x = z.x; w->y = z.y; w->w = z.w; w->h = z.h;
        w->maximized = true;
    }
    dirty = true;
}

/* boutons de la barre de titre : 0 = fermer, 1 = agrandir, 2 = réduire */
static void title_btn(window_t *w, int i, int *cx, int *cy) {
    *cx = w->x + w->w - 24 - i * 32;
    *cy = w->y + TITLE_H / 2 + 1;
}
static int title_btn_count(window_t *w) { return w->dialog ? 1 : 3; }

static int hit_title_btn(window_t *w, int x, int y) {
    for (int i = 0; i < title_btn_count(w); i++) {
        int cx, cy; title_btn(w, i, &cx, &cy);
        if ((x - cx) * (x - cx) + (y - cy) * (y - cy) <= 13 * 13) return i;
    }
    return -1;
}

static void paint_window(window_t *w) {
    bool foc = w == focused;
    int x = w->x, y = w->y, W = w->w, H = w->h;
    int R = plein(w) ? 0 : WIN_RADIUS;                     /* en plein écran : ni ombre ni coins ronds */
    if (R) shadow(&screen, x, y, W, H, R, foc ? 22 : 14, foc ? 70 : 40);
    if (P.transparence) {
        blit_round_from(&screen, wall_blur, x, y, W, H, R);             /* verre dépoli */
        fill_round(&screen, x, y, W, H, R, P.sombre ? (foc ? RGBA(30, 32, 46, 224) : RGBA(30, 32, 46, 196))
                                                              : (foc ? RGBA(255, 255, 255, 120) : RGBA(235, 240, 250, 95)));
    } else fill_round(&screen, x, y, W, H, R, P.sombre ? (foc ? RGB(34, 36, 50) : RGB(30, 32, 44))
                                                                 : (foc ? RGB(232, 234, 244) : RGB(222, 224, 234)));
    fill_round(&screen, x, y, W, TITLE_H + 4, R, RGBA(255, 255, 255, P.sombre ? (foc ? 14 : 6) : foc ? 60 : 30));   /* reflet haut */
    stroke_round(&screen, x, y, W, H, R, RGBA(255, 255, 255, P.sombre ? (foc ? 56 : 32) : foc ? 170 : 110));
    stroke_round(&screen, x - 1, y - 1, W + 2, H + 2, R + 1, RGBA(0, 0, 0, 40));

    draw_icon(&screen, w->icon, x + 14, y + 10, 20);
    set_clip(&screen, (rect_t){ x, y, W - 34 * title_btn_count(w) - 10, TITLE_H });
    draw_text(&screen, font_bold, x + 42, y + (TITLE_H - font_bold->height) / 2 + 1, w->title,
              P.sombre ? (foc ? RGB(240, 242, 252) : RGBA(220, 224, 245, 150)) : foc ? RGB(22, 26, 40) : RGBA(30, 36, 56, 170));
    reset_clip(&screen);

    for (int i = 0; i < title_btn_count(w); i++) {
        int cx, cy; title_btn(w, i, &cx, &cy);
        bool hov = hover_win == w && hover_btn_win_id == i;
        uint32_t bg = hov ? (i == 0 ? RGB(232, 72, 85) : RGBA(255, 255, 255, P.sombre ? 60 : 200)) : RGBA(255, 255, 255, P.sombre ? 24 : 70);
        uint32_t fg = (hov && i == 0) || P.sombre ? RGB(255, 255, 255) : RGB(40, 46, 66);
        fill_circle(&screen, cx, cy, 11, bg);
        if (i == 0) { draw_line(&screen, cx - 4, cy - 4, cx + 4, cy + 4, fg); draw_line(&screen, cx - 4, cy + 4, cx + 4, cy - 4, fg);
                      draw_line(&screen, cx - 3, cy - 4, cx + 4, cy + 3, fg); draw_line(&screen, cx - 4, cy + 3, cx + 3, cy - 4, fg); }
        if (i == 1) stroke_round(&screen, cx - 4, cy - 4, 9, 9, 2, fg);
        if (i == 2) fill_rect(&screen, cx - 4, cy, 9, 2, fg);
    }

    rect_t c = wm_client(w);
    set_clip(&screen, c);
    /* les applications qui suivent elles-mêmes le thème ne sont pas retouchées */
    screen.nuit = P.sombre && w->icon != ICON_BROWSER && w->icon != ICON_YOUTUBE && w->icon != ICON_REMOTE
                  && w->icon != ICON_REGLAGES && w->icon != ICON_CALC && w->icon != ICON_MONITEUR
                  && w->icon != ICON_FILES && w->icon != ICON_JEUX && w->icon != ICON_DESSIN && w->icon != ICON_HORLOGE && w->icon != ICON_IMAGE && w->icon != ICON_AGENDA && w->icon != ICON_PIANO;
    if (w->paint) w->paint(w, &screen, c);
    screen.nuit = 0;
    reset_clip(&screen);
    if (w->resizable && !w->maximized)
        for (int i = 0; i < 3; i++)
            draw_line(&screen, x + W - 6 - i * 4, y + H - 3, x + W - 3, y + H - 6 - i * 4, RGBA(40, 46, 66, 90));
}

/* ======================================================= bureau, dock, menu */
typedef struct { const char *label; int icon; const char *target; } launcher_t;
static const launcher_t desk_items[] = {
    { "Terminal", ICON_TERMINAL, "app:terminal" },
    { "Fichiers", ICON_FILES, "app:files" },
    { "BTNav", ICON_BROWSER, "app:browser" },
    { "Réglages", ICON_REGLAGES, "app:reglages" },
    { "YouTube", ICON_YOUTUBE, "app:youtube" },
    { "Chrome distant", ICON_REMOTE, "app:remote" },
    { "BTIA", ICON_AI, "app:ai" },
    { "Bloc-notes", ICON_NOTES, "app:notes" },
    { "Calculatrice", ICON_CALC, "app:calc" },
    { "Jeux", ICON_JEUX, "app:jeux" },
    { "Corbeille", ICON_CORBEILLE, "/Corbeille" },
    { "Bonjour.exe", ICON_EXE, "/Programmes/bonjour.exe" },
    { "Lisez-moi", ICON_TEXT, "/Documents/Lisez-moi.txt" },
};
#define NFIXES (int)(sizeof desk_items / sizeof *desk_items)
#define NDESK bureau_nombre()
/* après les raccourcis, le contenu du dossier /Bureau */
static vfs_file_t *bureau_fichier(int i) {
    for (int k = 0; k < vfs_count(); k++) {
        vfs_file_t *f = vfs_get(k);
        if (vfs_in_dir(f->name, "/Bureau") && !i--) return f;
    }
    return 0;
}
static int bureau_nombre(void) {
    int n = NFIXES;
    while (n < NFIXES + 24 && bureau_fichier(n - NFIXES)) n++;
    return n;
}
static launcher_t bureau_element(int i) {
    if (i < NFIXES) return desk_items[i];
    vfs_file_t *f = bureau_fichier(i - NFIXES);
    if (!f) return (launcher_t){ "", ICON_FILE, "" };
    return (launcher_t){ vfs_basename(f->name), icone_fichier(f), f->name };
}
/* tout ce qui peut être gardé dans le dock ; P.epingles dit lesquels le sont (dans cet ordre) */
static const launcher_t dockables[] = {
    { "Terminal", ICON_TERMINAL, "app:terminal" },   { "BTNav", ICON_BROWSER, "app:browser" },
    { "YouTube", ICON_YOUTUBE, "app:youtube" },      { "BTIA", ICON_AI, "app:ai" },
    { "Fichiers", ICON_FILES, "app:files" },         { "Bloc-notes", ICON_NOTES, "app:notes" },
    { "Réglages", ICON_REGLAGES, "app:reglages" },   { "Calculatrice", ICON_CALC, "app:calc" },
    { "Jeux", ICON_JEUX, "app:jeux" },               { "Dessin", ICON_DESSIN, "app:dessin" },
    { "Horloge", ICON_HORLOGE, "app:horloge" },      { "Agenda", ICON_AGENDA, "app:agenda" },
    { "Activité", ICON_MONITEUR, "app:moniteur" },
};
#define NDOCKABLE (int)(sizeof dockables / sizeof *dockables)
static launcher_t pinned[NDOCKABLE];
static int NPIN;
static void epingler(void) {
    NPIN = 0;
    for (int i = 0; i < NDOCKABLE; i++) if (P.epingles & (1 << i)) pinned[NPIN++] = dockables[i];
}
static int dockable_de(int icone) {
    for (int i = 0; i < NDOCKABLE; i++) if (dockables[i].icon == icone) return i;
    return -1;
}

void wm_lancer(const char *t) {
    if (!strcmp(t, "app:terminal")) app_terminal();
    else if (!strcmp(t, "app:files")) app_files("/");
    else if (!strcmp(t, "app:notes")) app_notes(0);
    else if (!strcmp(t, "app:about")) app_about();
    else if (!strcmp(t, "app:browser")) app_browser(0);
    else if (!strcmp(t, "app:youtube")) app_youtube();
    else if (!strcmp(t, "app:screen")) app_screen();
    else if (!strcmp(t, "app:installer")) app_installer();
    else if (!strcmp(t, "app:remote")) app_remote(0);
    else if (!strcmp(t, "app:ai")) app_ai();
    else if (!strcmp(t, "app:reglages")) app_reglages(-1);
    else if (!strncmp(t, "reg:", 4)) app_reglages(t[4] - '0');
    else if (!strcmp(t, "app:calc")) app_calculatrice();
    else if (!strcmp(t, "app:moniteur")) app_moniteur();
    else if (!strcmp(t, "app:jeux")) app_jeux();
    else if (!strcmp(t, "app:dessin")) app_dessin();
    else if (!strcmp(t, "app:vue")) wm_vue_ensemble();
    else if (!strcmp(t, "ctx:dossier") || !strcmp(t, "ctx:document")) {
        char d[128];
        bool dossier = t[4] == 'd' && t[5] == 'o' && t[6] == 's';
        vfs_mkdir("/Bureau");
        nom_libre("/Bureau", dossier ? "Nouveau dossier" : "Note.txt", d, sizeof d);
        if (dossier) vfs_mkdir(d); else vfs_write(d, "", 0);
        dirty = true;
    }
    else if (!strcmp(t, "app:horloge")) app_horloge();
    else if (!strcmp(t, "app:agenda")) app_agenda();
    else if (!strcmp(t, "app:piano")) app_piano();
    else if (!strcmp(t, "app:images")) { vfs_mkdir("/Images"); app_files("/Images"); }
    else if (!strcmp(t, "app:capture")) wm_capturer();
    else {
        vfs_file_t *f = vfs_find(t);
        if (f && f->is_dir) app_files(t); else open_path(t, 0);
    }
}

/* icônes du bureau en colonnes, selon la hauteur de l'écran (le dock reste libre) */
static rect_t desk_rect(int i) {
    int per_col = (screen.h - 90) / 84; if (per_col < 1) per_col = 1;
    return (rect_t){ 18 + (i / per_col) * 96, 10 + (i % per_col) * 84, 88, 82 };
}

/* éléments du dock : 0 = menu, 1..NPIN = épinglés, puis fenêtres non épinglées */
#define DOCK_GAP 8
#define DOCK_MAX (1 + 13 + 16)
static window_t *dock_extra[16]; static int ndock_extra;
static rect_t dock_r, dock_i[DOCK_MAX];

static int pinned_for(window_t *w) {
    if (w->dialog) return -2;
    for (int i = 0; i < NPIN; i++) if (pinned[i].icon == w->icon) return i;
    return -1;
}

static int dock_taille(void) { return P.dock == 0 ? 36 : P.dock == 1 ? 46 : 56; }

/* place les icônes ; sous le pointeur elles grossissent (et poussent leurs voisines) */
/* la fenêtre du dessus, si elle est en plein écran */
static bool plein_devant(void) {
    window_t *d = 0;
    for (window_t *t = windows; t; t = t->next) if (!t->minimized && !t->closed) d = t;
    return d && plein(d);
}
/* sur le bureau, la barre reste ; dès qu'une fenêtre est ouverte, elle rentre (masquage automatique) */
static bool fenetre_ouverte(void) {
    for (window_t *t = windows; t; t = t->next) if (!t->minimized && !t->closed) return true;
    return false;
}
static bool dock_peut_rentrer(void) { return (P.masquer && fenetre_ouverte()) || plein_devant(); }

/* fait avancer le glissement du dock vers sa place */
static void dock_animer(void) {
    static bool pouvait;
    static int depart, but;
    static uint32_t t0;
    bool peut = dock_peut_rentrer();
    if (peut && !pouvait && my < screen.h - 3) dock_cache = true;
    pouvait = peut;
    int cible = peut && dock_cache ? 1000 : 0;
    if (dock_pos == cible) return;
    if (cible != but) { but = cible; depart = dock_pos; t0 = ticks; }
    int p = P.animations ? (int)(ticks - t0) * 1000 / 22 : 1000;
    if (p >= 1000) dock_pos = cible;
    else {
        int reste = 1000 - p;                              /* départ vif, arrivée douce */
        int doux = 1000 - reste * reste / 1000 * reste / 1000;
        dock_pos = depart + (cible - depart) * doux / 1000;
    }
    dirty = true;
}

static void dock_calculer(void) {
    epingler();
    ndock_extra = 0;
    int place = (screen.w - 190) / (dock_taille() + DOCK_GAP) - 1 - NPIN;
    for (window_t *t = windows; t && ndock_extra < 16 && ndock_extra < place; t = t->next)
        if (pinned_for(t) == -1) dock_extra[ndock_extra++] = t;
    int n = 1 + NPIN + ndock_extra, it = dock_taille(), pas = it + DOCK_GAP;
    int base = n * pas + DOCK_GAP + 14 + (ndock_extra ? 14 : 0);
    int bx = (screen.w - base) / 2;
    if (bx + base > screen.w - 160) bx = screen.w - 160 - base;    /* petit écran : on laisse la place à l'horloge */
    if (bx < 8) bx = 8;
    int y = screen.h - (it + 16) - 8;
    y += (screen.h + 44 - y) * dock_pos / 1000;                  /* glisse sous l'écran */
    bool loupe = P.loupe && !dock_pos && !aimant && !drag_win && !resize_win && my >= y - 4 && mx >= bx - it && mx <= bx + base + it && !sur_ouverte();
    int larg[DOCK_MAX], total = DOCK_GAP + 14 + (ndock_extra ? 14 : 0);
    for (int i = 0; i < n; i++) {
        int centre = bx + DOCK_GAP + i * pas + (i >= 1 ? 14 : 0) + (i >= 1 + NPIN ? 14 : 0) + it / 2;
        int d = mx > centre ? mx - centre : centre - mx, portee = pas * 5 / 2;
        int k = loupe && d < portee ? 100 - d * d * 100 / (portee * portee) : 0;
        larg[i] = it + it * k / 220;
        total += larg[i] + DOCK_GAP;
    }
    int x = bx - (total - base) / 2;
    if (x < 4) x = 4;
    dock_r = (rect_t){ x, y, total, it + 16 };
    x += DOCK_GAP;
    for (int i = 0; i < n; i++) {
        if (i == 1 || i == 1 + NPIN) x += 14;
        dock_i[i] = (rect_t){ x, y + 8 + it - larg[i], larg[i], larg[i] };
        x += larg[i] + DOCK_GAP;
    }
}

static rect_t dock_rect(void) { dock_calculer(); return dock_r; }
static rect_t dock_item(int i) { dock_calculer(); return dock_i[i]; }
static rect_t clock_rect(void) {
    int h = dock_taille() + 16;
    int y = screen.h - h - 8;
    return (rect_t){ screen.w - 150, y + (screen.h + 44 - y) * dock_pos / 1000, 136, h };
}

static int weekday(int y, int m, int d) {
    static const int t[] = { 0, 3, 2, 5, 0, 3, 5, 1, 4, 6, 2, 4 };
    if (m < 3) y--;
    return (y + y / 4 - y / 100 + y / 400 + t[m - 1] + d) % 7;
}

static void local_time(rtc_time_t *t) {
    rtc_read(t);
    t->hour += tz_offset;
    static const int mdays[] = { 31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31 };
    if (t->hour >= 24) {
        t->hour -= 24; t->day++;
        int md = mdays[t->month - 1] + (t->month == 2 && t->year % 4 == 0);
        if (t->day > md) { t->day = 1; if (++t->month > 12) { t->month = 1; t->year++; } }
    } else if (t->hour < 0) { t->hour += 24; if (--t->day < 1) { if (--t->month < 1) { t->month = 12; t->year--; } t->day = mdays[t->month - 1]; } }
}

void wm_date_longue(char *out, int n) {
    static const char *jours[] = { "dimanche", "lundi", "mardi", "mercredi", "jeudi", "vendredi", "samedi" };
    static const char *mois[] = { "janvier", "février", "mars", "avril", "mai", "juin", "juillet", "août",
                                  "septembre", "octobre", "novembre", "décembre" };
    rtc_time_t t; local_time(&t);
    snprintf(out, n, "%s %d %s · %02d:%02d", jours[weekday(t.year, t.month, t.day)], t.day, mois[(t.month - 1) % 12], t.hour, t.min);
}

static void paint_desktop(void) {
    rect_t k = screen.clip;
    if (k.w == screen.w && k.h == screen.h) memcpy(screen.px, wall->px, screen.w * screen.h * 4);
    else for (int y = k.y; y < k.y + k.h; y++) memcpy(screen.px + y * screen.w + k.x, wall->px + y * screen.w + k.x, k.w * 4);
    for (int i = 0; P.icones && i < NDESK; i++) {
        rect_t r = desk_rect(i);
        if (sel_desk == i || hover_desk == i)
            fill_round(&screen, r.x, r.y, r.w, r.h, 12, RGBA(255, 255, 255, sel_desk == i ? 70 : 35));
        launcher_t e = bureau_element(i);
        draw_icon(&screen, e.icon, r.x + 22, r.y + 6, 44);
        char nom[40];
        strncpy(nom, e.label, sizeof nom - 4); nom[sizeof nom - 4] = 0;
        int n = strlen(nom);
        while (n > 3 && text_width(font_ui, nom) > r.w + 6) {
            do n--; while (n > 0 && ((uint8_t)nom[n] & 0xC0) == 0x80);
            strcpy(nom + n, "...");
        }
        rect_t tr = { r.x - 4, r.y + 54, r.w + 8, 24 };
        draw_text_center(&screen, font_ui, (rect_t){ tr.x + 1, tr.y + 1, tr.w, tr.h }, nom, RGBA(0, 0, 0, 140));
        draw_text_center(&screen, font_ui, tr, nom, RGB(255, 255, 255));
    }
}

static rect_t widget_heure(void) { return (rect_t){ screen.w - 236, 50, 224, 96 }; }
static rect_t widget_agenda(void) { return (rect_t){ screen.w - 236, 156, 224, 196 }; }
static rect_t widget_memoire(void) { return (rect_t){ screen.w - 236, 362, 224, 76 }; }
static bool widgets_visibles(void) { return P.widgets && screen.w >= 900 && screen.h >= 600; }

static void paint_widgets(void) {
    if (!widgets_visibles()) return;
    const theme_t *T = theme_ui();
    rtc_time_t t; local_time(&t);
    static const char *jours[] = { "Dimanche", "Lundi", "Mardi", "Mercredi", "Jeudi", "Vendredi", "Samedi" };
    static const char *mois[] = { "janvier", "février", "mars", "avril", "mai", "juin", "juillet", "août", "septembre", "octobre", "novembre", "décembre" };
    char b[64];
    rect_t r = widget_heure();
    wm_verre(&screen, r, 20);
    if (P.h24) snprintf(b, sizeof b, "%02d:%02d", t.hour, t.min);
    else snprintf(b, sizeof b, "%d:%02d %s", t.hour % 12 ? t.hour % 12 : 12, t.min, t.hour < 12 ? "AM" : "PM");
    draw_text_center(&screen, font_big, (rect_t){ r.x, r.y + 14, r.w, 36 }, b, T->texte);
    snprintf(b, sizeof b, "%s %d %s", jours[weekday(t.year, t.month, t.day)], t.day, mois[(t.month - 1) % 12]);
    draw_text_center(&screen, font_ui, (rect_t){ r.x, r.y + 58, r.w, 22 }, b, T->doux);

    r = widget_agenda();                                     /* le mois en cours */
    wm_verre(&screen, r, 20);
    snprintf(b, sizeof b, "%s %d", mois[(t.month - 1) % 12], t.year);
    if (b[0] >= 'a') b[0] -= 32;
    draw_text(&screen, font_bold, r.x + 16, r.y + 12, b, accent());
    static const int longueur[] = { 31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31 };
    int nb = longueur[t.month - 1] + (t.month == 2 && t.year % 4 == 0);
    int debut = (weekday(t.year, t.month, 1) + 6) % 7;
    uint32_t marques = agenda_jours(t.year, t.month);
    for (int d = 1; d <= nb; d++) {
        int k = debut + d - 1;
        rect_t c = { r.x + 10 + (k % 7) * 29, r.y + 38 + (k / 7) * 25, 29, 23 };
        if (d == t.day) fill_round(&screen, c.x + 3, c.y, 23, 23, 11, accent());
        snprintf(b, sizeof b, "%d", d);
        draw_text_center(&screen, font_ui, c, b, d == t.day ? RGB(255, 255, 255) : k % 7 >= 5 ? T->doux : T->texte);
        if (marques & (1u << (d - 1))) fill_circle(&screen, c.x + 24, c.y + 4, 3, RGB(230, 110, 60));
    }
    const char *ev = agenda_premier(t.year, t.month, t.day);
    if (ev) {
        set_clip(&screen, (rect_t){ r.x + 12, r.y + 168, r.w - 24, 24 });
        draw_text(&screen, font_ui, r.x + 16, r.y + 170, ev, accent());
        reset_clip(&screen);
    }

    r = widget_memoire();
    wm_verre(&screen, r, 20);
    draw_text(&screen, font_bold, r.x + 16, r.y + 12, "Mémoire", T->texte);
    unsigned u = heap_used() >> 20, total = heap_total() >> 20;
    snprintf(b, sizeof b, "%u / %u Mo", u, total);
    draw_text(&screen, font_ui, r.x + r.w - 16 - text_width(font_ui, b), r.y + 12, b, T->doux);
    fill_round(&screen, r.x + 16, r.y + 46, r.w - 32, 10, 5, T->ligne);
    int l = total ? (int)((r.w - 32) * u / total) : 0;
    fill_round(&screen, r.x + 16, r.y + 46, l < 10 ? 10 : l, 10, 5, accent());
}

static void paint_dock(void) {
    dock_calculer();
    const theme_t *T = theme_ui();
    rect_t d = dock_r;
    if (d.y < screen.h) {
        wm_verre(&screen, d, 22);
        for (int i = 0; i < 1 + NPIN + ndock_extra; i++) {
            rect_t r = dock_i[i];
            bool active = false, running = false;
            int icon;
            if (i == 0) icon = ICON_PRISM;
            else if (i <= NPIN) {
                icon = pinned[i - 1].icon;
                for (window_t *t = windows; t; t = t->next) if (pinned_for(t) == i - 1) { running = true; if (t == focused) active = true; }
            } else { icon = dock_extra[i - 1 - NPIN]->icon; running = true; active = dock_extra[i - 1 - NPIN] == focused; }
            if (!P.loupe && hover_dock == i) fill_round(&screen, r.x - 3, r.y - 3, r.w + 6, r.h + 6, 14, T->ligne);
            draw_icon(&screen, icon, r.x + 2, r.y + 2, r.w - 4);
            if (running) fill_circle(&screen, r.x + r.w / 2, d.y + d.h - 4, active ? 3 : 2, active ? accent() : T->doux);
        }
        /* séparateurs */
        if (NPIN + ndock_extra) fill_rect(&screen, dock_i[1].x - 11, d.y + 14, 1, d.h - 28, T->ligne);
        if (ndock_extra) fill_rect(&screen, dock_i[1 + NPIN].x - 11, d.y + 14, 1, d.h - 28, T->ligne);
        if (!sur_ouverte() && hover_dock >= 0 && hover_dock < 1 + NPIN + ndock_extra) {     /* nom au-dessus de l'icône */
            const char *nom = hover_dock == 0 ? "Menu" : hover_dock <= NPIN ? pinned[hover_dock - 1].label : dock_extra[hover_dock - 1 - NPIN]->title;
            rect_t r = dock_i[hover_dock];
            int l = text_width(font_ui, nom) + 24; if (l > 260) l = 260;
            rect_t e = { r.x + r.w / 2 - l / 2, (r.y < d.y ? r.y : d.y) - 34, l, 28 };
            wm_verre(&screen, e, 9);
            set_clip(&screen, e);
            draw_text_center(&screen, font_ui, e, nom, T->texte);
            reset_clip(&screen);
        }
    }

    /* horloge (cachée avec le dock) */
    if (dock_pos >= 1000) return;
    rtc_time_t t; local_time(&t);
    static const char *jours[] = { "dim.", "lun.", "mar.", "mer.", "jeu.", "ven.", "sam." };
    static const char *mois[] = { "janv.", "févr.", "mars", "avr.", "mai", "juin", "juil.", "août", "sept.", "oct.", "nov.", "déc." };
    char hm[16], date[32];
    if (P.h24) snprintf(hm, sizeof hm, "%02d:%02d", t.hour, t.min);
    else snprintf(hm, sizeof hm, "%d:%02d %s", t.hour % 12 ? t.hour % 12 : 12, t.min, t.hour < 12 ? "AM" : "PM");
    snprintf(date, sizeof date, "%s %d %s", jours[weekday(t.year, t.month, t.day)], t.day, mois[(t.month - 1) % 12]);
    rect_t c = clock_rect();
    wm_verre(&screen, c, 22);
    draw_text_center(&screen, font_bold, (rect_t){ c.x, c.y + c.h / 2 - 22, c.w, 22 }, hm, T->texte);
    draw_text_center(&screen, font_ui, (rect_t){ c.x, c.y + c.h / 2 + 1, c.w, 20 }, date, T->doux);
    fill_circle(&screen, c.x + 16, c.y + c.h / 2 - 11, 4, net.configured ? RGB(60, 200, 120) : T->doux);
}

void wm_aujourdhui(int *an, int *mois, int *jour) {
    rtc_time_t t; local_time(&t);
    *an = t.year; *mois = t.month; *jour = t.day;
}

/* curseur : flèche dessinée à la main (1 = contour, 2 = remplissage) */
static const char *cursor_shape[] = {
    "1", "11", "121", "1221", "12221", "122221", "1222221", "12222221", "122222221",
    "1222222221", "12222222221", "122222211111", "1222122221", "122112221", "12101222", "1100 1221",
    "100  1221", "     1221", "      11",
};
/* Le curseur n'est jamais dessiné dans le tampon : il est posé directement à l'écran.
 * Un simple mouvement de souris ne coûte donc que la recopie de 2 petites zones,
 * au lieu de recomposer tout le bureau (gain de fluidité important). */
static int cur_x = -100, cur_y = -100;
static void paint_cursor(void) {
    for (int j = 0; j < 19; j++)
        for (int i = 0; cursor_shape[j][i]; i++) {
            char c = cursor_shape[j][i];
            if (c == '1') gfx_fb_plot(mx + i, my + j, RGB(25, 28, 40));
            if (c == '2') gfx_fb_plot(mx + i, my + j, RGB(255, 255, 255));
        }
    cur_x = mx; cur_y = my;
}
static void move_cursor(void) {
    gfx_present_rect(cur_x, cur_y, 14, 20);
    paint_cursor();
}

/* Pendant un long calcul (les scripts d'une page), la flèche continue de suivre la souris. Seuls les
 * mouvements sont pris ; dès qu'un bouton ou la molette change, tout reste en attente pour après. */
void wm_curseur_vivant(void) {
    mouse_evt_t e;
    bool bouge = false;
    while (mouse_voir(&e) && e.buttons == mbtn && !e.dz && !drag_win && !resize_win && !capture_win) {
        mouse_get(&e);
        mx += e.dx; my += e.dy;
        if (mx < 0) mx = 0;
        if (my < 0) my = 0;
        if (mx >= screen.w) mx = screen.w - 1;
        if (my >= screen.h) my = screen.h - 1;
        bouge = true;
    }
    if (bouge) { derniere_action = ticks; move_cursor(); }
}

static void paint_notif(void) {
    if (!notif[0] || (int32_t)(ticks - notif_until) > 0) { notif[0] = 0; return; }
    int l = text_width(font_ui, notif) + 44;
    if (l > screen.w - 130) l = screen.w - 130;
    rect_t r = { screen.w - l - 116, 6, l, 36 };
    wm_verre(&screen, r, 14);
    fill_circle(&screen, r.x + 16, r.y + 18, 4, accent());
    draw_text_center(&screen, font_ui, (rect_t){ r.x + 10, r.y, r.w - 10, r.h }, notif, theme_ui()->texte);
}

#define NHISTO 6
static char histo[NHISTO][128]; static int nhisto;
void wm_notify(const char *text) {
    if (!P.silence) strncpy(notif, text, sizeof notif - 1);
    memmove(histo[1], histo[0], sizeof histo[0] * (NHISTO - 1));
    strncpy(histo[0], text, sizeof histo[0] - 1);
    if (nhisto < NHISTO) nhisto++;
    notif_until = ticks + 300;
    dirty = true;
}
const char *wm_notification(int i) { return i >= 0 && i < nhisto ? histo[i] : 0; }

void wm_capturer(void) { capture_demandee = true; dirty = true; }

#define NVUE 12
static struct { window_t *w; surface_t *image; rect_t r; } vue[NVUE];
static int nvue, vue_survol = -1;

static bool in(rect_t r, int x, int y);
static void vue_fermer(void) {
    for (int i = 0; i < nvue; i++) surface_free(vue[i].image);
    nvue = 0; vue_survol = -1; dirty = true;
}

/* photographie chaque fenêtre en la dessinant sur le fond, puis réduit l'image */
void wm_vue_ensemble(void) {
    if (nvue) { vue_fermer(); return; }
    sur_fermer();
    window_t *liste[NVUE];
    int n = 0;
    window_t *f;
    for (int i = 0; n < NVUE && (f = wm_fenetre(i)); i++) liste[n++] = f;
    if (!n) { wm_notify("Aucune fenêtre ouverte."); return; }
    int col = n <= 1 ? 1 : n <= 4 ? 2 : n <= 9 ? 3 : 4, rang = (n + col - 1) / col;
    int cl = (screen.w - 80) / col, ch = (screen.h - 100) / rang;
    for (int i = 0; i < n; i++) {
        window_t *q = liste[i];
        surface_t *plein = surface_new(q->w, q->h);
        if (!plein) break;
        int ox = q->x, oy = q->y;
        bool red = q->minimized;
        q->x = 8; q->y = 44;                                    /* entièrement à l'écran le temps de la photo */
        if (q->x + q->w > screen.w) q->x = screen.w - q->w;
        if (q->y + q->h > screen.h) q->y = screen.h - q->h;
        if (q->x < 0) q->x = 0;
        if (q->y < 0) q->y = 0;
        memcpy(screen.px, wall->px, screen.w * screen.h * 4);
        q->minimized = false;
        paint_window(q);
        for (int y = 0; y < plein->h && q->y + y < screen.h; y++)
            memcpy(plein->px + y * plein->w, screen.px + (q->y + y) * screen.w + q->x,
                   (plein->w < screen.w - q->x ? plein->w : screen.w - q->x) * 4);
        q->x = ox; q->y = oy; q->minimized = red;
        int lm = cl - 24, hm = ch - 40, l = q->w, h = q->h;
        if (l > lm) { h = h * lm / l; l = lm; }
        if (h > hm) { l = l * hm / h; h = hm; }
        surface_t *petit = surface_new(l, h);
        if (!petit) { surface_free(plein); break; }
        image_dessiner(petit, (rect_t){ 0, 0, l, h }, plein->px, plein->w, plein->h, true);
        surface_free(plein);
        vue[nvue].w = q; vue[nvue].image = petit;
        vue[nvue].r = (rect_t){ 40 + (i % col) * cl + (cl - l) / 2, 40 + (i / col) * ch + (ch - 30 - h) / 2, l, h };
        nvue++;
    }
    dirty = true;
}

static void vue_dessiner(void) {
    memcpy(screen.px, wall_blur->px, screen.w * screen.h * 4);      /* les vraies fenêtres sont cachées */
    fill_rect(&screen, 0, 0, screen.w, screen.h, RGBA(8, 10, 24, 120));
    draw_text_center(&screen, font_h2, (rect_t){ 0, 8, screen.w, 28 }, "Vue d'ensemble", RGB(255, 255, 255));
    for (int i = 0; i < nvue; i++) {
        rect_t r = vue[i].r;
        if (i == vue_survol) stroke_round(&screen, r.x - 4, r.y - 4, r.w + 8, r.h + 8, 12, accent()),
                             stroke_round(&screen, r.x - 3, r.y - 3, r.w + 6, r.h + 6, 11, accent());
        blit(&screen, vue[i].image, r.x, r.y);
        if (wm_alive(vue[i].w))
            draw_text_center(&screen, font_ui, (rect_t){ r.x - 20, r.y + r.h + 6, r.w + 40, 22 }, vue[i].w->title, RGB(255, 255, 255));
    }
}

static void vue_clic(int x, int y) {
    window_t *choisie = 0;
    for (int i = 0; i < nvue; i++) if (in(vue[i].r, x, y) && wm_alive(vue[i].w)) choisie = vue[i].w;
    vue_fermer();
    if (choisie) wm_focus(choisie);
}

static bool veille_active;
#define NBULLES 26
static struct { int x, y, r, v; uint32_t c; } bulles[NBULLES];
static unsigned alea = 12345;
static int au_hasard(int n) { alea = alea * 1103515245u + 12345u; return (alea >> 16) % n; }
static void bulle_neuve(int i, bool en_bas) {
    static const uint32_t tons[4] = { RGB(90, 130, 255), RGB(170, 100, 240), RGB(60, 210, 200), RGB(240, 110, 170) };
    bulles[i].r = 10 + au_hasard(46);
    bulles[i].x = au_hasard(screen.w);
    bulles[i].y = en_bas ? screen.h + bulles[i].r : au_hasard(screen.h);
    bulles[i].v = 1 + au_hasard(4);
    bulles[i].c = tons[au_hasard(4)];
}
static void veille_commencer(void) {
    alea ^= ticks;
    for (int i = 0; i < NBULLES; i++) bulle_neuve(i, false);
    veille_active = true;
    sur_fermer();
    dirty = true;
}
static void veille_dessiner(void) {
    gradient_v(&screen, 0, 0, screen.w, screen.h, RGB(8, 10, 26), RGB(22, 12, 44));
    for (int i = 0; i < NBULLES; i++) {
        int r = bulles[i].r;
        fill_circle(&screen, bulles[i].x, bulles[i].y, r, (bulles[i].c & 0xFFFFFF) | 0x50000000u);
        fill_circle(&screen, bulles[i].x - r / 3, bulles[i].y - r / 3, r / 5 + 1, RGBA(255, 255, 255, 90));
    }
    rtc_time_t t; local_time(&t);
    char h[8];
    snprintf(h, sizeof h, "%02d:%02d", t.hour, t.min);
    logo_dessiner(&screen, screen.w / 2 - 70, screen.h / 2 - 140, 140);
    draw_text_center(&screen, font_big, (rect_t){ 0, screen.h / 2 + 20, screen.w, 36 }, h, RGB(255, 255, 255));
}

/* Une animation : l'image d'une fenêtre qui grandit depuis le dock, ou qui y retourne. */
static struct { window_t *ouvre; surface_t *image; rect_t de, vers; bool fondu_sortant; } anim;

static void anim_ouvrir(window_t *w) { if (P.animations) anim.ouvre = w; }
static void anim_oublier(window_t *w) { if (anim.ouvre == w) anim.ouvre = 0; }

static bool animations_possibles(void) {
    return P.animations && !reglages_verrouille() && !veille_active && !nvue && heap_total() - heap_used() > (32u << 20);
}

/* d'où part (ou bien où retourne) la fenêtre : son icône dans le dock */
static rect_t icone_dock(window_t *w) {
    dock_calculer();
    int i = pinned_for(w);
    if (i >= 0) i++;
    else for (int k = 0; k < ndock_extra; k++) if (dock_extra[k] == w) i = 1 + NPIN + k;
    if (i < 0 || dock_pos) return (rect_t){ screen.w / 2 - 40, screen.h - 30, 80, 50 };
    return dock_i[i];
}

static surface_t *photographier(rect_t r) {
    surface_t *s = surface_new(r.w, r.h);
    for (int y = 0; y < r.h; y++)
        for (int x = 0; x < r.w; x++) {
            int u = r.x + x, v = r.y + y;
            u = u < 0 ? 0 : u >= screen.w ? screen.w - 1 : u;
            v = v < 0 ? 0 : v >= screen.h ? screen.h - 1 : v;
            s->px[y * r.w + x] = screen.px[v * screen.w + u];
        }
    return s;
}

/* garde l'image de la fenêtre du dessus avant qu'elle disparaisse (fermeture ou réduction) */
static void anim_depart(window_t *w, bool vers_dock) {
    if (!animations_possibles() || w != focused || w->minimized || anim.image || anim.ouvre == w) return;
    anim.de = (rect_t){ w->x, w->y, w->w, w->h };
    if (vers_dock) anim.vers = icone_dock(w);
    else anim.vers = (rect_t){ w->x + w->w / 10, w->y + w->h / 10, w->w * 8 / 10, w->h * 8 / 10 };
    anim.image = photographier(anim.de);
    anim.fondu_sortant = true;
}

static void coller(const surface_t *im, rect_t r, int a) {
    if (r.w < 2 || r.h < 2) return;
    uint32_t px = ((uint32_t)im->w << 16) / r.w, py = ((uint32_t)im->h << 16) / r.h;
    for (int j = 0; j < r.h; j++) {
        int y = r.y + j;
        if (y < 0 || y >= screen.h) continue;
        const uint32_t *src = im->px + ((j * py) >> 16) * im->w;
        uint32_t *d = screen.px + y * screen.w;
        for (int i = 0; i < r.w; i++) {
            int x = r.x + i;
            if (x < 0 || x >= screen.w) continue;
            uint32_t c = src[(i * px) >> 16];
            d[x] = a >= 255 ? c : blend(d[x], c, a);
        }
    }
}

static void composer(window_t *sauf);

static void animer_fenetre(void) {
    surface_t *fond = surface_new(screen.w, screen.h);
    composer(anim.ouvre);
    memcpy(fond->px, screen.px, (size_t)screen.w * screen.h * 4);
    if (anim.ouvre) {                                        /* photo de la fenêtre qui arrive */
        window_t *w = anim.ouvre;
        anim.vers = (rect_t){ w->x, w->y, w->w, w->h };
        anim.de = icone_dock(w);
        paint_window(w);
        reglages_filtre(&screen);
        anim.image = photographier(anim.vers);
        anim.fondu_sortant = false;
    }
    uint32_t t0 = ticks;
    int p;
    do {
        p = (int)(ticks - t0) * 1000 / 24;
        if (p > 1000) p = 1000;
        int reste = 1000 - p, e = 1000 - reste * reste / 1000 * reste / 1000;
        rect_t r = { anim.de.x + (anim.vers.x - anim.de.x) * e / 1000, anim.de.y + (anim.vers.y - anim.de.y) * e / 1000,
                     anim.de.w + (anim.vers.w - anim.de.w) * e / 1000, anim.de.h + (anim.vers.h - anim.de.h) * e / 1000 };
        memcpy(screen.px, fond->px, (size_t)screen.w * screen.h * 4);
        coller(anim.image, r, anim.fondu_sortant ? 255 - p * 225 / 1000 : 90 + e * 165 / 1000);
        gfx_present();
        paint_cursor();
        if (p < 1000) __asm__ volatile("sti; hlt");
    } while (p < 1000);
    surface_free(fond);
    surface_free(anim.image);
    anim.image = 0;
    anim.ouvre = 0;
}

static void redraw(void) {
    if (anim.ouvre && (!wm_alive(anim.ouvre) || anim.ouvre->minimized)) anim.ouvre = 0;
    if ((anim.ouvre || anim.image) && animations_possibles()) animer_fenetre();
    else if (anim.image) { surface_free(anim.image); anim.image = 0; anim.ouvre = 0; }
    else anim.ouvre = 0;
    composer(0);
    if (capture_demandee) {                                  /* sans curseur */
        capture_demandee = false;
        image_enregistrer(&screen, "Capture.bmp");
        dirty = true;
    }
    gfx_present();
    paint_cursor();
    dirty = capture_demandee;
}

static void composer(window_t *sauf) {
    paint_desktop();
    paint_widgets();
    for (window_t *w = windows; w; w = w->next) if (!w->minimized && w != sauf) paint_window(w);
    if (aimant && drag_win) {                                /* où la fenêtre va se placer */
        rect_t z = zone_aimant(aimant);
        fill_round(&screen, z.x, z.y, z.w, z.h, WIN_RADIUS, (accent() & 0xFFFFFF) | 0x46000000u);
        stroke_round(&screen, z.x, z.y, z.w, z.h, WIN_RADIUS, accent());
    }
    paint_dock();
    if (nvue) vue_dessiner();
    sur_dessiner(&screen);
    reglages_cacher_pastille(plein_devant());
    reglages_dessiner(&screen, wall_blur);
    if (!reglages_verrouille()) paint_notif();
    if (veille_active) veille_dessiner();
    reglages_filtre(&screen);
}

/* ======================================================= événements */
static bool in(rect_t r, int x, int y) { return x >= r.x && y >= r.y && x < r.x + r.w && y < r.y + r.h; }

static window_t *window_at(int x, int y) {
    window_t *r = 0;
    for (window_t *w = windows; w; w = w->next)
        if (!w->minimized && x >= w->x && y >= w->y && x < w->x + w->w && y < w->y + w->h) r = w;
    return r;
}

static void reduire(window_t *w) {
    anim_depart(w, true);
    w->minimized = true;
    focused = top_visible();
    dirty = true;
}

static void dock_click(int i) {
    if (i == 0) { sur_menu_basculer(); return; }
    sur_fermer();
    if (i > NPIN) {
        window_t *w = dock_extra[i - 1 - NPIN];
        if (w == focused && !w->minimized) reduire(w);
        else wm_focus(w);
        return;
    }
    window_t *found = 0;
    for (window_t *t = windows; t; t = t->next) if (pinned_for(t) == i - 1) found = t;
    if (!found) { wm_lancer(pinned[i - 1].target); return; }
    if (found == focused && !found->minimized) reduire(found);
    else wm_focus(found);
}

static void on_down(int x, int y, bool dbl) {
    if (reglages_verrouille()) { reglages_clic(x, y); return; }
    if (nvue) { vue_clic(x, y); return; }
    if (reglages_clic(x, y)) { sur_fermer(); return; }
    int sur_dock = -1;
    if (in(dock_rect(), x, y)) for (int i = 0; i < 1 + NPIN + ndock_extra; i++) if (in(dock_item(i), x, y)) sur_dock = i;
    if (!(sur_dock == 0) && sur_clic(x, y)) return;
    if (in(clock_rect(), x, y) && !dock_pos) { sur_calendrier_basculer(clock_rect()); return; }
    if (sur_dock >= 0) { dock_click(sur_dock); return; }
    if (in(dock_rect(), x, y)) return;
    window_t *w = window_at(x, y);
    if (w) {
        if (w != focused || w->next) wm_focus(w);
        int b = hit_title_btn(w, x, y);
        if (b == 0) { wm_close(w); return; }
        if (b == 1) { toggle_max(w); return; }
        if (b == 2) { reduire(w); return; }
        if (y < w->y + TITLE_H) {
            if (dbl && !w->dialog) { toggle_max(w); return; }
            drag_win = w; drag_dx = x - w->x; drag_dy = y - w->y;
            return;
        }
        if (w->resizable && !w->maximized) {
            bords = 0;
            if (x < w->x + 7) bords |= 1;
            if (x >= w->x + w->w - 7) bords |= 2;
            if (y >= w->y + w->h - 7) bords |= 4;
            if (x >= w->x + w->w - 16 && y >= w->y + w->h - 16) bords = 6;
            if (bords) {
                resize_win = w; drag_dx = x; drag_dy = y;
                avant_taille = (rect_t){ w->x, w->y, w->w, w->h };
                return;
            }
        }
        rect_t c = wm_client(w);
        if (in(c, x, y)) {
            capture_win = w;
            if (w->mouse) w->mouse(w, dbl ? EV_DBLCLICK : EV_DOWN, x - c.x, y - c.y);
        }
        return;
    }
    if (widgets_visibles()) {
        if (in(widget_heure(), x, y)) { if (dbl) app_horloge(); return; }
        if (in(widget_agenda(), x, y)) { if (dbl) app_agenda(); return; }
        if (in(widget_memoire(), x, y)) { if (dbl) app_moniteur(); return; }
    }
    sel_desk = -1;
    for (int i = 0; P.icones && i < NDESK; i++)
        if (in(desk_rect(i), x, y)) {
            sel_desk = i;
            if (dbl) { char cible[128]; strncpy(cible, bureau_element(i).target, sizeof cible - 1); cible[sizeof cible - 1] = 0; wm_lancer(cible); }
        }
}

static void on_droit(int x, int y) {
    if (reglages_verrouille()) return;
    if (nvue) { vue_fermer(); return; }
    if (in(dock_rect(), x, y)) {                           /* clic droit sur une icône du dock */
        for (int i = 1; i < 1 + NPIN + ndock_extra; i++) {
            if (!in(dock_item(i), x, y)) continue;
            window_t *f = 0;
            int icone;
            if (i <= NPIN) {
                icone = pinned[i - 1].icon;
                for (window_t *t = windows; t; t = t->next) if (pinned_for(t) == i - 1) f = t;
            } else { f = dock_extra[i - 1 - NPIN]; icone = f->icon; }
            int d = dockable_de(icone);
            reglages_fermer();
            sur_droit_dock(x, y, d, d >= 0 && (P.epingles & (1 << d)), d >= 0 ? dockables[d].target : "", f);
            return;
        }
        return;
    }
    window_t *f = window_at(x, y);
    if (f) {
        sur_fermer();
        if (f != focused || f->next) wm_focus(f);
        rect_t c = wm_client(f);
        if (in(c, x, y) && f->mouse) f->mouse(f, EV_DROIT, x - c.x, y - c.y);
        return;
    }
    reglages_fermer();
    for (int i = NFIXES; P.icones && i < NDESK; i++)
        if (in(desk_rect(i), x, y)) { sel_desk = i; sur_droit_fichier(x, y, bureau_element(i).target); return; }
    sur_droit(x, y);
}

/* Zone abîmée par le pointeur. Elle n'est utilisée que si rien d'autre n'a changé (sinon tout est redessiné). */
static rect_t zone;
static bool zone_a_faire, zone_connue;
static void abimer(rect_t r, int marge) {
    if (r.w <= 0 || r.h <= 0) return;
    r = (rect_t){ r.x - marge, r.y - marge, r.w + 2 * marge, r.h + 2 * marge };
    if (!zone_a_faire) { zone = r; zone_a_faire = true; return; }
    int x1 = zone.x + zone.w > r.x + r.w ? zone.x + zone.w : r.x + r.w, y1 = zone.y + zone.h > r.y + r.h ? zone.y + zone.h : r.y + r.h;
    if (r.x < zone.x) zone.x = r.x;
    if (r.y < zone.y) zone.y = r.y;
    zone.w = x1 - zone.x; zone.h = y1 - zone.y;
}
static rect_t cadre(window_t *w) { return w ? (rect_t){ w->x, w->y, w->w, w->h } : (rect_t){ 0, 0, 0, 0 }; }
#define MARGE_OMBRE 32

void wm_dirty_fenetre(window_t *w) {
    if (nvue || veille_active || anim.ouvre || anim.image || reglages_verrouille()) { dirty = true; return; }
    abimer(cadre(w), 0);
}

static bool on_move(int x, int y) {
    if (reglages_verrouille()) return false;
    if (reglages_glisser(x, y)) return true;
    if (nvue) {
        int n = -1;
        for (int i = 0; i < nvue; i++) if (in(vue[i].r, x, y)) n = i;
        if (n == vue_survol) return false;
        vue_survol = n;
        return true;
    }
    static bool dans_le_coin;                               /* coin supérieur gauche : vue d'ensemble */
    bool coin = x <= 1 && y <= 1 && !drag_win;
    if (coin && !dans_le_coin) { dans_le_coin = true; wm_vue_ensemble(); return true; }
    dans_le_coin = coin;
    if (drag_win) {
        if (drag_win->maximized) {
            if ((x - drag_dx - drag_win->x) * (x - drag_dx - drag_win->x) + (y - drag_dy - drag_win->y) * (y - drag_dy - drag_win->y) < 64) return false;
            drag_win->maximized = false; drag_win->w = drag_win->sw; drag_win->h = drag_win->sh; drag_dx = drag_win->w / 2;
        }
        int aimant_avant = aimant;
        rect_t avant = cadre(drag_win);
        aimant = P.aimant && drag_win->resizable && !drag_win->dialog ? aimant_en(x, y) : 0;
        drag_win->x = x - drag_dx;
        drag_win->y = y - drag_dy;
        if (drag_win->y < 0) drag_win->y = 0;
        if (drag_win->y > screen.h - 90) drag_win->y = screen.h - 90;
        if (!aimant && !aimant_avant && !drag_win->maximized && avant.w == drag_win->w && avant.h == drag_win->h) {
            abimer(avant, MARGE_OMBRE);
            abimer(cadre(drag_win), MARGE_OMBRE);
            zone_connue = true;
        }
        return true;
    }
    if (resize_win) {
        int dx = x - drag_dx, dy = y - drag_dy;
        rect_t a = avant_taille, avant = cadre(resize_win);
        if (bords & 2) resize_win->w = a.w + dx < 260 ? 260 : a.w + dx;
        if (bords & 4) resize_win->h = a.h + dy < 160 ? 160 : a.h + dy;
        if (bords & 1) {                                     /* le bord droit reste en place */
            int nl = a.w - dx < 260 ? 260 : a.w - dx;
            resize_win->x = a.x + a.w - nl;
            resize_win->w = nl;
        }
        abimer(avant, MARGE_OMBRE);
        abimer(cadre(resize_win), MARGE_OMBRE);
        zone_connue = true;
        return true;
    }
    bool changed = false;
    if (capture_win && (mbtn & 1) && capture_win->mouse) {
        rect_t c = wm_client(capture_win);
        capture_win->mouse(capture_win, EV_MOVE, x - c.x, y - c.y);
        abimer(cadre(capture_win), MARGE_OMBRE);
        changed = true;
    }
    /* survol */
    window_t *ow = hover_win; int ob = hover_btn_win_id, od = hover_dock, ok = hover_desk;
    bool sur_change = sur_survol(x, y);
    if (dock_peut_rentrer()) {                           /* le dock sort quand on touche le bas, rentre quand on s'éloigne */
        if (y >= screen.h - 3) dock_cache = false;
        else if (y < screen.h - dock_taille() - 90 && !sur_ouverte()) dock_cache = true;
    }
    static bool loupe_avant;
    bool loupe_ici = P.loupe && y >= screen.h - dock_taille() - 30 && !dock_pos;
    if (loupe_ici || loupe_avant) sur_change = true;
    loupe_avant = loupe_ici;
    hover_win = window_at(x, y);
    hover_btn_win_id = hover_win ? hit_title_btn(hover_win, x, y) : -1;
    hover_dock = -1;
    if (in(dock_rect(), x, y)) for (int i = 0; i < 1 + NPIN + ndock_extra; i++) if (in(dock_item(i), x, y)) hover_dock = i;
    hover_desk = -1;
    if (!hover_win && P.icones && !sur_ouverte()) for (int i = 0; i < NDESK; i++) if (in(desk_rect(i), x, y)) hover_desk = i;
    if (hover_win && hover_win->hover) { rect_t c = wm_client(hover_win); if (hover_win->hover(hover_win, x - c.x, y - c.y)) changed = true; }
    bool res = changed || (ow != hover_win && (ob >= 0 || hover_btn_win_id >= 0)) || ob != hover_btn_win_id
        || od != hover_dock || ok != hover_desk || sur_change;
    if (res) {                                               /* seulement ce qui a réagi */
        if (changed || ob != hover_btn_win_id || (ow != hover_win && ob >= 0)) { abimer(cadre(ow), MARGE_OMBRE); abimer(cadre(hover_win), MARGE_OMBRE); }
        if (od != hover_dock || loupe_ici || loupe_avant) abimer(dock_rect(), 90);
        if (ok != hover_desk) { if (ok >= 0) abimer(desk_rect(ok), 14); if (hover_desk >= 0) abimer(desk_rect(hover_desk), 14); }
        zone_connue = !sur_ouverte() && !sur_change && !loupe_avant;
    }
    return res;
}

static void on_up(int x, int y) {
    reglages_relacher();
    if (drag_win && aimant) placer(drag_win, aimant);
    aimant = 0;
    drag_win = resize_win = 0;
    if (capture_win && capture_win->mouse) {
        rect_t c = wm_client(capture_win);
        capture_win->mouse(capture_win, EV_UP, x - c.x, y - c.y);
    }
    capture_win = 0;
}

void wm_pump(void) {
    mouse_evt_t e;
    bool moved = false;
    net_poll();
    static int idle_depth;
    if (!idle_depth) { idle_depth++; for (int i = 0; i < nidle; i++) idle_fns[i](); idle_depth--; }
    while (mouse_get(&e)) {
        derniere_action = ticks;
        if (veille_active) { veille_active = false; mbtn = e.buttons; dirty = true; continue; }
        mx += e.dx; my += e.dy;
        if (mx < 0) mx = 0;
        if (my < 0) my = 0;
        if (mx >= screen.w) mx = screen.w - 1;
        if (my >= screen.h) my = screen.h - 1;
        moved = true;
        uint8_t pressed = e.buttons & ~mbtn, released = mbtn & ~e.buttons;
        mbtn = e.buttons;
        if (pressed & 1) {
            bool dbl = ticks - last_click_tick < 45 && (mx - last_click_x) * (mx - last_click_x) + (my - last_click_y) * (my - last_click_y) < 50;
            last_click_tick = dbl ? 0 : ticks; last_click_x = mx; last_click_y = my;
            on_down(mx, my, dbl);
        }
        if (pressed & 2) on_droit(mx, my);
        if (released & 1) on_up(mx, my);
        if (pressed || released) dirty = true;
        if (e.dz && !reglages_verrouille()) {
            window_t *w = window_at(mx, my);
            if (w && w->scroll) { w->scroll(w, e.dz); dirty = true; }
        }
    }
    if (moved) {
        int dock_avant = dock_pos;
        bool plein_avant = plein_devant();
        zone_connue = false;
        bool deja = zone_a_faire;
        rect_t avant_zone = zone;
        if (on_move(mx, my)) {
            /* une partie seulement, si rien d'autre ne bouge sur l'écran */
            if (!zone_connue || nvue || veille_active || anim.ouvre || anim.image || notif[0] || reglages_verrouille()
                || dock_pos != dock_avant || plein_devant() != plein_avant) dirty = true;
        } else { zone_a_faire = deja; zone = avant_zone; }
    }

    int k;
    while ((k = kbd_get()) >= 0) {
        derniere_action = ticks;
        if (veille_active) { if (k != KEY_ALT_FIN) { veille_active = false; dirty = true; } continue; }
        if (reglages_touche(k)) { dirty = true; continue; }
        if (nvue && (k == 27 || k == KEY_VUE)) vue_fermer();
        else if (k == KEY_VUE) wm_vue_ensemble();
        else if (nvue) { }
        else if (k == KEY_VOL_PLUS || k == KEY_VOL_MOINS || k == KEY_MUET) {
            static int avant_muet = 60;
            if (!snd_present()) wm_notify("Aucune carte son détectée.");
            else {
                int v = snd_volume();
                if (k == KEY_MUET) { if (v) { avant_muet = v; v = 0; } else v = avant_muet; }
                else v += k == KEY_VOL_PLUS ? 10 : -10;
                snd_set_volume(v < 0 ? 0 : v > 100 ? 100 : v);
                char m[40]; snprintf(m, sizeof m, "Volume : %d %%", snd_volume());
                wm_notify(m);
            }
        }
        else if (k == KEY_CAPTURE) wm_capturer();
        else if (k == KEY_SUPER) { sur_menu_basculer(); reglages_fermer(); }
        else if (sur_touche(k)) { }
        else if (k == KEY_CTRL + 'q') { if (focused && !focused->dialog) wm_close(focused); }
        else if (k >= KEY_PLACER_G && k <= KEY_PLACER_B) {
            window_t *f = focused;
            if (f && !f->minimized) {
                if (k == KEY_PLACER_G) placer(f, 1);
                else if (k == KEY_PLACER_D) placer(f, 2);
                else if (k == KEY_PLACER_H) placer(f, 3);
                else if (f->maximized) toggle_max(f);
                else reduire(f);
            }
        }
        else if (focused && !focused->minimized && focused->key) focused->key(focused, k);
        dirty = true;
    }

    if (P.veille && !reglages_verrouille() && ticks - derniere_action > (uint32_t)P.veille * 6000) {
        derniere_action = ticks;
        sur_fermer();
        reglages_verrouiller();
        dirty = true;
    }

    /* pas pendant qu'on regarde une vidéo, un site, l'écran distant ou une installation */
    bool on_regarde = focused && !focused->minimized && (focused->icon == ICON_BROWSER || focused->icon == ICON_YOUTUBE
                      || focused->icon == ICON_REMOTE || focused->icon == ICON_DISK);
    if (P.economiseur && !veille_active && !on_regarde && ticks - derniere_action > 18000) veille_commencer();
    if (veille_active) {
        static uint32_t pas;
        if (ticks - pas >= 8) {
            pas = ticks;
            for (int i = 0; i < NBULLES; i++) {
                bulles[i].y -= bulles[i].v;
                if (bulles[i].y < -bulles[i].r) bulle_neuve(i, true);
            }
            dirty = true;
        }
    }

    static uint32_t last_rtc;
    if (ticks - last_rtc >= 100) {
        last_rtc = ticks;
        rtc_time_t t; rtc_read(&t);
        if (t.min != last_minute) { last_minute = t.min; dirty = true; }
        /* on n'agit qu'au changement de tranche : un choix fait à la main tient jusqu'à la suivante */
        static int tranche_theme = -1, tranche_nuit = -1;
        rtc_time_t l; local_time(&l);
        int sombre = l.hour >= 19 || l.hour < 7, nuit = l.hour >= 21 || l.hour < 7;
        if (!P.auto_theme) tranche_theme = -1;
        else if (sombre != tranche_theme) { tranche_theme = sombre; P.sombre = sombre; prefs_enregistrer(); }
        if (!P.auto_nuit) tranche_nuit = -1;
        else if (nuit != tranche_nuit) { tranche_nuit = nuit; P.nuit = nuit; prefs_enregistrer(); }
    }
    if (notif[0] && (int32_t)(ticks - notif_until) > 0) dirty = true;

    dock_animer();
#ifdef BANC
    {
        static int complets, partiels; static uint32_t dit;
        if (dirty) complets++; else if (zone_a_faire) partiels++;
        if (ticks - dit > 200) { dit = ticks; if (complets || partiels) kprintf("BANC redessins : %d complets, %d partiels (zone %dx%d)\n", complets, partiels, zone.w, zone.h); complets = partiels = 0; }
    }
#endif
    if (dirty) redraw();
    else if (zone_a_faire && !anim.ouvre && !anim.image && !capture_demandee) {
        gfx_limiter(zone);
        composer(0);
        gfx_liberer();
        gfx_present_zone(zone);
        paint_cursor();
    } else if (moved) move_cursor();
    zone_a_faire = false;
    uint32_t avant = ticks;
    __asm__ volatile("sti; hlt");
    repos += ticks - avant;                  /* battements d'horloge passés à attendre */
    if (ticks - debut_mesure >= 100) {
        uint32_t total = ticks - debut_mesure;
        charge = repos >= total ? 0 : (int)((total - repos) * 100 / total);
        debut_mesure = ticks;
        repos = 0;
    }
}

void wm_init(void) {
    prefs_lire();
    horloge_demarrer();
    if (P.code[0]) reglages_verrouiller();       /* un code protège aussi le démarrage */
    wm_refaire_fond();
    mx = screen.w / 2; my = screen.h / 2;
}

#ifdef BANC
/* banc d'essai (make EXTRA=-DBANC) : temps de dessin, écrit sur le port série */
static void banc_images(const char *nom, window_t *bouge) {
    int n = 0;
    uint32_t t0 = ticks;
    while (ticks - t0 < 300) {                       /* trois secondes */
        if (bouge) bouge->x += (n & 16) ? -3 : 3;
        composer(0);
        gfx_present();
        n++;
    }
    kprintf("BANC %s : %d images en 3 s, soit %d ms par image\n", nom, n, n ? (int)(ticks - t0) * 10 / n : 0);
}
#define BANC_PART(nom, code) do { int n = 0; uint32_t t0 = ticks; while (ticks - t0 < 100) { code; n++; } \
    kprintf("BANC   %s : %d.%d ms\n", nom, 1000 / n, 10000 / n % 10); } while (0)
static void banc(void) {
    for (int i = 0; i < 40; i++) wm_pump();
    banc_images("bureau", 0);
    BANC_PART("fond et icones", paint_desktop());
    BANC_PART("widgets", paint_widgets());
    BANC_PART("dock", paint_dock());
    BANC_PART("pastille", reglages_dessiner(&screen, wall_blur));
    BANC_PART("envoi sans changement", gfx_present());
    wm_lancer("app:terminal");
    wm_lancer("app:files");
    wm_lancer("app:browser");
    anim.ouvre = 0;
    for (int i = 0; i < 12; i++) wm_pump();
    BANC_PART("une fenetre", paint_window(focused));
    {
        window_t *f = focused;
        int x = f->x, y = f->y, W = f->w, H = f->h, R = WIN_RADIUS;
        BANC_PART(".ombre", shadow(&screen, x, y, W, H, R, 22, 70));
        BANC_PART(".verre", blit_round_from(&screen, wall_blur, x, y, W, H, R));
        BANC_PART(".teinte", fill_round(&screen, x, y, W, H, R, RGBA(255, 255, 255, 120)));
        BANC_PART(".traits", { stroke_round(&screen, x, y, W, H, R, RGBA(255, 255, 255, 170)); stroke_round(&screen, x - 1, y - 1, W + 2, H + 2, R + 1, RGBA(0, 0, 0, 40)); });
        BANC_PART(".contenu", if (f->paint) f->paint(f, &screen, wm_client(f)));
        reset_clip(&screen);
    }
    banc_images("trois fenetres", 0);
    banc_images("fenetre deplacee", focused);
    {   /* le même déplacement avec le redessin partiel */
        int n = 0;
        uint32_t t0 = ticks;
        while (ticks - t0 < 300) {
            zone_a_faire = false;
            abimer((rect_t){ focused->x, focused->y, focused->w, focused->h }, MARGE_OMBRE);
            focused->x += (n & 16) ? -3 : 3;
            abimer((rect_t){ focused->x, focused->y, focused->w, focused->h }, MARGE_OMBRE);
            gfx_limiter(zone); composer(0); gfx_liberer(); gfx_present_zone(zone);
            n++;
        }
        zone_a_faire = false;
        kprintf("BANC fenetre deplacee, redessin partiel : %d ms par image\n", n ? (int)(ticks - t0) * 10 / n : 0);
    }
    uint32_t *z = kmalloc(4u << 20);
    int n = 0;
    uint32_t t0 = ticks;
    while (ticks - t0 < 100) { memset(z, n, 4u << 20); n++; }
    kprintf("BANC memoire : %d Mo effaces par seconde\n", n * 4);
    kfree(z);
    kprintf("BANC fini\n");
}
#endif
void wm_run(void) {
#ifdef BANC
    banc();
#endif
    for (;;) wm_pump();
}

/* ======================================================= boîte de dialogue modale */
typedef struct { const char *text; bool done; bool hover; } msgbox_t;

static rect_t msg_btn(window_t *w) {
    rect_t c = wm_client(w);
    return (rect_t){ c.w - 110, c.h - 48, 96, 36 };
}

static void msg_paint(window_t *w, surface_t *s, rect_t c) {
    msgbox_t *m = w->data;
    fill_round(s, c.x, c.y, c.w, c.h, 10, RGBA(255, 255, 255, 150));
    draw_icon(s, ICON_ABOUT, c.x + 18, c.y + 18, 36);
    /* texte sur plusieurs lignes (\n) */
    int y = c.y + 22;
    char line[160]; int n = 0;
    for (const char *p = m->text;; p++) {
        if (*p == '\n' || !*p || n == 159) {
            line[n] = 0;
            draw_text(s, font_ui, c.x + 70, y, line, RGB(20, 24, 40));
            y += font_ui->height + 4; n = 0;
            if (!*p) break;
            if (*p != '\n') line[n++] = *p;
        } else line[n++] = *p;
    }
    rect_t b = msg_btn(w);
    b.x += c.x; b.y += c.y;
    fill_round(s, b.x, b.y, b.w, b.h, 10, m->hover ? RGB(70, 110, 255) : RGB(90, 130, 255));
    draw_text_center(s, font_bold, b, "OK", RGB(255, 255, 255));
}

static void msg_mouse(window_t *w, int ev, int x, int y) {
    msgbox_t *m = w->data;
    rect_t b = msg_btn(w);
    bool on = in(b, x, y);
    m->hover = on;
    if (ev == EV_UP && on) m->done = true;
}

static void msg_key(window_t *w, int k) {
    msgbox_t *m = w->data;
    if (k == '\n' || k == 27 || k == ' ') m->done = true;
}

void wm_message_box(const char *title, const char *text) {
    msgbox_t m = { text, false, false };
    int lines = 1, maxw = 0, cur = 0;
    for (const char *p = text; *p; p++) if (*p == '\n') lines++;
    char tmp[160]; int n = 0;
    for (const char *p = text;; p++) {
        if (*p == '\n' || !*p || n == 159) { tmp[n] = 0; cur = text_width(font_ui, tmp); if (cur > maxw) maxw = cur; n = 0; if (!*p) break; }
        else tmp[n++] = *p;
    }
    int w = maxw + 120; if (w < 340) w = 340;
    int h = TITLE_H + 8 + 30 + lines * (font_ui->height + 4) + 60;
    window_t *win = wm_open(title, ICON_ABOUT, w, h);
    win->x = (screen.w - w) / 2; win->y = (screen.h - h) / 2 - 40;
    win->dialog = true; win->resizable = false;
    win->data = &m;
    win->paint = msg_paint; win->mouse = msg_mouse; win->key = msg_key;
    while (!m.done && wm_alive(win)) wm_pump();
    if (wm_alive(win)) wm_close(win);
    win->data = 0;
}


/* ======================================================= services pour BTIA (l'assistant IA) */
bool wm_set_theme(const char *name) {
    for (int i = 0; i < NB_FONDS; i++)
        if (!stricmp(name, NOMS_FONDS[i])) { P.fond = i; prefs_enregistrer(); wm_refaire_fond(); return true; }
    return false;
}
const char *wm_theme_list(void) { return "violet, ocean, foret, coucher, nuit, aurore, dunes, vagues, monts, graphite"; }

window_t *wm_fenetre(int i) {
    for (window_t *t = windows; t; t = t->next) if (!t->closed && !t->dialog && !i--) return t;
    return 0;
}

int wm_list_windows(char *out, int max) {
    int k = 0, n = 0;
    out[0] = 0;
    for (window_t *t = windows; t && k < max - 80; t = t->next) {
        if (t->closed) continue;
        k += snprintf(out + k, max - k, "%s- %s%s\n", "", t->title, t == focused ? " (au premier plan)" : t->minimized ? " (réduite)" : "");
        n++;
    }
    if (!n) snprintf(out, max, "(aucune fenêtre ouverte)\n");
    return n;
}

bool wm_close_title(const char *title) {
    for (window_t *t = windows; t; t = t->next)
        if (!t->closed && (!stricmp(t->title, title) || strstr(t->title, title))) { wm_close(t); return true; }
    return false;
}

/* boîte de dialogue Oui / Non (bloquante) */
typedef struct { const char *text; int answer; int hover; } confirm_t;
static rect_t conf_btn(window_t *w, int i) { rect_t c = wm_client(w); return (rect_t){ c.w - 220 + i * 110, c.h - 48, 100, 36 }; }
static void conf_paint(window_t *w, surface_t *s, rect_t c) {
    confirm_t *m = w->data;
    fill_round(s, c.x, c.y, c.w, c.h, 10, RGBA(255, 255, 255, 160));
    draw_icon(s, ICON_AI, c.x + 18, c.y + 18, 36);
    int y = c.y + 20; char line[200]; int n = 0;
    for (const char *p = m->text;; p++) {
        if (*p == '\n' || !*p || n == 199) {
            line[n] = 0; draw_text(s, font_ui, c.x + 70, y, line, RGB(20, 24, 40)); y += font_ui->height + 4; n = 0;
            if (!*p) break;
            if (*p != '\n') line[n++] = *p;
        } else line[n++] = *p;
    }
    for (int i = 0; i < 2; i++) {
        rect_t b = conf_btn(w, i); b.x += c.x; b.y += c.y;
        fill_round(s, b.x, b.y, b.w, b.h, 10, i ? RGB(232, 72, 85) : RGBA(255, 255, 255, 220));
        draw_text_center(s, font_bold, b, i ? "Oui" : "Non", i ? RGB(255, 255, 255) : RGB(20, 24, 40));
    }
}
static void conf_mouse(window_t *w, int ev, int x, int y) {
    confirm_t *m = w->data;
    if (ev != EV_UP) return;
    for (int i = 0; i < 2; i++) if (in(conf_btn(w, i), x, y)) m->answer = i;
}
static void conf_key(window_t *w, int k) { confirm_t *m = w->data; if (k == 27) m->answer = 0; if (k == '\n') m->answer = 1; }

bool wm_confirm(const char *title, const char *text) {
    confirm_t m = { text, -1, -1 };
    int lines = 1, maxw = 0;
    char tmp[200]; int n = 0;
    for (const char *p = text;; p++) {
        if (*p == '\n' || !*p || n == 199) { tmp[n] = 0; int cw = text_width(font_ui, tmp); if (cw > maxw) maxw = cw; n = 0; if (*p == '\n') lines++; if (!*p) break; }
        else tmp[n++] = *p;
    }
    int w = maxw + 120; if (w < 380) w = 380;
    int h = TITLE_H + 8 + 30 + lines * (font_ui->height + 4) + 60;
    window_t *win = wm_open(title, ICON_AI, w, h);
    win->x = (screen.w - w) / 2; win->y = (screen.h - h) / 2 - 40;
    win->dialog = true; win->resizable = false;
    win->data = &m; win->paint = conf_paint; win->mouse = conf_mouse; win->key = conf_key;
    while (m.answer < 0 && wm_alive(win)) wm_pump();
    if (wm_alive(win)) wm_close(win);
    win->data = 0;
    return m.answer == 1;
}
