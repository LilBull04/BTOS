/* BTOS — application « Réglages » : catégories à gauche, options à droite.
 * Tout ce qui est affiché agit réellement ; rien n'est simulé. */
#include "systeme.h"
#include "wm.h"
#include "net.h"
#include "son.h"
#include "vfs.h"
#include "reglages.h"

enum { C_APPARENCE, C_FOND, C_DOCK, C_ECRAN, C_SON, C_CLAVIER, C_HEURE, C_RESEAU, C_APROPOS, C_SECURITE, NB_CAT };
static const struct { const char *nom; uint32_t couleur; } CAT[NB_CAT] = {
    { "Apparence",     RGB(58, 112, 246) }, { "Fond d'écran",   RGB(30, 170, 200) }, { "Bureau et Dock", RGB(90, 96, 120) },
    { "Affichage",     RGB(150, 84, 220) }, { "Son",            RGB(226, 76, 110) }, { "Clavier",        RGB(120, 124, 140) },
    { "Date et heure", RGB(214, 122, 16) }, { "Réseau",         RGB(22, 148, 112) }, { "À propos",       RGB(70, 80, 160) },
    { "Sécurité",      RGB(180, 60, 60) },
};

enum { A_RIEN, A_CAT, A_SOMBRE, A_CLAIR, A_ACCENT, A_BASCULE, A_FOND, A_DOCK, A_MODE, A_LUMIERE, A_VOLUME, A_AZERTY, A_FUSEAU, A_VEILLE, A_CHAMP, A_POSER, A_RETIRER, A_VERROU, A_ORIGINE };
typedef struct { rect_t r; int action, arg; bool *b; } zone_t;
#define MAX_ZONES 64
typedef struct {
    int cat, defil, haut;
    zone_t z[MAX_ZONES]; int nz;
    int survol;
    rect_t glissiere; int glisse;          /* A_LUMIERE ou A_VOLUME en cours de glissement */
    surface_t *vignettes[NB_FONDS];
    char champ[2][32]; int ncar[2], actif;       /* code : ancien, nouveau */
    char message[80];
} reg_t;
static window_t *fenetre;

static bool dans(rect_t r, int x, int y) { return x >= r.x && y >= r.y && x < r.x + r.w && y < r.y + r.h; }
static void zone(reg_t *g, rect_t r, int action, int arg, bool *b) {
    if (g->nz < MAX_ZONES) g->z[g->nz++] = (zone_t){ r, action, arg, b };
}

/* ---------- petits éléments ---------- */
static void carte(surface_t *s, rect_t r) { fill_round(s, r.x, r.y, r.w, r.h, 12, theme_ui()->carte); }
static void interrupteur(surface_t *s, int x, int y, bool oui) {
    fill_round(s, x, y, 40, 22, 11, oui ? accent() : RGB(160, 165, 188));
    fill_circle(s, x + (oui ? 29 : 11), y + 11, 8, RGB(255, 255, 255));
}
static void texte(surface_t *s, int x, int y, const char *t, uint32_t c) { draw_text(s, font_ui, x, y, t, c); }

/* ligne « libellé ........ interrupteur » */
static int ligne_bascule(reg_t *g, surface_t *s, int x, int y, int l, const char *nom, const char *detail, bool *b) {
    rect_t r = { x, y, l, detail ? 54 : 42 };
    carte(s, r);
    texte(s, x + 14, y + (detail ? 9 : (42 - font_ui->height) / 2), nom, theme_ui()->texte);
    if (detail) texte(s, x + 14, y + 30, detail, theme_ui()->doux);
    interrupteur(s, x + l - 54, y + (r.h - 22) / 2, *b);
    zone(g, r, A_BASCULE, 0, b);
    return r.h + 8;
}

static void choix_pastille(reg_t *g, surface_t *s, rect_t r, const char *nom, bool choisi, int action, int arg) {
    fill_round(s, r.x, r.y, r.w, r.h, 9, choisi ? accent() : theme_ui()->fond);
    draw_text_center(s, font_ui, r, nom, choisi ? RGB(255, 255, 255) : theme_ui()->texte);
    zone(g, r, action, arg, 0);
}

static int glissiere(reg_t *g, surface_t *s, int x, int y, int l, const char *nom, int pourcent, int action) {
    rect_t r = { x, y, l, 60 };
    carte(s, r);
    texte(s, x + 14, y + 8, nom, theme_ui()->texte);
    char v[12]; snprintf(v, sizeof v, "%d %%", pourcent);
    texte(s, x + l - 14 - text_width(font_ui, v), y + 8, v, theme_ui()->doux);
    rect_t b = { x + 14, y + 38, l - 28, 6 };
    fill_round(s, b.x, b.y, b.w, 6, 3, theme_ui()->fond);
    int plein = b.w * pourcent / 100;
    if (plein > 2) fill_round(s, b.x, b.y, plein, 6, 3, accent());
    fill_circle(s, b.x + plein, b.y + 3, 9, RGB(255, 255, 255));
    stroke_round(s, b.x + plein - 9, b.y - 6, 18, 18, 9, RGBA(0, 0, 0, 70));
    zone(g, (rect_t){ b.x - 8, y + 28, b.w + 16, 30 }, action, 0, 0);
    if (g->glisse == action) g->glissiere = b;
    return 68;
}

static int info(surface_t *s, int x, int y, int l, const char *nom, const char *val) {
    carte(s, (rect_t){ x, y, l, 40 });
    texte(s, x + 14, y + 12, nom, theme_ui()->texte);
    int lv = text_width(font_ui, val);
    texte(s, x + l - 14 - lv, y + 12, val, theme_ui()->doux);
    return 46;
}

/* aperçu d'une petite fenêtre claire ou sombre */
static void apercu(surface_t *s, rect_t r, bool sombre) {
    fill_round(s, r.x, r.y, r.w, r.h, 10, sombre ? RGB(30, 32, 45) : RGB(236, 238, 246));
    fill_round(s, r.x + 14, r.y + 14, r.w - 28, r.h - 20, 8, sombre ? RGB(43, 46, 63) : RGB(255, 255, 255));
    for (int i = 0; i < 3; i++) fill_circle(s, r.x + 24 + i * 9, r.y + 23, 3, i == 0 ? RGB(232, 90, 90) : i == 1 ? RGB(240, 190, 60) : RGB(80, 190, 100));
    fill_round(s, r.x + 24, r.y + 36, r.w - 60, 6, 3, sombre ? RGB(150, 156, 190) : RGB(120, 126, 150));
    fill_round(s, r.x + 24, r.y + 50, r.w - 80, 6, 3, accent());
}

static const struct { int v; const char *nom; } FUSEAUX[] = {
    { -8, "Los Angeles" }, { -5, "New York" }, { -3, "Brasilia" }, { 0, "Londres" }, { 1, "Paris" }, { 2, "Athènes" },
    { 3, "Moscou" }, { 4, "Dubaï" }, { 8, "Pékin" }, { 9, "Tokyo" }, { 11, "Nouméa" }, { -10, "Tahiti" },
};

static int champ_code(reg_t *g, surface_t *s, int x, int y, int l, int i, const char *nom);

/* ---------- les pages ---------- */
static int page(reg_t *g, surface_t *s, int x, int y0, int l) {
    const theme_t *T = theme_ui();
    int y = y0;
    draw_text(s, font_big, x, y, CAT[g->cat].nom, T->texte);
    y += 46;
    switch (g->cat) {
    case C_APPARENCE: {
        rect_t r = { x, y, l, 150 };
        carte(s, r);
        texte(s, x + 14, y + 10, "Thème", T->texte);
        int lv = (l - 44) / 2 > 170 ? 170 : (l - 44) / 2;
        for (int i = 0; i < 2; i++) {
            rect_t v = { x + 14 + i * (lv + 16), y + 34, lv, 82 };
            apercu(s, v, i);
            if (P.sombre == (i == 1)) { stroke_round(s, v.x - 3, v.y - 3, v.w + 6, v.h + 6, 12, accent()); stroke_round(s, v.x - 2, v.y - 2, v.w + 4, v.h + 4, 11, accent()); }
            draw_text_center(s, font_ui, (rect_t){ v.x, v.y + 88, v.w, 20 }, i ? "Sombre" : "Clair", T->texte);
            zone(g, v, i ? A_SOMBRE : A_CLAIR, 0, 0);
        }
        y += 158;
        carte(s, (rect_t){ x, y, l, 82 });
        texte(s, x + 14, y + 10, "Couleur d'accentuation", T->texte);
        texte(s, x + l - 14 - text_width(font_ui, NOMS_ACCENTS[P.accent]), y + 10, NOMS_ACCENTS[P.accent], T->doux);
        for (int i = 0; i < NB_ACCENTS; i++) {
            rect_t p = { x + 14 + i * 40, y + 40, 28, 28 };
            fill_round(s, p.x, p.y, 28, 28, 14, ACCENTS[i]);
            if (i == P.accent) fill_circle(s, p.x + 14, p.y + 14, 5, RGB(255, 255, 255));
            zone(g, p, A_ACCENT, i, 0);
        }
        y += 90;
        y += ligne_bascule(g, s, x, y, l, "Thème automatique", "Sombre de 19 h à 7 h", &P.auto_theme);
        y += ligne_bascule(g, s, x, y, l, "Effet de verre", "Le couper rend BTOS plus rapide", &P.transparence);
        y += ligne_bascule(g, s, x, y, l, "Ne pas déranger", "Les notifications restent dans le calendrier", &P.silence);
        break;
    }
    case C_FOND: {
        int col = l >= 420 ? 3 : 2, lv = (l - (col - 1) * 12) / col, hv = lv * 5 / 8;
        static const char *noms[NB_FONDS] = { "Violet", "Océan", "Forêt", "Coucher", "Nuit", "Aurore", "Dunes", "Vagues", "Monts", "Graphite" };
        for (int i = 0; i < NB_FONDS; i++) {
            rect_t v = { x + (i % col) * (lv + 12), y + (i / col) * (hv + 30), lv, hv };
            surface_t **m = &g->vignettes[i];
            if (*m && ((*m)->w != lv || (*m)->h != hv)) { surface_free(*m); *m = 0; }
            if (!*m && v.y < s->clip.y + s->clip.h && v.y + v.h > s->clip.y) {
                *m = surface_new(lv, hv);
                if (*m) fond_dessiner(*m, i);
            }
            if (*m) {
                for (int j = 0; j < hv; j++) {
                    int bord = j < 8 ? 8 - j : j >= hv - 8 ? j - (hv - 9) : 0;       /* coins adoucis */
                    for (int k = bord / 2; k < lv - bord / 2; k++) fill_rect(s, v.x + k, v.y + j, 1, 1, (*m)->px[j * lv + k]);
                }
            }
            if (i == P.fond) { stroke_round(s, v.x - 3, v.y - 3, v.w + 6, v.h + 6, 10, accent()); stroke_round(s, v.x - 2, v.y - 2, v.w + 4, v.h + 4, 9, accent()); }
            draw_text_center(s, font_ui, (rect_t){ v.x, v.y + hv + 4, lv, 20 }, noms[i], T->texte);
            zone(g, v, A_FOND, i, 0);
        }
        y += ((NB_FONDS + col - 1) / col) * (hv + 30);
        break;
    }
    case C_DOCK: {
        carte(s, (rect_t){ x, y, l, 76 });
        texte(s, x + 14, y + 10, "Taille du Dock (clic droit sur une icône pour la garder ou la retirer)", T->texte);
        static const char *t[3] = { "Petit", "Moyen", "Grand" };
        for (int i = 0; i < 3; i++) choix_pastille(g, s, (rect_t){ x + 14 + i * 96, y + 36, 88, 30 }, t[i], P.dock == i, A_DOCK, i);
        y += 84;
        y += ligne_bascule(g, s, x, y, l, "Agrandissement au survol", 0, &P.loupe);
        y += ligne_bascule(g, s, x, y, l, "Masquer automatiquement", "Il revient quand le pointeur touche le bas", &P.masquer);
        y += ligne_bascule(g, s, x, y, l, "Agrandir en plein écran", "Le Dock et la pastille laissent toute la place", &P.plein_ecran);
        y += ligne_bascule(g, s, x, y, l, "Animations", "Ouverture, fermeture et Dock", &P.animations);
        y += ligne_bascule(g, s, x, y, l, "Aligner les fenêtres sur les bords", "Glisser contre un bord ou Ctrl + flèches", &P.aimant);
        y += ligne_bascule(g, s, x, y, l, "Icônes sur le bureau", 0, &P.icones);
        y += ligne_bascule(g, s, x, y, l, "Widgets sur le bureau", "Horloge, agenda et mémoire", &P.widgets);
        break;
    }
    case C_ECRAN: {
        y += glissiere(g, s, x, y, l, "Luminosité", P.luminosite, A_LUMIERE);
        y += ligne_bascule(g, s, x, y, l, "Mode nuit", "Moins de lumière bleue le soir", &P.nuit);
        y += ligne_bascule(g, s, x, y, l, "Mode nuit automatique", "De 21 h à 7 h", &P.auto_nuit);
        int n = 0; while (screen_modes[n][0]) n++;
        int col = l >= 460 ? 4 : 3, lb = (l - 28 - (col - 1) * 8) / col;
        carte(s, (rect_t){ x, y, l, 40 + ((n + col - 1) / col) * 38 });
        texte(s, x + 14, y + 10, "Résolution", T->texte);
        for (int i = 0; i < n; i++) {
            char m[20]; snprintf(m, sizeof m, "%d x %d", screen_modes[i][0], screen_modes[i][1]);
            choix_pastille(g, s, (rect_t){ x + 14 + (i % col) * (lb + 8), y + 36 + (i / col) * 38, lb, 30 }, m,
                           screen.w == screen_modes[i][0] && screen.h == screen_modes[i][1], A_MODE, i);
        }
        y += 48 + ((n + col - 1) / col) * 38;
        y += ligne_bascule(g, s, x, y, l, "Écran de veille", "Après 3 minutes, sauf devant un site ou une vidéo", &P.economiseur);
        carte(s, (rect_t){ x, y, l, 76 });
        texte(s, x + 14, y + 10, "Verrouiller l'écran après", T->texte);
        static const struct { int m; const char *nom; } V[4] = { { 0, "Jamais" }, { 2, "2 min" }, { 5, "5 min" }, { 15, "15 min" } };
        for (int i = 0; i < 4; i++)
            choix_pastille(g, s, (rect_t){ x + 14 + i * 90, y + 36, 82, 30 }, V[i].nom, P.veille == V[i].m, A_VEILLE, V[i].m);
        y += 84;
        break;
    }
    case C_SON:
        if (snd_present()) y += glissiere(g, s, x, y, l, "Volume de sortie", snd_volume(), A_VOLUME);
        else y += info(s, x, y, l, "Sortie", "aucune carte son détectée");
        break;
    case C_CLAVIER: {
        carte(s, (rect_t){ x, y, l, 76 });
        texte(s, x + 14, y + 10, "Disposition", T->texte);
        choix_pastille(g, s, (rect_t){ x + 14, y + 36, 120, 30 }, "AZERTY", P.azerty, A_AZERTY, 1);
        choix_pastille(g, s, (rect_t){ x + 142, y + 36, 120, 30 }, "QWERTY", !P.azerty, A_AZERTY, 0);
        y += 88;
        draw_text(s, font_bold, x, y, "Raccourcis", T->texte);
        y += 26;
        static const char *r[][2] = {
            { "Ouvrir le menu", "touche Windows" }, { "Vue d'ensemble", "Alt + Espace ou coin haut gauche" }, { "Rechercher", "Ctrl + Espace" }, { "Changer de fenêtre", "Alt + Tab" },
            { "Placer la fenêtre", "Ctrl + flèches" }, { "Fermer la fenêtre", "Ctrl + Q" }, { "Palette de BTNav", "Ctrl + K" },
            { "Nouvel onglet / fermer", "Ctrl + T / Ctrl + W" },
        };
        for (int i = 0; i < 8; i++) y += info(s, x, y, l, r[i][0], r[i][1]);
        break;
    }
    case C_HEURE: {
        char d[64]; wm_date_longue(d, sizeof d);
        y += info(s, x, y, l, "Maintenant", d);
        y += ligne_bascule(g, s, x, y, l, "Affichage sur 24 heures", 0, &P.h24);
        int col = l >= 420 ? 3 : 2, lb = (l - 28 - (col - 1) * 8) / col, n = 12;
        carte(s, (rect_t){ x, y, l, 44 + ((n + col - 1) / col) * 38 });
        texte(s, x + 14, y + 10, "Fuseau horaire (sans heure d'été)", T->texte);
        for (int i = 0; i < n; i++)
            choix_pastille(g, s, (rect_t){ x + 14 + (i % col) * (lb + 8), y + 38 + (i / col) * 38, lb, 30 }, FUSEAUX[i].nom,
                           P.fuseau == FUSEAUX[i].v, A_FUSEAU, FUSEAUX[i].v);
        y += 52 + ((n + col - 1) / col) * 38;
        break;
    }
    case C_RESEAU: {
        char ip[20] = "hors ligne";
        if (net.configured) ip_str(net.ip, ip);
        y += info(s, x, y, l, "Carte réseau", net.up ? net.card : "aucune");
        y += info(s, x, y, l, "Adresse IP", ip);
        y += ligne_bascule(g, s, x, y, l, "Mode avion", "Coupe le réseau", &net.avion);
        break;
    }
    case C_SECURITE: {
        y += info(s, x, y, l, "Écran verrouillé", P.code[0] ? "protégé par un code" : "sans code");
        if (P.code[0]) y += champ_code(g, s, x, y, l, 0, "Code actuel");
        y += champ_code(g, s, x, y, l, 1, P.code[0] ? "Nouveau code" : "Choisir un code (4 caractères au moins)");
        choix_pastille(g, s, (rect_t){ x, y, 150, 32 }, "Enregistrer", true, A_POSER, 0);
        if (P.code[0]) choix_pastille(g, s, (rect_t){ x + 158, y, 120, 32 }, "Retirer", false, A_RETIRER, 0);
        choix_pastille(g, s, (rect_t){ x + l - 160, y, 160, 32 }, "Verrouiller", false, A_VERROU, 0);
        y += 42;
        draw_text(s, font_ui, x, y, g->message, T->texte);
        y += 26;
        draw_text(s, font_ui, x, y, "Ce code bloque l'écran, il ne chiffre pas le disque.", T->doux);
        y += 24;
        break;
    }
    case C_APROPOS: {
        rect_t r = { x, y, l, 120 };
        carte(s, r);
        draw_icon(s, ICON_PRISM, x + 20, y + 24, 72);
        draw_text(s, font_big, x + 112, y + 28, "BTOS", T->texte);
        char v[64]; snprintf(v, sizeof v, "Version %s", VERSION);
        texte(s, x + 112, y + 66, v, T->doux);
        y += 128;
        char t[64];
        snprintf(t, sizeof t, "%u Mo utilisés sur %u Mo", (unsigned)(heap_used() >> 20), (unsigned)(heap_total() >> 20));
        y += info(s, x, y, l, "Mémoire", t);
        snprintf(t, sizeof t, "%d x %d", screen.w, screen.h);
        y += info(s, x, y, l, "Écran", t);
        snprintf(t, sizeof t, "%d fichiers et dossiers", vfs_count());
        y += info(s, x, y, l, "Stockage", t);
        unsigned sec = ticks / 100;
        snprintf(t, sizeof t, "%u h %02u min", sec / 3600, sec / 60 % 60);
        y += info(s, x, y, l, "Allumé depuis", t);
        choix_pastille(g, s, (rect_t){ x, y + 4, 240, 32 }, "Réinitialiser les réglages", false, A_ORIGINE, 0);
        y += 44;
        break;
    }
    }
    return y - y0 + 16;
}

static int champ_code(reg_t *g, surface_t *s, int x, int y, int l, int i, const char *nom) {
    const theme_t *T = theme_ui();
    carte(s, (rect_t){ x, y, l, 68 });
    texte(s, x + 14, y + 8, nom, T->texte);
    rect_t c = { x + 14, y + 32, l - 28, 28 };
    fill_round(s, c.x, c.y, c.w, c.h, 8, T->fond);
    if (g->actif == i) stroke_round(s, c.x, c.y, c.w, c.h, 8, accent());
    for (int k = 0; k < g->ncar[i] && k < 24; k++) fill_circle(s, c.x + 14 + k * 11, c.y + 14, 4, T->texte);
    zone(g, c, A_CHAMP, i, 0);
    return 76;
}

static void poser_code(reg_t *g, bool retirer) {
    g->champ[0][g->ncar[0]] = 0; g->champ[1][g->ncar[1]] = 0;
    if (P.code[0] && !code_bon(g->champ[0])) strcpy(g->message, "L'ancien code n'est pas le bon.");
    else if (retirer) { code_definir(""); strcpy(g->message, "Code retiré."); }
    else if (g->ncar[1] < 4) strcpy(g->message, "Il faut au moins 4 caractères.");
    else { code_definir(g->champ[1]); strcpy(g->message, "Code enregistré."); }
    memset(g->champ, 0, sizeof g->champ); g->ncar[0] = g->ncar[1] = 0;
}

static void peindre(window_t *w, surface_t *s, rect_t c) {
    reg_t *g = w->data;
    const theme_t *T = theme_ui();
    g->nz = 0;
    fill_round(s, c.x, c.y, c.w, c.h, 10, T->panneau);
    int lc = c.w >= 560 ? 176 : 52;
    for (int i = 0; i < NB_CAT; i++) {
        rect_t r = { c.x + 6, c.y + 8 + i * 36, lc - 12, 32 };
        if (i == g->cat) fill_round(s, r.x, r.y, r.w, r.h, 8, accent());
        else if (g->survol == i + 1) fill_round(s, r.x, r.y, r.w, r.h, 8, T->ligne);
        rect_t p = { r.x + 6, r.y + 6, 20, 20 };
        fill_round(s, p.x, p.y, 20, 20, 6, CAT[i].couleur);
        char l[3] = { CAT[i].nom[0], 0, 0 };
        if ((uint8_t)l[0] >= 0xC0) l[1] = CAT[i].nom[1];
        draw_text_center(s, font_ui, p, l, RGB(255, 255, 255));
        if (lc > 60) draw_text(s, font_ui, r.x + 34, r.y + (r.h - font_ui->height) / 2, CAT[i].nom, i == g->cat ? RGB(255, 255, 255) : T->texte);
        zone(g, r, A_CAT, i, 0);
    }
    fill_round(s, c.x + lc, c.y, c.w - lc, c.h, 10, T->fond);
    surface_t t = *s;
    set_clip(&t, (rect_t){ c.x + lc, c.y + 2, c.w - lc, c.h - 4 });
    int max = g->haut - c.h; if (max < 0) max = 0;
    if (g->defil > max) g->defil = max;
    if (g->defil < 0) g->defil = 0;
    int l = c.w - lc - 36; if (l > 620) l = 620;
    int avant = g->nz;
    g->haut = page(g, &t, c.x + lc + (c.w - lc - l) / 2, c.y + 14 - g->defil, l);
    for (int i = avant; i < g->nz; i++) {                /* ce qui a défilé hors du cadre n'est pas cliquable */
        int m = g->z[i].r.y + g->z[i].r.h / 2;
        if (m < c.y || m > c.y + c.h) g->z[i].action = A_RIEN;
    }
    if (g->haut > c.h) {
        int th = c.h * c.h / g->haut, ty = c.y + 4 + (c.h - 8 - th) * g->defil / (g->haut - c.h);
        fill_round(s, c.x + c.w - 8, ty, 5, th, 2, T->ligne);
    }
}

static void regler(reg_t *g, int action, int x) {
    rect_t b = g->glissiere;
    if (!b.w) return;
    int v = (x - b.x) * 100 / b.w;
    v = v < 0 ? 0 : v > 100 ? 100 : v;
    if (action == A_LUMIERE) P.luminosite = v < 30 ? 30 : v;
    else if (action == A_VOLUME) snd_set_volume(v);
    wm_dirty();
}

static void souris(window_t *w, int ev, int x, int y) {
    reg_t *g = w->data;
    rect_t c = wm_client(w);
    x += c.x; y += c.y;
    if (ev == EV_MOVE) { if (g->glisse) regler(g, g->glisse, x); return; }
    if (ev == EV_UP) { if (g->glisse) { g->glisse = 0; prefs_enregistrer(); } return; }
    for (int i = g->nz - 1; i >= 0; i--) {
        zone_t z = g->z[i];
        if (z.action == A_RIEN || !dans(z.r, x, y)) continue;
        switch (z.action) {
        case A_CAT: g->cat = z.arg; g->defil = 0; break;
        case A_SOMBRE: P.sombre = true; prefs_enregistrer(); break;
        case A_CLAIR: P.sombre = false; prefs_enregistrer(); break;
        case A_ACCENT: P.accent = z.arg; prefs_enregistrer(); break;
        case A_BASCULE: *z.b = !*z.b; prefs_enregistrer(); break;
        case A_FOND: P.fond = z.arg; prefs_enregistrer(); wm_refaire_fond(); break;
        case A_DOCK: P.dock = z.arg; prefs_enregistrer(); break;
        case A_MODE:
            if (!wm_set_resolution(screen_modes[z.arg][0], screen_modes[z.arg][1])) wm_notify("Cette carte graphique ne permet pas de changer de taille.");
            break;
        case A_LUMIERE: case A_VOLUME:
            g->glisse = z.action;
            g->glissiere = (rect_t){ z.r.x + 8, z.r.y, z.r.w - 16, 6 };
            regler(g, z.action, x);
            break;
        case A_AZERTY: P.azerty = z.arg; prefs_enregistrer(); break;
        case A_FUSEAU: P.fuseau = z.arg; prefs_enregistrer(); break;
        case A_VEILLE: P.veille = z.arg; prefs_enregistrer(); break;
        case A_CHAMP: g->actif = z.arg; g->message[0] = 0; break;
        case A_POSER: poser_code(g, false); break;
        case A_RETIRER: poser_code(g, true); break;
        case A_VERROU: reglages_verrouiller(); break;
        case A_ORIGINE:
            if (wm_confirm("Réglages", "Remettre tous les réglages comme au premier jour ?\nVos fichiers et votre code de session sont gardés.")) {
                prefs_reinitialiser();
                wm_refaire_fond();
            }
            break;
        }
        wm_dirty();
        return;
    }
}

static bool survol(window_t *w, int x, int y) {
    reg_t *g = w->data;
    rect_t c = wm_client(w);
    x += c.x; y += c.y;
    int n = 0;
    for (int i = 0; i < g->nz; i++) if (g->z[i].action == A_CAT && dans(g->z[i].r, x, y)) n = g->z[i].arg + 1;
    if (n == g->survol) return false;
    g->survol = n;
    return true;
}

static void molette(window_t *w, int dz) { reg_t *g = w->data; g->defil += dz * 60; }

static void touche(window_t *w, int k) {
    reg_t *g = w->data;
    if (g->cat == C_SECURITE && k != KEY_UP && k != KEY_DOWN) {
        int i = P.code[0] ? g->actif : 1;
        if (k == '\b') { if (g->ncar[i]) g->ncar[i]--; }
        else if (k == '\n') poser_code(g, false);
        else if (k >= 32 && k < 127 && g->ncar[i] < 31) { g->champ[i][g->ncar[i]++] = k; g->message[0] = 0; }
        return;
    }
    if (k == KEY_DOWN) g->cat = (g->cat + 1) % NB_CAT, g->defil = 0;
    else if (k == KEY_UP) g->cat = (g->cat + NB_CAT - 1) % NB_CAT, g->defil = 0;
}

static void fermeture(window_t *w) {
    reg_t *g = w->data;
    for (int i = 0; i < NB_FONDS; i++) if (g->vignettes[i]) surface_free(g->vignettes[i]);
    kfree(g);
    w->data = 0;
    fenetre = 0;
}

window_t *app_reglages(int categorie) {
    if (fenetre && wm_alive(fenetre)) {
        reg_t *g = fenetre->data;
        if (categorie >= 0 && categorie < NB_CAT) { g->cat = categorie; g->defil = 0; }
        wm_focus(fenetre);
        return fenetre;
    }
    int l = screen.w - 40 < 780 ? screen.w - 40 : 780, h = screen.h - 130 < 560 ? screen.h - 130 : 560;
    window_t *w = wm_open("Réglages", ICON_REGLAGES, l, h);
    reg_t *g = kcalloc(sizeof *g);
    g->cat = categorie >= 0 && categorie < NB_CAT ? categorie : 0;
    g->actif = 1;
    w->data = g;
    w->paint = peindre; w->mouse = souris; w->hover = survol; w->scroll = molette; w->key = touche; w->on_close = fermeture;
    fenetre = w;
    return w;
}
