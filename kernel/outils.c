/* BTOS — Calculatrice et Moniteur d'activité. */
#include "systeme.h"
#include "wm.h"
#include "vfs.h"
#include "outils.h"

static bool dans(rect_t r, int x, int y) { return x >= r.x && y >= r.y && x < r.x + r.w && y < r.y + r.h; }

/* ================================================================ calcul
 * Nombres à virgule fixe (6 décimales) : exacts pour les sommes d'argent, sans surprise
 * d'arrondi binaire. Priorités usuelles, parenthèses, pourcentage. */
#define ECHELLE 1000000LL
#define LIMITE (1000000000000LL * ECHELLE)

/* division 64 bits par un nombre 64 bits, sans la bibliothèque du compilateur */
static uint64_t divise(uint64_t n, uint64_t d, uint64_t *reste) {
    uint64_t q = 0, r = 0;
    for (int i = 63; i >= 0; i--) {
        r = (r << 1) | ((n >> i) & 1);
        if (r >= d) { r -= d; q |= 1ULL << i; }
    }
    if (reste) *reste = r;
    return q;
}

typedef struct { const char *p; bool faux; int profondeur; } ana_t;
static int64_t expression(ana_t *a);
static void blancs(ana_t *a) { while (*a->p == ' ') a->p++; }

static int64_t borner(ana_t *a, int64_t v) { if (v > LIMITE || v < -LIMITE) { a->faux = true; return 0; } return v; }

static int64_t fois(ana_t *a, int64_t x, int64_t y) {
    bool neg = (x < 0) != (y < 0);
    uint64_t ux = x < 0 ? -x : x, uy = y < 0 ? -y : y, fx, fy;
    uint64_t ex = divise(ux, ECHELLE, &fx), ey = divise(uy, ECHELLE, &fy);
    if (ex && ey > divise(LIMITE / ECHELLE, ex, 0)) { a->faux = true; return 0; }
    uint64_t r = ex * ey * ECHELLE + ex * fy + ey * fx + divise(fx * fy + ECHELLE / 2, ECHELLE, 0);
    return borner(a, neg ? -(int64_t)r : (int64_t)r);
}

static int64_t par(ana_t *a, int64_t x, int64_t y) {
    if (!y) { a->faux = true; return 0; }
    bool neg = (x < 0) != (y < 0);
    uint64_t ux = x < 0 ? -x : x, uy = y < 0 ? -y : y, r;
    uint64_t q = divise(ux, uy, &r), dec = 0;
    if (q > LIMITE / ECHELLE) { a->faux = true; return 0; }
    for (int i = 0; i < 6; i++) {                 /* les 6 décimales, chiffre par chiffre */
        r *= 10;
        uint64_t c = divise(r, uy, &r);
        dec = dec * 10 + c;
    }
    if (r * 2 >= uy) dec++;
    uint64_t v = q * ECHELLE + dec;
    return borner(a, neg ? -(int64_t)v : (int64_t)v);
}

static int64_t facteur(ana_t *a) {
    blancs(a);
    if (*a->p == '-') { a->p++; return -facteur(a); }
    if (*a->p == '+') { a->p++; return facteur(a); }
    int64_t v = 0;
    if (*a->p == '(') {
        a->p++;
        if (++a->profondeur > 24) { a->faux = true; return 0; }
        v = expression(a);
        a->profondeur--;
        blancs(a);
        if (*a->p == ')') a->p++; else a->faux = true;
    } else {
        bool chiffre = false;
        int64_t ent = 0, dec = 0, poids = ECHELLE;
        while (*a->p >= '0' && *a->p <= '9') {
            ent = ent * 10 + *a->p++ - '0'; chiffre = true;
            if (ent > LIMITE / ECHELLE) { a->faux = true; return 0; }
        }
        if (*a->p == '.' || *a->p == ',') {
            a->p++;
            while (*a->p >= '0' && *a->p <= '9') { if (poids > 1) { poids /= 10; dec += (*a->p - '0') * poids; } a->p++; chiffre = true; }
        }
        if (!chiffre) { a->faux = true; return 0; }
        v = ent * ECHELLE + dec;
    }
    blancs(a);
    while (*a->p == '%') { a->p++; v = par(a, v, 100 * ECHELLE); blancs(a); }
    return v;
}

static int64_t terme(ana_t *a) {
    int64_t v = facteur(a);
    for (;;) {
        blancs(a);
        char o = *a->p;
        if (o != '*' && o != '/' && o != 'x') return v;
        a->p++;
        int64_t w = facteur(a);
        if (a->faux) return 0;
        v = o == '/' ? par(a, v, w) : fois(a, v, w);
    }
}

static int64_t expression(ana_t *a) {
    int64_t v = terme(a);
    for (;;) {
        blancs(a);
        char o = *a->p;
        if (o != '+' && o != '-') return v;
        a->p++;
        int64_t w = terme(a);
        if (a->faux) return 0;
        v = borner(a, o == '+' ? v + w : v - w);
    }
}

bool calculer(const char *expr, char *out, int max) {
    ana_t a = { expr, false, 0 };
    int64_t v = expression(&a);
    blancs(&a);
    if (a.faux || *a.p) return false;
    bool neg = v < 0;
    uint64_t dec, ent = divise(neg ? -v : v, ECHELLE, &dec);
    char e[24], tmp[24];
    int n = 0;
    do { uint64_t c; ent = divise(ent, 10, &c); tmp[n++] = '0' + c; } while (ent);
    for (int i = 0; i < n; i++) e[i] = tmp[n - 1 - i];
    e[n] = 0;
    if (!dec) snprintf(out, max, "%s%s", neg ? "-" : "", e);
    else {
        char d[8];
        uint32_t x = (uint32_t)dec;
        for (int i = 5; i >= 0; i--) { d[i] = '0' + x % 10; x /= 10; }
        int l = 6; while (l && d[l - 1] == '0') l--;
        d[l] = 0;
        snprintf(out, max, "%s%s,%s", neg ? "-" : "", e, d);
    }
    return true;
}

/* ================================================================ calculatrice */
static const char *TOUCHES[5][4] = { { "C", "(", ")", "/" }, { "7", "8", "9", "*" }, { "4", "5", "6", "-" },
                                     { "1", "2", "3", "+" }, { "0", ",", "%", "=" } };
typedef struct { char e[80], avant[96]; int n, survol; bool fini; } calc_t;

static rect_t case_calc(rect_t c, int l, int k) {
    int w = (c.w - 40) / 4, h = (c.h - 96 - 40) / 5;
    return (rect_t){ 8 + k * (w + 8), 96 + l * (h + 8), w, h };
}

static void calc_saisir(calc_t *q, const char *t) {
    if (!strcmp(t, "C")) { q->n = 0; q->e[0] = 0; q->avant[0] = 0; q->fini = false; return; }
    if (!strcmp(t, "<")) { if (q->n) q->e[--q->n] = 0; q->fini = false; return; }
    if (!strcmp(t, "=")) {
        char r[40];
        if (!q->n) return;
        snprintf(q->avant, sizeof q->avant, "%s =", q->e);
        if (calculer(q->e, r, sizeof r)) { strncpy(q->e, r, sizeof q->e - 1); q->n = strlen(q->e); q->fini = true; }
        else { snprintf(q->avant, sizeof q->avant, "Calcul impossible"); }
        return;
    }
    if (q->fini && ((*t >= '0' && *t <= '9') || *t == '(')) { q->n = 0; q->e[0] = 0; }
    q->fini = false;
    int l = strlen(t);
    if (q->n + l < 60) { memcpy(q->e + q->n, t, l); q->n += l; q->e[q->n] = 0; }
}

static void calc_peindre(window_t *w, surface_t *s, rect_t c) {
    calc_t *q = w->data;
    const theme_t *T = theme_ui();
    fill_round(s, c.x, c.y, c.w, c.h, 10, T->fond);
    surface_t t = *s; set_clip(&t, (rect_t){ c.x + 8, c.y, c.w - 16, 90 });
    draw_text(&t, font_ui, c.x + c.w - 14 - text_width(font_ui, q->avant), c.y + 18, q->avant, T->doux);
    const char *v = q->n ? q->e : "0";
    while (*v && text_width(font_big, v) > c.w - 28) v++;
    draw_text(&t, font_big, c.x + c.w - 14 - text_width(font_big, v), c.y + 46, v, T->texte);
    for (int l = 0; l < 5; l++)
        for (int k = 0; k < 4; k++) {
            rect_t r = case_calc(c, l, k); r.x += c.x; r.y += c.y;
            const char *n = TOUCHES[l][k];
            bool egal = *n == '=', op = k == 3 || l == 0;
            uint32_t fd = egal ? accent() : op ? T->carte : T->solide;
            if (q->survol == 1 + l * 4 + k) fd = blend(fd | 0xFF000000u, accent(), 50);
            fill_round(s, r.x, r.y, r.w, r.h, 10, fd);
            draw_text_center(s, font_h2, r, *n == '*' ? "×" : *n == '/' ? "÷" : n,
                             egal ? RGB(255, 255, 255) : *n == 'C' ? RGB(226, 76, 68) : op ? accent() : T->texte);
        }
}

static int calc_case(window_t *w, int x, int y) {
    rect_t c = wm_client(w);
    for (int l = 0; l < 5; l++) for (int k = 0; k < 4; k++) if (dans(case_calc(c, l, k), x, y)) return 1 + l * 4 + k;
    return 0;
}
static void calc_souris(window_t *w, int ev, int x, int y) {
    if (ev != EV_DOWN && ev != EV_DBLCLICK) return;
    int i = calc_case(w, x, y);
    if (i) { calc_saisir(w->data, TOUCHES[(i - 1) / 4][(i - 1) % 4]); wm_dirty(); }
}
static bool calc_survol(window_t *w, int x, int y) {
    calc_t *q = w->data;
    int i = calc_case(w, x, y);
    if (i == q->survol) return false;
    q->survol = i;
    return true;
}
static void calc_touche(window_t *w, int k) {
    char t[2] = { 0, 0 };
    if (k == '\n' || k == '=') calc_saisir(w->data, "=");
    else if (k == '\b') calc_saisir(w->data, "<");
    else if (k == 27 || k == 'c' || k == KEY_DEL) calc_saisir(w->data, "C");
    else if ((k >= '0' && k <= '9') || k == '+' || k == '-' || k == '*' || k == '/' || k == '(' || k == ')' || k == '%' || k == ',' || k == '.') {
        t[0] = k == '.' ? ',' : k;
        calc_saisir(w->data, t);
    }
}
static void liberer_donnees(window_t *w) { kfree(w->data); w->data = 0; }

window_t *app_calculatrice(void) {
    window_t *w = wm_open("Calculatrice", ICON_CALC, 300, 430);
    w->data = kcalloc(sizeof(calc_t));
    w->paint = calc_peindre; w->mouse = calc_souris; w->hover = calc_survol; w->key = calc_touche; w->on_close = liberer_donnees;
    return w;
}

/* ================================================================ moniteur d'activité */
#define HIST 90
typedef struct { uint8_t mem[HIST], cpu[HIST]; int survol; } moni_t;
static window_t *moniteur;
static moni_t *mesures;

static void moni_mesurer(void) {
    static uint32_t dernier;
    if (!moniteur || !wm_alive(moniteur) || ticks - dernier < 100) return;
    dernier = ticks;
    memmove(mesures->mem, mesures->mem + 1, HIST - 1);
    memmove(mesures->cpu, mesures->cpu + 1, HIST - 1);
    mesures->cpu[HIST - 1] = wm_charge();
    size_t total = heap_total();
    mesures->mem[HIST - 1] = total ? (heap_used() >> 10) * 100 / (total >> 10) : 0;
    if (!moniteur->minimized) wm_dirty();
}

static void moni_peindre(window_t *w, surface_t *s, rect_t c) {
    const theme_t *T = theme_ui();
    fill_round(s, c.x, c.y, c.w, c.h, 10, T->fond);
    char t[96];
    rect_t g = { c.x + 12, c.y + 12, c.w - 24, 110 };
    for (int q = 0; q < 2; q++) {                             /* processeur à gauche, mémoire à droite */
        int lg = (g.w - 10) / 2, x0 = g.x + q * (lg + 10);
        fill_round(s, x0, g.y, lg, g.h, 12, T->carte);
        if (!q) snprintf(t, sizeof t, "Processeur : %d %%", wm_charge());
        else snprintf(t, sizeof t, "Mémoire : %u Mo", (unsigned)(heap_used() >> 20));
        draw_text(s, font_bold, x0 + 12, g.y + 8, t, T->texte);
        uint32_t col = q ? accent() : RGB(30, 170, 110);
        int gx = x0 + 12, gw = lg - 24, gy = g.y + 34, gh = 64;
        fill_rect(s, gx, gy + gh, gw, 1, T->ligne);
        int haut = 1;                                          /* la mémoire s'affiche à son échelle */
        if (q) for (int i = 0; i < HIST; i++) if (mesures->mem[i] > haut) haut = mesures->mem[i];
        int plein = q ? haut * 3 / 2 + 2 : 100;
        for (int i = 0; i < gw; i++) {
            int v = q ? mesures->mem[i * HIST / gw] : mesures->cpu[i * HIST / gw], h = v * gh / plein;
            if (h > gh) h = gh;
            if (v && !h) h = 1;
            fill_rect(s, gx + i, gy + gh - h, 1, h, (col & 0xFFFFFF) | 0x70000000u);
            fill_rect(s, gx + i, gy + gh - h, 1, 2, col);
        }
    }
    int y = g.y + g.h + 14;
    draw_text(s, font_bold, c.x + 14, y, "Fenêtres ouvertes", T->texte);
    unsigned sec = ticks / 100;
    snprintf(t, sizeof t, "allumé depuis %u min", sec / 60);
    draw_text(s, font_ui, c.x + c.w - 14 - text_width(font_ui, t), y, t, T->doux);
    y += 24;
    window_t *f;
    for (int i = 0; (f = wm_fenetre(i)) && y + 34 <= c.y + c.h - 4; i++, y += 38) {
        rect_t r = { c.x + 12, y, c.w - 24, 34 };
        fill_round(s, r.x, r.y, r.w, r.h, 9, T->carte);
        draw_icon(s, f->icon, r.x + 8, r.y + 7, 20);
        surface_t k = *s; set_clip(&k, (rect_t){ r.x + 36, r.y, r.w - 130, r.h });
        draw_text(&k, font_ui, r.x + 36, r.y + (r.h - font_ui->height) / 2, f->title, T->texte);
        if (f != w) {
            rect_t b = { r.x + r.w - 84, r.y + 4, 78, 26 };
            fill_round(s, b.x, b.y, b.w, b.h, 8, mesures->survol == i + 1 ? RGB(226, 76, 68) : T->fond);
            draw_text_center(s, font_ui, b, "Fermer", mesures->survol == i + 1 ? RGB(255, 255, 255) : T->texte);
        }
    }
}

static int moni_case(window_t *w, int x, int y) {
    rect_t c = wm_client(w);
    int y0 = 12 + 110 + 14 + 24;
    if (x < c.w - 12 - 84 || x >= c.w - 18 || y < y0) return 0;
    int i = (y - y0) / 38;
    window_t *f = wm_fenetre(i);
    return f && f != w && y0 + i * 38 + 34 <= c.h - 4 && (y - y0) % 38 < 34 ? i + 1 : 0;
}
static void moni_souris(window_t *w, int ev, int x, int y) {
    if (ev != EV_DOWN && ev != EV_DBLCLICK) return;
    int i = moni_case(w, x, y);
    if (i) { window_t *f = wm_fenetre(i - 1); if (f && !f->dialog) wm_close(f); wm_dirty(); }
}
static bool moni_survol(window_t *w, int x, int y) {
    int i = moni_case(w, x, y);
    if (i == mesures->survol) return false;
    mesures->survol = i;
    return true;
}
static void moni_fermer(window_t *w) { moniteur = 0; kfree(w->data); w->data = 0; mesures = 0; }

window_t *app_moniteur(void) {
    static bool inactif;
    if (moniteur && wm_alive(moniteur)) { wm_focus(moniteur); return moniteur; }
    if (!inactif) { inactif = true; wm_add_idle(moni_mesurer); }
    window_t *w = wm_open("Moniteur d'activité", ICON_MONITEUR, 440, 460);
    mesures = kcalloc(sizeof *mesures);
    w->data = mesures;
    w->paint = moni_peindre; w->mouse = moni_souris; w->hover = moni_survol; w->on_close = moni_fermer;
    moniteur = w;
    return w;
}
