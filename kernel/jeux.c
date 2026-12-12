/* BTOS — « Jeux » : quatre petits jeux dans une fenêtre.
 * Mines (déminer une grille), Serpent, Fusion (additionner des tuiles) et Briques (casser un mur). */
#include "systeme.h"
#include "wm.h"
#include "vfs.h"

#define RECORDS "/Reglages/jeux.txt"

enum { J_ACCUEIL, J_MINES, J_SERPENT, J_FUSION, J_BRIQUES };
#define MC 10                  /* Mines : côté de la grille */
#define NB_MINES 14
#define SL 22                  /* Serpent : largeur et hauteur en cases */
#define SH 16
#define BC 9                   /* Briques : colonnes et rangées */
#define BR 5

typedef struct {
    int jeu, survol;
    int record[5];
    /* Mines */
    uint8_t mine[MC * MC], vue[MC * MC], drapeau[MC * MC];
    bool posees, fini, gagne;
    uint32_t depart; int duree;
    /* Serpent */
    int16_t corps[SL * SH]; int longueur, dir, prochaine, pomme;
    /* Fusion */
    int t[16], score;
    /* Briques (positions en 1/16 de point, terrain de 360 x 320) */
    int bx, by, vx, vy, raquette, vies, restantes;
    uint8_t brique[BR * BC];
    bool lancee;
    uint32_t pas;
} jeux_t;

static window_t *fenetre;
static uint32_t graine = 2463534242u;
static int hasard(int n) {
    graine ^= graine << 13; graine ^= graine >> 17; graine ^= graine << 5;
    return graine % n;
}
static bool dans(rect_t r, int x, int y) { return x >= r.x && y >= r.y && x < r.x + r.w && y < r.y + r.h; }
static rect_t retour(void) { return (rect_t){ 10, 8, 90, 30 }; }
static rect_t recommencer(rect_t c) { return (rect_t){ c.w - 110, 8, 100, 30 }; }
static rect_t terrain(rect_t c, int l, int h) { return (rect_t){ (c.w - l) / 2, 48 + (c.h - 48 - h) / 2, l, h }; }
static rect_t carte_jeu(rect_t c, int i) {
    int l = (c.w - 60) / 2, h = (c.h - 100) / 2;
    return (rect_t){ 20 + (i % 2) * (l + 20), 70 + (i / 2) * (h + 16), l, h };
}

/* ---------------------------------------------------------------- Mines */
static int voisines(const jeux_t *g, int i) {
    int n = 0, x = i % MC, y = i / MC;
    for (int dy = -1; dy <= 1; dy++) for (int dx = -1; dx <= 1; dx++) {
        int u = x + dx, v = y + dy;
        if (u >= 0 && u < MC && v >= 0 && v < MC) n += g->mine[v * MC + u];
    }
    return n;
}
static void reveler(jeux_t *g, int depart) {
    int pile[MC * MC], n = 0;
    if (g->vue[depart] || g->drapeau[depart]) return;
    g->vue[depart] = 1; pile[n++] = depart;
    while (n) {
        int i = pile[--n];
        if (g->mine[i] || voisines(g, i)) continue;
        int x = i % MC, y = i / MC;
        for (int dy = -1; dy <= 1; dy++) for (int dx = -1; dx <= 1; dx++) {
            int u = x + dx, v = y + dy, k = v * MC + u;
            if (u < 0 || u >= MC || v < 0 || v >= MC || g->vue[k] || g->drapeau[k]) continue;
            g->vue[k] = 1; pile[n++] = k;
        }
    }
}
static void mines_jouer(jeux_t *g, int i) {
    if (g->fini || g->drapeau[i]) return;
    if (!g->posees) {                                   /* le premier coup est toujours sûr */
        g->posees = true; g->depart = ticks;
        for (int k = 0; k < NB_MINES;) {
            int m = hasard(MC * MC), dx = m % MC - i % MC, dy = m / MC - i / MC;
            if (g->mine[m] || (dx >= -1 && dx <= 1 && dy >= -1 && dy <= 1)) continue;
            g->mine[m] = 1; k++;
        }
    }
    reveler(g, i);
    if (g->mine[i]) { g->fini = true; g->gagne = false; return; }
    int ouvertes = 0;
    for (int k = 0; k < MC * MC; k++) ouvertes += g->vue[k] && !g->mine[k];
    if (ouvertes == MC * MC - NB_MINES) {
        g->fini = g->gagne = true;
        g->duree = (ticks - g->depart) / 100;
        if (!g->record[J_MINES] || g->duree < g->record[J_MINES]) g->record[J_MINES] = g->duree ? g->duree : 1;
    }
}

/* ---------------------------------------------------------------- Serpent */
static void poser_pomme(jeux_t *g) {
    for (;;) {
        g->pomme = hasard(SL * SH);
        int i = 0;
        while (i < g->longueur && g->corps[i] != g->pomme) i++;
        if (i == g->longueur) return;
    }
}
static void serpent_avancer(jeux_t *g) {
    g->dir = g->prochaine;
    int x = g->corps[0] % SL, y = g->corps[0] / SL;
    x += g->dir == 0 ? 1 : g->dir == 2 ? -1 : 0;
    y += g->dir == 1 ? 1 : g->dir == 3 ? -1 : 0;
    int tete = y * SL + x;
    if (x < 0 || y < 0 || x >= SL || y >= SH) { g->fini = true; return; }
    bool mange = tete == g->pomme;
    for (int i = 0; i < g->longueur - (mange ? 0 : 1); i++) if (g->corps[i] == tete) { g->fini = true; return; }
    if (mange && g->longueur < SL * SH - 1) g->longueur++;
    memmove(g->corps + 1, g->corps, (g->longueur - 1) * sizeof g->corps[0]);
    g->corps[0] = tete;
    if (mange) {
        g->score++;
        if (g->score > g->record[J_SERPENT]) g->record[J_SERPENT] = g->score;
        poser_pomme(g);
    }
}

/* ---------------------------------------------------------------- Fusion */
static void fusion_ajouter(jeux_t *g) {
    int libres[16], n = 0;
    for (int i = 0; i < 16; i++) if (!g->t[i]) libres[n++] = i;
    if (n) g->t[libres[hasard(n)]] = hasard(10) ? 2 : 4;
}
static void fusion_pousser(jeux_t *g, int dir) {       /* 0 gauche, 1 droite, 2 haut, 3 bas */
    if (g->fini) return;
    bool bouge = false;
    for (int l = 0; l < 4; l++) {
        int idx[4], v[4] = { 0 }, n = 0;
        for (int k = 0; k < 4; k++) idx[k] = dir == 0 ? l * 4 + k : dir == 1 ? l * 4 + 3 - k : dir == 2 ? k * 4 + l : (3 - k) * 4 + l;
        bool colle = false;
        for (int k = 0; k < 4; k++) {
            int x = g->t[idx[k]];
            if (!x) continue;
            if (n && v[n - 1] == x && !colle) { v[n - 1] = 2 * x; g->score += 2 * x; colle = true; }
            else { v[n++] = x; colle = false; }
        }
        for (int k = 0; k < 4; k++) { if (g->t[idx[k]] != v[k]) bouge = true; g->t[idx[k]] = v[k]; }
    }
    if (!bouge) return;
    fusion_ajouter(g);
    if (g->score > g->record[J_FUSION]) g->record[J_FUSION] = g->score;
    for (int i = 0; i < 16; i++) {
        if (!g->t[i]) return;
        if (i % 4 < 3 && g->t[i] == g->t[i + 1]) return;
        if (i < 12 && g->t[i] == g->t[i + 4]) return;
    }
    g->fini = true;
}

/* ---------------------------------------------------------------- Briques */
#define TL 360
#define TH_ 320
#define RL 62
static void balle_au_depart(jeux_t *g) {
    g->lancee = false;
    g->bx = g->raquette * 16; g->by = (TH_ - 26) * 16;
}
static void briques_pas(jeux_t *g) {
    if (!g->lancee) { g->bx = g->raquette * 16; return; }
    g->bx += g->vx; g->by += g->vy;
    int x = g->bx / 16, y = g->by / 16;
    if (x < 5) { g->bx = 5 * 16; g->vx = -g->vx; }
    if (x > TL - 5) { g->bx = (TL - 5) * 16; g->vx = -g->vx; }
    if (y < 5) { g->by = 5 * 16; g->vy = -g->vy; }
    if (g->vy > 0 && y >= TH_ - 24 && y <= TH_ - 14 && x >= g->raquette - RL / 2 - 4 && x <= g->raquette + RL / 2 + 4) {
        g->vy = -g->vy;
        g->vx = (x - g->raquette) * 3;                  /* l'angle dépend du point de contact */
        if (g->vx > -16 && g->vx < 16) g->vx = x > g->raquette ? 16 : -16;
    }
    if (y > TH_) {
        if (--g->vies <= 0) { g->fini = true; g->gagne = false; }
        balle_au_depart(g);
        return;
    }
    int lb = TL / BC, rang = (y - 34) / 18, col = x / lb;
    if (y >= 34 && rang < BR && col < BC && g->brique[rang * BC + col]) {
        g->brique[rang * BC + col] = 0;
        g->vy = -g->vy;
        g->score += (BR - rang) * 10;
        if (g->score > g->record[J_BRIQUES]) g->record[J_BRIQUES] = g->score;
        if (!--g->restantes) { g->fini = g->gagne = true; }
    }
}

static void records_lire(int *r) {
    vfs_file_t *f = vfs_find(RECORDS);
    if (!f) return;
    const char *p = (const char *)f->data, *fin = p + f->size;
    for (int i = 1; i < 5 && p < fin; i++) {
        int v = 0;
        while (p < fin && *p >= '0' && *p <= '9' && v < 10000000) v = v * 10 + *p++ - '0';
        r[i] = v;
        while (p < fin && *p != '\n') p++;
        p++;
    }
}
static void records_ecrire(const int *r) {
    char t[80];
    int n = snprintf(t, sizeof t, "%d\n%d\n%d\n%d\n", r[1], r[2], r[3], r[4]);
    vfs_file_t *f = vfs_find(RECORDS);
    if (f && f->size == (uint32_t)n && !memcmp(f->data, t, n)) return;   /* rien de neuf */
    vfs_write(RECORDS, t, n);
}

static void nouvelle_partie(jeux_t *g) {
    graine ^= ticks * 2654435761u + 1;
    g->fini = g->gagne = false; g->score = 0;
    memset(g->mine, 0, sizeof g->mine); memset(g->vue, 0, sizeof g->vue); memset(g->drapeau, 0, sizeof g->drapeau);
    g->posees = false; g->duree = 0;
    g->longueur = 4; g->dir = g->prochaine = 0;
    for (int i = 0; i < 4; i++) g->corps[i] = 8 * SL + 6 - i;
    poser_pomme(g);
    memset(g->t, 0, sizeof g->t); fusion_ajouter(g); fusion_ajouter(g);
    g->raquette = TL / 2; g->vies = 3; g->restantes = BR * BC; g->vx = 24; g->vy = -48;
    memset(g->brique, 1, sizeof g->brique);
    balle_au_depart(g);
    g->pas = ticks;
    wm_dirty();
}

/* ---------------------------------------------------------------- dessin */
static const char *NOMS[] = { "Jeux", "Mines", "Serpent", "Fusion", "Briques" };
static const char *AIDES[] = { "", "Clic : découvrir   Clic droit : drapeau", "Une flèche pour partir, puis pour tourner", "Flèches pour pousser les tuiles", "Souris ou flèches, clic pour lancer" };

static void bouton(surface_t *s, rect_t c, rect_t r, const char *t, bool sur) {
    r.x += c.x; r.y += c.y;
    fill_round(s, r.x, r.y, r.w, r.h, 9, sur ? accent() : theme_ui()->carte);
    draw_text_center(s, font_ui, r, t, sur ? RGB(255, 255, 255) : theme_ui()->texte);
}
static void fin_de_partie(surface_t *s, rect_t t, const char *titre) {
    fill_round(s, t.x, t.y, t.w, t.h, 10, RGBA(10, 12, 24, 160));
    draw_text_center(s, font_big, (rect_t){ t.x, t.y + t.h / 2 - 30, t.w, 36 }, titre, RGB(255, 255, 255));
    draw_text_center(s, font_ui, (rect_t){ t.x, t.y + t.h / 2 + 12, t.w, 22 }, "Entrée pour rejouer", RGB(220, 224, 244));
}

static void peindre(window_t *w, surface_t *s, rect_t c) {
    jeux_t *g = w->data;
    const theme_t *T = theme_ui();
    fill_round(s, c.x, c.y, c.w, c.h, 10, T->fond);
    char t[96];
    if (g->jeu == J_ACCUEIL) {
        draw_text(s, font_big, c.x + 20, c.y + 18, "Jeux", T->texte);
        static const char *desc[] = { "Trouve les cases piégées", "Mange sans te mordre", "Additionne jusqu'à 2048", "Casse tout le mur" };
        static const uint32_t couleurs[] = { RGB(70, 90, 200), RGB(30, 150, 100), RGB(214, 122, 16), RGB(190, 60, 130) };
        for (int i = 0; i < 4; i++) {
            rect_t r = carte_jeu(c, i); r.x += c.x; r.y += c.y;
            int monte = g->survol == i + 1 ? 3 : 0;
            fill_round_grad(s, r.x, r.y - monte, r.w, r.h, 16, couleurs[i], blend(couleurs[i], RGB(0, 0, 0), 90));
            draw_text(s, font_big, r.x + 18, r.y + 16 - monte, NOMS[i + 1], RGB(255, 255, 255));
            draw_text(s, font_ui, r.x + 18, r.y + 54 - monte, desc[i], RGB(235, 238, 255));
            if (g->record[i + 1]) {
                snprintf(t, sizeof t, i == 0 ? "Record : %d s" : "Record : %d", g->record[i + 1]);
                draw_text(s, font_ui, r.x + 18, r.y + r.h - 30 - monte, t, RGB(255, 236, 170));
            }
        }
        return;
    }
    bouton(s, c, retour(), "< Jeux", g->survol == 10);
    bouton(s, c, recommencer(c), "Rejouer", g->survol == 11);
    if (g->jeu == J_MINES) {
        int restant = NB_MINES;
        for (int i = 0; i < MC * MC; i++) restant -= g->drapeau[i];
        int sec = g->fini ? g->duree : g->posees ? (int)(ticks - g->depart) / 100 : 0;
        snprintf(t, sizeof t, "Mines : %d     Temps : %d s", restant, sec);
    } else if (g->jeu == J_BRIQUES) snprintf(t, sizeof t, "Score : %d     Vies : %d", g->score, g->vies);
    else snprintf(t, sizeof t, "Score : %d     Record : %d", g->score, g->record[g->jeu]);
    draw_text_center(s, font_bold, (rect_t){ c.x + 100, c.y + 8, c.w - 210, 30 }, t, T->texte);
    draw_text_center(s, font_ui, (rect_t){ c.x, c.y + c.h - 24, c.w, 20 }, AIDES[g->jeu], T->doux);

    if (g->jeu == J_MINES) {
        int k = (c.h - 90) / MC; if (k > 34) k = 34;
        rect_t a = terrain(c, k * MC, k * MC); a.x += c.x; a.y += c.y;
        static const uint32_t col[] = { 0, RGB(40, 110, 230), RGB(30, 140, 80), RGB(220, 60, 60), RGB(120, 60, 190), RGB(180, 100, 20), RGB(20, 140, 150), RGB(60, 60, 60), RGB(120, 120, 120) };
        for (int i = 0; i < MC * MC; i++) {
            rect_t r = { a.x + (i % MC) * k, a.y + (i / MC) * k, k - 2, k - 2 };
            bool montre = g->vue[i] || (g->fini && g->mine[i]);
            fill_round(s, r.x, r.y, r.w, r.h, 5, montre ? (g->mine[i] ? (g->gagne ? RGB(60, 170, 100) : RGB(226, 76, 68)) : T->solide) : accent());
            if (!montre) fill_round(s, r.x + 2, r.y + 2, r.w - 4, r.h / 2 - 2, 4, RGBA(255, 255, 255, 38));
            if (montre && g->mine[i]) fill_circle(s, r.x + r.w / 2, r.y + r.h / 2, r.w / 4, RGB(20, 20, 30));
            else if (montre && voisines(g, i)) {
                char n[2] = { '0' + voisines(g, i), 0 };
                draw_text_center(s, font_bold, r, n, col[voisines(g, i)]);
            } else if (!montre && g->drapeau[i]) {
                fill_rect(s, r.x + r.w / 2 - 1, r.y + 6, 2, r.h - 12, RGB(255, 255, 255));
                for (int j = 0; j < 8; j++) fill_rect(s, r.x + r.w / 2 + 1, r.y + 6 + j, 8 - (j < 4 ? 4 - j : j - 3), 1, RGB(255, 214, 80));
            }
        }
        if (g->fini) fin_de_partie(s, a, g->gagne ? "Gagné !" : "Boum !");
    } else if (g->jeu == J_SERPENT) {
        int k = (c.w - 40) / SL, k2 = (c.h - 90) / SH; if (k2 < k) k = k2;
        rect_t a = terrain(c, k * SL, k * SH); a.x += c.x; a.y += c.y;
        fill_round(s, a.x - 4, a.y - 4, a.w + 8, a.h + 8, 10, T->carte);
        fill_circle(s, a.x + (g->pomme % SL) * k + k / 2, a.y + (g->pomme / SL) * k + k / 2, k / 2 - 2, RGB(232, 70, 70));
        for (int i = g->longueur - 1; i >= 0; i--) {
            uint32_t v = blend(RGB(40, 190, 120), RGB(20, 110, 90), g->longueur > 1 ? i * 255 / (g->longueur - 1) : 0);
            fill_round(s, a.x + (g->corps[i] % SL) * k + 1, a.y + (g->corps[i] / SL) * k + 1, k - 2, k - 2, i ? 5 : 8, v);
        }
        if (g->fini) fin_de_partie(s, a, "Perdu !");
    } else if (g->jeu == J_FUSION) {
        int cote = c.h - 100; if (cote > c.w - 40) cote = c.w - 40; if (cote > 340) cote = 340;
        rect_t a = terrain(c, cote, cote); a.x += c.x; a.y += c.y;
        fill_round(s, a.x, a.y, a.w, a.h, 14, T->carte);
        int k = (cote - 10) / 4;
        static const uint32_t tons[] = { RGB(120, 140, 230), RGB(92, 116, 224), RGB(120, 96, 220), RGB(160, 80, 206), RGB(204, 72, 170),
                                         RGB(226, 76, 120), RGB(230, 100, 80), RGB(230, 134, 44), RGB(222, 164, 20), RGB(120, 170, 60), RGB(22, 148, 112) };
        for (int i = 0; i < 16; i++) {
            rect_t r = { a.x + 10 + (i % 4) * k, a.y + 10 + (i / 4) * k, k - 10, k - 10 };
            int p = 0; for (int v = g->t[i]; v > 2; v >>= 1) p++;
            fill_round(s, r.x, r.y, r.w, r.h, 10, g->t[i] ? tons[p > 10 ? 10 : p] : T->fond);
            if (g->t[i]) { char n[12]; snprintf(n, sizeof n, "%d", g->t[i]); draw_text_center(s, g->t[i] < 10000 ? font_big : font_h2, r, n, RGB(255, 255, 255)); }
        }
        if (g->fini) fin_de_partie(s, a, "Bloqué !");
    } else if (g->jeu == J_BRIQUES) {
        rect_t a = terrain(c, TL, TH_); a.x += c.x; a.y += c.y;
        fill_round(s, a.x, a.y, a.w, a.h, 10, RGB(18, 20, 34));
        int lb = TL / BC;
        static const uint32_t rangs[BR] = { RGB(226, 76, 110), RGB(230, 134, 44), RGB(222, 190, 40), RGB(40, 180, 110), RGB(58, 130, 246) };
        for (int i = 0; i < BR * BC; i++)
            if (g->brique[i]) fill_round(s, a.x + (i % BC) * lb + 2, a.y + 34 + (i / BC) * 18, lb - 4, 14, 4, rangs[i / BC]);
        fill_round(s, a.x + g->raquette - RL / 2, a.y + TH_ - 20, RL, 10, 5, accent());
        fill_circle(s, a.x + g->bx / 16, a.y + g->by / 16, 5, RGB(255, 255, 255));
        if (g->fini) fin_de_partie(s, a, g->gagne ? "Mur détruit !" : "Perdu !");
    }
}

/* ---------------------------------------------------------------- événements */
static void ouvrir_jeu(jeux_t *g, int j) {
    records_ecrire(g->record);
    g->jeu = j;
    nouvelle_partie(g);
    snprintf(fenetre->title, sizeof fenetre->title, "%s", j ? NOMS[j] : "Jeux");
}

static void souris(window_t *w, int ev, int x, int y) {
    jeux_t *g = w->data;
    rect_t c = wm_client(w);
    if (ev != EV_DOWN && ev != EV_DBLCLICK && ev != EV_DROIT) return;
    wm_dirty();
    if (g->jeu == J_ACCUEIL) {
        for (int i = 0; i < 4; i++) if (ev != EV_DROIT && dans(carte_jeu(c, i), x, y)) ouvrir_jeu(g, i + 1);
        return;
    }
    if (ev != EV_DROIT && dans(retour(), x, y)) { ouvrir_jeu(g, J_ACCUEIL); return; }
    if (ev != EV_DROIT && dans(recommencer(c), x, y)) { nouvelle_partie(g); return; }
    if (g->jeu == J_MINES) {
        int k = (c.h - 90) / MC; if (k > 34) k = 34;
        rect_t a = terrain(c, k * MC, k * MC);
        if (!dans(a, x, y)) return;
        if (g->fini) { nouvelle_partie(g); return; }
        int i = (y - a.y) / k * MC + (x - a.x) / k;
        if (ev == EV_DROIT) { if (!g->vue[i]) g->drapeau[i] ^= 1; }
        else mines_jouer(g, i);
    } else if (g->jeu == J_BRIQUES && !g->lancee && !g->fini) g->lancee = true;
}

static bool survol(window_t *w, int x, int y) {
    jeux_t *g = w->data;
    rect_t c = wm_client(w);
    if (g->jeu == J_BRIQUES) {                          /* la raquette suit la souris */
        rect_t a = terrain(c, TL, TH_);
        int r = x - a.x;
        if (r < RL / 2) r = RL / 2;
        if (r > TL - RL / 2) r = TL - RL / 2;
        if (!g->fini) g->raquette = r;
    }
    int n = 0;
    if (g->jeu == J_ACCUEIL) { for (int i = 0; i < 4; i++) if (dans(carte_jeu(c, i), x, y)) n = i + 1; }
    else if (dans(retour(), x, y)) n = 10;
    else if (dans(recommencer(c), x, y)) n = 11;
    bool change = n != g->survol;
    g->survol = n;
    return change || (g->jeu == J_BRIQUES && !g->lancee);
}

static void touche(window_t *w, int k) {
    jeux_t *g = w->data;
    if (g->jeu == J_ACCUEIL) { if (k >= '1' && k <= '4') ouvrir_jeu(g, k - '0'); return; }
    if (k == 27) { ouvrir_jeu(g, J_ACCUEIL); return; }
    if (g->fini) { if (k == '\n' || k == ' ') nouvelle_partie(g); return; }
    if (g->jeu == J_SERPENT) {
        int d = k == KEY_RIGHT ? 0 : k == KEY_DOWN ? 1 : k == KEY_LEFT ? 2 : k == KEY_UP ? 3 : -1;
        if (d >= 0 && (d ^ 2) != g->dir) { g->prochaine = d; g->lancee = true; }
    } else if (g->jeu == J_FUSION) {
        if (k == KEY_LEFT) fusion_pousser(g, 0);
        else if (k == KEY_RIGHT) fusion_pousser(g, 1);
        else if (k == KEY_UP) fusion_pousser(g, 2);
        else if (k == KEY_DOWN) fusion_pousser(g, 3);
    } else if (g->jeu == J_BRIQUES) {
        if (k == KEY_LEFT && g->raquette > RL) g->raquette -= 30;
        else if (k == KEY_RIGHT && g->raquette < TL - RL) g->raquette += 30;
        else if (k == ' ' || k == '\n') g->lancee = true;
    }
}

/* fait avancer le jeu au premier plan ; il se met en pause quand la fenêtre n'est plus active */
static void battement(void) {
    static bool mines_affiche;
    if (!fenetre || !wm_alive(fenetre)) return;
    jeux_t *g = fenetre->data;
    bool actif = wm_focused() == fenetre && !fenetre->minimized;
    if (g->jeu == J_SERPENT) {
        uint32_t lenteur = g->score < 30 ? 16 - g->score / 4 : 9;
        if (actif && g->lancee && !g->fini && ticks - g->pas >= lenteur) { g->pas = ticks; serpent_avancer(g); wm_dirty(); }
    } else if (g->jeu == J_BRIQUES) {
        if (!actif || g->fini) { g->pas = ticks; return; }
        int n = 0;
        while (ticks - g->pas >= 2 && n < 8) { g->pas += 2; briques_pas(g); n++; }     /* vitesse constante */
        if (n == 8) g->pas = ticks;
        if (n && g->lancee) wm_dirty();
    } else if (g->jeu == J_MINES && g->posees && !g->fini && actif) {
        mines_affiche = !mines_affiche;
        if (ticks - g->pas >= 100) { g->pas = ticks; wm_dirty(); }
    }
}

static void fermeture(window_t *w) { records_ecrire(((jeux_t *)w->data)->record); kfree(w->data); w->data = 0; fenetre = 0; }

window_t *app_jeux(void) {
    static bool inactif;
    if (fenetre && wm_alive(fenetre)) { wm_focus(fenetre); return fenetre; }
    if (!inactif) { inactif = true; wm_add_idle(battement); }
    window_t *w = wm_open("Jeux", ICON_JEUX, 520, 500);
    w->data = kcalloc(sizeof(jeux_t));
    records_lire(((jeux_t *)w->data)->record);
    w->paint = peindre; w->mouse = souris; w->hover = survol; w->key = touche; w->on_close = fermeture;
    fenetre = w;
    return w;
}
