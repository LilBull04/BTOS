/* BTOS — « Agenda » : un mois à gauche, les événements du jour choisi à droite.
 * Enregistré en texte simple dans /Documents/agenda.txt, une ligne « AAAA-MM-JJ texte ». */
#include "systeme.h"
#include "wm.h"
#include "vfs.h"
#include "agenda.h"

#define FICHIER "/Documents/agenda.txt"
#define MAXI 120
typedef struct { int a, m, j; char texte[80]; } evt_t;
static evt_t evts[MAXI];
static int nevts;

static bool dans(rect_t r, int x, int y) { return x >= r.x && y >= r.y && x < r.x + r.w && y < r.y + r.h; }
static int chiffres(const char *p, int n) {
    int v = 0;
    for (int i = 0; i < n; i++) { if (p[i] < '0' || p[i] > '9') return -1; v = v * 10 + p[i] - '0'; }
    return v;
}

/* relu à chaque fois : le fichier peut avoir été modifié dans le Bloc-notes */
static void lire(void) {
    nevts = 0;
    vfs_file_t *f = vfs_find(FICHIER);
    if (!f || f->is_dir) return;
    const char *p = (const char *)f->data, *fin = p + f->size;
    while (p < fin && nevts < MAXI) {
        const char *e = p; while (e < fin && *e != '\n') e++;
        if (e - p > 11 && p[4] == '-' && p[7] == '-' && p[10] == ' ') {
            evt_t *v = &evts[nevts];
            v->a = chiffres(p, 4); v->m = chiffres(p + 5, 2); v->j = chiffres(p + 8, 2);
            int n = e - p - 11;
            if (n >= (int)sizeof v->texte) n = sizeof v->texte - 1;
            memcpy(v->texte, p + 11, n);
            while (n && v->texte[n - 1] == '\r') n--;
            v->texte[n] = 0;
            if (v->a > 0 && v->m >= 1 && v->m <= 12 && v->j >= 1 && v->j <= 31 && n) nevts++;
        }
        p = e + 1;
    }
}

static void ecrire(void) {
    static char t[MAXI * 96];
    int n = 0;
    for (int i = 0; i < nevts && n < (int)sizeof t - 100; i++)
        n += snprintf(t + n, sizeof t - n, "%04d-%02d-%02d %s\n", evts[i].a, evts[i].m, evts[i].j, evts[i].texte);
    vfs_write(FICHIER, t, n);
    wm_dirty();
}

uint32_t agenda_jours(int an, int mois) {
    static uint32_t lu;
    if (ticks - lu > 100 || !lu) { lire(); lu = ticks ? ticks : 1; }
    uint32_t bits = 0;
    for (int i = 0; i < nevts; i++) if (evts[i].a == an && evts[i].m == mois) bits |= 1u << (evts[i].j - 1);
    return bits;
}

const char *agenda_premier(int an, int mois, int jour) {
    lire();
    for (int i = 0; i < nevts; i++) if (evts[i].a == an && evts[i].m == mois && evts[i].j == jour) return evts[i].texte;
    return 0;
}

/* ================================================================ fenêtre */
typedef struct { int an, mois, jour; char saisie[76]; int n, survol; } agenda_t;
static window_t *fenetre;
static const char *MOIS[] = { "Janvier", "Février", "Mars", "Avril", "Mai", "Juin", "Juillet", "Août",
                              "Septembre", "Octobre", "Novembre", "Décembre" };

static int jour_semaine(int a, int m, int j) {          /* 0 = lundi */
    static const int t[] = { 0, 3, 2, 5, 0, 3, 5, 1, 4, 6, 2, 4 };
    if (m < 3) a--;
    return ((a + a / 4 - a / 100 + a / 400 + t[m - 1] + j) % 7 + 6) % 7;
}
static int longueur(int a, int m) {
    static const int n[] = { 31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31 };
    return n[m - 1] + (m == 2 && a % 4 == 0 && (a % 100 || a % 400 == 0));
}
static int largeur_mois(rect_t c) { return c.w * 55 / 100; }
static rect_t fleche(rect_t c, int i) { return (rect_t){ largeur_mois(c) - 76 + i * 36, 12, 32, 28 }; }
static rect_t case_jour(rect_t c, const agenda_t *g, int j) {
    int cl = (largeur_mois(c) - 20) / 7, k = jour_semaine(g->an, g->mois, 1) + j - 1;
    int h = (c.h - 100) / 6; if (h > 46) h = 46;
    return (rect_t){ 10 + (k % 7) * cl, 74 + (k / 7) * h, cl - 2, h - 2 };
}

static void peindre(window_t *w, surface_t *s, rect_t c) {
    agenda_t *g = w->data;
    const theme_t *T = theme_ui();
    fill_round(s, c.x, c.y, c.w, c.h, 10, T->fond);
    int lm = largeur_mois(c);
    char t[64];
    snprintf(t, sizeof t, "%s %d", MOIS[g->mois - 1], g->an);
    draw_text(s, font_big, c.x + 14, c.y + 10, t, T->texte);
    for (int i = 0; i < 2; i++) {
        rect_t f = fleche(c, i); f.x += c.x; f.y += c.y;
        fill_round(s, f.x, f.y, f.w, f.h, 8, g->survol == i + 100 ? accent() : T->carte);
        draw_text_center(s, font_bold, f, i ? ">" : "<", g->survol == i + 100 ? RGB(255, 255, 255) : T->texte);
    }
    static const char *jn[] = { "lun", "mar", "mer", "jeu", "ven", "sam", "dim" };
    int cl = (lm - 20) / 7;
    for (int i = 0; i < 7; i++) draw_text_center(s, font_ui, (rect_t){ c.x + 10 + i * cl, c.y + 50, cl, 20 }, jn[i], T->doux);
    uint32_t marques = agenda_jours(g->an, g->mois);
    int an, mo, jo;
    wm_aujourdhui(&an, &mo, &jo);
    for (int j = 1; j <= longueur(g->an, g->mois); j++) {
        rect_t r = case_jour(c, g, j); r.x += c.x; r.y += c.y;
        bool choisi = j == g->jour, auj = j == jo && g->mois == mo && g->an == an;
        fill_round(s, r.x, r.y, r.w, r.h, 9, choisi ? accent() : g->survol == j ? T->solide : T->carte);
        if (auj && !choisi) stroke_round(s, r.x, r.y, r.w, r.h, 9, accent());
        snprintf(t, sizeof t, "%d", j);
        draw_text_center(s, font_ui, (rect_t){ r.x, r.y, r.w, r.h - 6 }, t, choisi ? RGB(255, 255, 255) : T->texte);
        if (marques & (1u << (j - 1))) fill_circle(s, r.x + r.w / 2, r.y + r.h - 7, 3, choisi ? RGB(255, 255, 255) : accent());
    }

    int x = c.x + lm + 6, l = c.w - lm - 16;
    fill_round(s, x, c.y + 10, l, c.h - 20, 12, T->panneau);
    snprintf(t, sizeof t, "%d %s", g->jour, MOIS[g->mois - 1]);
    draw_text(s, font_h2, x + 12, c.y + 20, t, T->texte);
    lire();
    int y = c.y + 56, nb = 0;
    for (int i = 0; i < nevts && y + 34 <= c.y + c.h - 64; i++) {
        if (evts[i].a != g->an || evts[i].m != g->mois || evts[i].j != g->jour) continue;
        fill_round(s, x + 8, y, l - 16, 32, 9, T->carte);
        fill_round(s, x + 14, y + 7, 4, 18, 2, accent());
        surface_t k = *s; set_clip(&k, (rect_t){ x + 24, y, l - 62, 32 });
        draw_text(&k, font_ui, x + 24, y + (32 - font_ui->height) / 2, evts[i].texte, T->texte);
        draw_line(s, x + l - 30, y + 11, x + l - 20, y + 21, T->doux);
        draw_line(s, x + l - 30, y + 21, x + l - 20, y + 11, T->doux);
        y += 38; nb++;
    }
    if (!nb) draw_text(s, font_ui, x + 12, y + 4, "Rien de prévu.", T->doux);
    rect_t champ = { x + 8, c.y + c.h - 54, l - 16, 34 };
    fill_round(s, champ.x, champ.y, champ.w, champ.h, 10, T->solide);
    stroke_round(s, champ.x, champ.y, champ.w, champ.h, 10, g->n ? accent() : T->ligne);
    surface_t k = *s; set_clip(&k, (rect_t){ champ.x + 4, champ.y, champ.w - 8, champ.h });
    const char *v = g->saisie;
    while (*v && text_width(font_ui, v) > champ.w - 28) v++;
    if (g->n) {
        draw_text(&k, font_ui, champ.x + 10, champ.y + (34 - font_ui->height) / 2, v, T->texte);
        fill_rect(&k, champ.x + 11 + text_width(font_ui, v), champ.y + 8, 2, 18, accent());
    } else draw_text(&k, font_ui, champ.x + 10, champ.y + (34 - font_ui->height) / 2, "Écrire puis Entrée pour ajouter", T->doux);
}

static void changer_mois(agenda_t *g, int sens) {
    g->mois += sens;
    if (g->mois < 1) { g->mois = 12; g->an--; }
    if (g->mois > 12) { g->mois = 1; g->an++; }
    if (g->jour > longueur(g->an, g->mois)) g->jour = longueur(g->an, g->mois);
}

static int sous(window_t *w, int x, int y) {
    agenda_t *g = w->data;
    rect_t c = wm_client(w);
    for (int i = 0; i < 2; i++) if (dans(fleche(c, i), x, y)) return 100 + i;
    for (int j = 1; j <= longueur(g->an, g->mois); j++) if (dans(case_jour(c, g, j), x, y)) return j;
    return 0;
}

static void souris(window_t *w, int ev, int x, int y) {
    if (ev != EV_DOWN && ev != EV_DBLCLICK) return;
    agenda_t *g = w->data;
    rect_t c = wm_client(w);
    int n = sous(w, x, y);
    wm_dirty();
    if (n >= 100) { changer_mois(g, n == 101 ? 1 : -1); return; }
    if (n) { g->jour = n; return; }
    int lm = largeur_mois(c), l = c.w - lm - 16;
    if (x < lm + 6 + l - 40 || x >= lm + 6 + l - 8) return;          /* la croix d'un événement */
    lire();
    int yy = 56;
    for (int i = 0; i < nevts; i++) {
        if (evts[i].a != g->an || evts[i].m != g->mois || evts[i].j != g->jour) continue;
        if (y >= yy && y < yy + 32 && yy + 34 <= c.h - 64) {
            memmove(&evts[i], &evts[i + 1], (nevts - i - 1) * sizeof(evt_t));
            nevts--;
            ecrire();
            return;
        }
        yy += 38;
    }
}

static bool survol(window_t *w, int x, int y) {
    agenda_t *g = w->data;
    int n = sous(w, x, y);
    if (n == g->survol) return false;
    g->survol = n;
    return true;
}

static void touche(window_t *w, int k) {
    agenda_t *g = w->data;
    if (k == KEY_LEFT && !g->n) { if (g->jour > 1) g->jour--; }
    else if (k == KEY_RIGHT && !g->n) { if (g->jour < longueur(g->an, g->mois)) g->jour++; }
    else if (k == KEY_UP) changer_mois(g, -1);
    else if (k == KEY_DOWN) changer_mois(g, 1);
    else if (k == '\n') {
        lire();
        if (g->n && nevts < MAXI) {
            evts[nevts] = (evt_t){ g->an, g->mois, g->jour, { 0 } };
            strncpy(evts[nevts].texte, g->saisie, sizeof evts[0].texte - 1);
            nevts++;
            ecrire();
            g->n = 0; g->saisie[0] = 0;
        } else if (nevts >= MAXI) wm_notify("L'agenda est plein.");
    } else if (k == 27) { g->n = 0; g->saisie[0] = 0; }
    else if (k == '\b') { while (g->n > 0 && ((uint8_t)g->saisie[g->n - 1] & 0xC0) == 0x80) g->n--; if (g->n) g->n--; g->saisie[g->n] = 0; }
    else if (k >= 32 && k < 256 && g->n < (int)sizeof g->saisie - 3) {
        if (k < 0x80) g->saisie[g->n++] = k;
        else { g->saisie[g->n++] = 0xC0 | (k >> 6); g->saisie[g->n++] = 0x80 | (k & 0x3F); }
        g->saisie[g->n] = 0;
    }
}

static void fermeture(window_t *w) { kfree(w->data); w->data = 0; fenetre = 0; }

window_t *app_agenda(void) {
    if (fenetre && wm_alive(fenetre)) { wm_focus(fenetre); return fenetre; }
    window_t *w = wm_open("Agenda", ICON_AGENDA, 680, 440);
    agenda_t *g = kcalloc(sizeof *g);
    wm_aujourdhui(&g->an, &g->mois, &g->jour);
    w->data = g;
    w->paint = peindre; w->mouse = souris; w->hover = survol; w->key = touche; w->on_close = fermeture;
    fenetre = w;
    return w;
}
