/* BTOS — menu principal, recherche système, menu du clic droit, Alt+Tab, calendrier. */
#include "systeme.h"
#include "wm.h"
#include "vfs.h"
#include "outils.h"
#include "fichiers.h"
#include "reglages.h"
#include "surcouches.h"

enum { O_RIEN, O_MENU, O_RECHERCHE, O_CONTEXTE, O_ALTTAB, O_CALENDRIER };
static int ouvert;
static int choix = -1;                 /* élément survolé ou choisi */
static char q[64]; static int qn;      /* texte de la recherche */
static int cx, cy;                     /* position du menu contextuel */
static int mois_affiche, an_affiche;
static rect_t ancre_cal;

static bool dans(rect_t r, int x, int y) { return x >= r.x && y >= r.y && x < r.x + r.w && y < r.y + r.h; }

typedef struct { const char *nom; int icone; const char *cible; } appli_t;
static const appli_t APPS[] = {
    { "BTNav", ICON_BROWSER, "app:browser" },       { "Fichiers", ICON_FILES, "app:files" },
    { "Terminal", ICON_TERMINAL, "app:terminal" },  { "Bloc-notes", ICON_NOTES, "app:notes" },
    { "Réglages", ICON_REGLAGES, "app:reglages" },  { "Calculatrice", ICON_CALC, "app:calc" },
    { "Activité", ICON_MONITEUR, "app:moniteur" },  { "BTIA", ICON_AI, "app:ai" },
    { "YouTube", ICON_YOUTUBE, "app:youtube" },     { "Chrome distant", ICON_REMOTE, "app:remote" },
    { "Bonjour.exe", ICON_EXE, "/Programmes/bonjour.exe" },
    { "Installer", ICON_DISK, "app:installer" },   
    { "Images", ICON_IMAGE, "app:images" },         { "Capture", ICON_SCREEN, "app:capture" },
    { "Jeux", ICON_JEUX, "app:jeux" },              { "Dessin", ICON_DESSIN, "app:dessin" },
    { "Horloge", ICON_HORLOGE, "app:horloge" },     { "Agenda", ICON_AGENDA, "app:agenda" },
    { "Piano", ICON_PIANO, "app:piano" },
    { "Corbeille", ICON_CORBEILLE, "/Corbeille" },
    { "À propos", ICON_ABOUT, "app:about" },
};
#define NAPPS (int)(sizeof APPS / sizeof *APPS)

void sur_fermer(void) { ouvert = O_RIEN; choix = -1; }
bool sur_ouverte(void) { return ouvert != O_RIEN; }

/* ================================================================ menu principal */
#define COL 6
static rect_t menu_rect(void) {
    int h = 76 + ((NAPPS + COL - 1) / COL) * 84 + 62, bas = wm_bas_libre();
    if (bas < 84) bas = 84;
    int y = screen.h - bas - h - 4; if (y < 4) y = 4;
    return (rect_t){ (screen.w - 656) / 2, y, 656, h };
}
static rect_t menu_appli(int i) { rect_t m = menu_rect(); return (rect_t){ m.x + 16 + (i % COL) * 104, m.y + 74 + (i / COL) * 84, 100, 80 }; }
static rect_t menu_champ(void) { rect_t m = menu_rect(); return (rect_t){ m.x + 20, m.y + 18, m.w - 40, 40 }; }
static rect_t menu_pied(int i) { rect_t m = menu_rect(); int l = (m.w - 40 - 16) / 3; return (rect_t){ m.x + 20 + i * (l + 8), m.y + m.h - 52, l, 38 }; }

static void menu_dessiner(surface_t *s) {
    const theme_t *T = theme_ui();
    rect_t m = menu_rect();
    wm_verre(s, m, 22);
    rect_t c = menu_champ();
    fill_round(s, c.x, c.y, c.w, c.h, 20, T->solide);
    stroke_round(s, c.x, c.y, c.w, c.h, 20, T->ligne);
    draw_text(s, font_ui, c.x + 18, c.y + (c.h - font_ui->height) / 2, "Rechercher une application, un fichier...   Ctrl + Espace", T->doux);
    for (int i = 0; i < NAPPS; i++) {
        rect_t r = menu_appli(i);
        if (choix == i) fill_round(s, r.x, r.y, r.w, r.h, 14, T->carte);
        draw_icon(s, APPS[i].icone, r.x + 28, r.y + 8, 44);
        draw_text_center(s, font_ui, (rect_t){ r.x - 2, r.y + 56, r.w + 4, 20 }, APPS[i].nom, T->texte);
    }
    static const char *pied[] = { "Verrouiller", "Redémarrer", "Éteindre" };
    for (int i = 0; i < 3; i++) {
        rect_t r = menu_pied(i);
        fill_round(s, r.x, r.y, r.w, r.h, 12, choix == 100 + i ? accent() : T->carte);
        draw_text_center(s, font_ui, r, pied[i], choix == 100 + i ? RGB(255, 255, 255) : T->texte);
    }
}

/* ================================================================ recherche */
#define NRES 8
typedef struct { char nom[96]; char cible[128]; int icone; const char *genre; } res_t;
static res_t res[NRES];
static int nres;

/* minuscules sans accents : « regl » doit trouver « Réglages » */
static void plier(const char *in, char *out, int max) {
    int n = 0;
    for (const uint8_t *p = (const uint8_t *)in; *p && n < max - 1; p++) {
        int c = *p;
        if (c == 0xC3 && p[1]) {                        /* lettres accentuées en UTF-8 */
            int d = *++p | 0x20;
            c = d >= 0xA0 && d <= 0xA5 ? 'a' : d == 0xA7 ? 'c' : d >= 0xA8 && d <= 0xAB ? 'e' : d >= 0xAC && d <= 0xAF ? 'i'
              : d >= 0xB2 && d <= 0xB6 ? 'o' : d >= 0xB9 && d <= 0xBC ? 'u' : '?';
        } else if (c >= 'A' && c <= 'Z') c += 32;
        out[n++] = c;
    }
    out[n] = 0;
}
static bool contient(const char *t, const char *m) {
    char a[160], b[64];
    plier(t, a, sizeof a);
    plier(m, b, sizeof b);
    return !*b || strstr(a, b);
}
static void ajouter(const char *nom, const char *cible, int icone, const char *genre) {
    if (nres >= NRES) return;
    res_t *r = &res[nres++];
    strncpy(r->nom, nom, sizeof r->nom - 1); r->nom[sizeof r->nom - 1] = 0;
    strncpy(r->cible, cible, sizeof r->cible - 1); r->cible[sizeof r->cible - 1] = 0;
    r->icone = icone; r->genre = genre;
}
static void chercher(void) {
    nres = 0;
    char v[40], t[96];
    bool chiffre = false, operateur = false;
    for (const char *p = q; *p; p++) {
        if (*p >= '0' && *p <= '9') chiffre = true;
        if (*p == '+' || *p == '*' || *p == '/' || *p == '%' || (*p == '-' && p != q) || *p == '(') operateur = true;
    }
    if (chiffre && operateur && calculer(q, v, sizeof v)) { snprintf(t, sizeof t, "= %s", v); ajouter(t, "app:calc", ICON_CALC, "Calcul"); }
    for (int i = 0; i < NAPPS; i++) if (contient(APPS[i].nom, q)) ajouter(APPS[i].nom, APPS[i].cible, APPS[i].icone, "Application");
    static const char *reg[] = { "Apparence", "Fond d'écran", "Bureau et Dock", "Affichage", "Son", "Clavier", "Date et heure", "Réseau", "À propos", "Sécurité" };
    if (qn)
        for (int i = 0; i < 10; i++)
            if (contient(reg[i], q)) { char c[8]; snprintf(c, sizeof c, "reg:%d", i); ajouter(reg[i], c, ICON_REGLAGES, "Réglage"); }
    if (qn)
        for (int i = 0; i < vfs_count() && nres < NRES; i++) {
            vfs_file_t *f = vfs_get(i);
            if (!f || !f->name[0] || !contient(vfs_basename(f->name), q)) continue;
            ajouter(vfs_basename(f->name), f->name, f->is_dir ? ICON_FOLDER : ICON_TEXT, f->is_dir ? "Dossier" : "Fichier");
        }
}
static void recherche_ouvrir(void) { ouvert = O_RECHERCHE; qn = 0; q[0] = 0; choix = 0; chercher(); }
static rect_t rech_rect(void) { return (rect_t){ (screen.w - 560) / 2, screen.h / 7, 560, 66 + nres * 42 + (nres ? 8 : 0) }; }
static rect_t rech_ligne(int i) { rect_t r = rech_rect(); return (rect_t){ r.x + 8, r.y + 66 + i * 42, r.w - 16, 40 }; }

static void recherche_dessiner(surface_t *s) {
    const theme_t *T = theme_ui();
    rect_t r = rech_rect();
    wm_verre(s, r, 20);
    stroke_round(s, r.x + 22, r.y + 22, 16, 16, 8, T->doux);
    draw_line(s, r.x + 35, r.y + 35, r.x + 42, r.y + 42, T->doux);
    draw_line(s, r.x + 36, r.y + 35, r.x + 43, r.y + 42, T->doux);
    int ty = r.y + (66 - font_h2->height) / 2;
    if (qn) {
        draw_text(s, font_h2, r.x + 56, ty, q, T->texte);
        fill_rect(s, r.x + 58 + text_width(font_h2, q), r.y + 20, 2, 26, accent());
    } else draw_text(s, font_h2, r.x + 56, ty, "Rechercher ou calculer", T->doux);
    if (nres) fill_rect(s, r.x + 12, r.y + 61, r.w - 24, 1, T->ligne);
    for (int i = 0; i < nres; i++) {
        rect_t l = rech_ligne(i);
        bool c = i == choix;
        if (c) fill_round(s, l.x, l.y, l.w, l.h, 10, accent());
        draw_icon(s, res[i].icone, l.x + 8, l.y + 7, 26);
        surface_t t = *s; set_clip(&t, (rect_t){ l.x + 44, l.y, l.w - 180, l.h });
        draw_text(&t, font_ui, l.x + 44, l.y + (l.h - font_ui->height) / 2, res[i].nom, c ? RGB(255, 255, 255) : T->texte);
        draw_text(s, font_ui, l.x + l.w - 14 - text_width(font_ui, res[i].genre), l.y + (l.h - font_ui->height) / 2, res[i].genre,
                  c ? RGBA(255, 255, 255, 200) : T->doux);
    }
}
static void recherche_lancer(int i) {
    if (i < 0 || i >= nres) return;
    char c[128]; strncpy(c, res[i].cible, sizeof c);
    sur_fermer();
    wm_lancer(c);
}

/* ================================================================ menu du clic droit */
static const appli_t CTX[] = {
    { "Nouveau dossier", ICON_FOLDER, "ctx:dossier" },     { "Nouveau document", ICON_TEXT, "ctx:document" },
    { "Ouvrir un terminal", ICON_TERMINAL, "app:terminal" }, { "Changer le fond d'écran", ICON_REGLAGES, "reg:1" },
    { "Affichage et thème", ICON_SCREEN, "reg:0" },        { "Vue d'ensemble", ICON_DISK, "app:vue" },
    { "Rechercher...", ICON_FILE, "ctx:recherche" },       { "Capture d'écran", ICON_IMAGE, "app:capture" },
};
static const appli_t CTX_FICHIER[] = {
    { "Ouvrir", ICON_FOLDER, "ctx:ouvrir" },               { "Mettre à la corbeille", ICON_CORBEILLE, "ctx:jeter" },
    { "Voir dans Fichiers", ICON_FILES, "/Bureau" },
};
static char ctx_chemin[128];                   /* vide : menu du bureau */
static appli_t ctx_dock[3]; static int nctx_dock;        /* menu d'une icône du dock */
static int dock_rang; static char dock_cible[32]; static window_t *dock_fenetre;
static const appli_t *ctx(void) { return nctx_dock ? ctx_dock : ctx_chemin[0] ? CTX_FICHIER : CTX; }
static int nctx(void) { return nctx_dock ? nctx_dock : ctx_chemin[0] ? 3 : 8; }
static rect_t ctx_rect(void) {
    int x = cx, y = cy, l = 250, h = 12 + nctx() * 34;
    if (x + l > screen.w - 4) x = screen.w - 4 - l;
    if (y + h > screen.h - 4) y = screen.h - 4 - h;
    return (rect_t){ x, y, l, h };
}
static rect_t ctx_ligne(int i) { rect_t r = ctx_rect(); return (rect_t){ r.x + 6, r.y + 6 + i * 34, r.w - 12, 32 }; }
static void contexte_dessiner(surface_t *s) {
    const theme_t *T = theme_ui();
    wm_verre(s, ctx_rect(), 14);
    for (int i = 0; i < nctx(); i++) {
        rect_t r = ctx_ligne(i);
        if (choix == i) fill_round(s, r.x, r.y, r.w, r.h, 8, accent());
        draw_icon(s, ctx()[i].icone, r.x + 8, r.y + 7, 18);
        draw_text(s, font_ui, r.x + 36, r.y + (r.h - font_ui->height) / 2, ctx()[i].nom, choix == i ? RGB(255, 255, 255) : T->texte);
    }
}

/* ================================================================ Alt + Tab */
static int nb_fenetres(void) { int n = 0; while (wm_fenetre(n)) n++; return n; }
static rect_t alt_rect(int n) {
    int l = n * 128 + 24; if (l > screen.w - 40) l = screen.w - 40;
    return (rect_t){ (screen.w - l) / 2, screen.h / 2 - 80, l, 150 };
}
static void alttab_dessiner(surface_t *s) {
    const theme_t *T = theme_ui();
    int n = nb_fenetres();
    if (!n) return;
    rect_t r = alt_rect(n);
    wm_verre(s, r, 22);
    int pas = (r.w - 24) / n;
    for (int i = 0; i < n; i++) {
        window_t *w = wm_fenetre(n - 1 - i);          /* la plus récente d'abord */
        rect_t c = { r.x + 12 + i * pas, r.y + 14, pas - 6, 122 };
        if (i == choix % n) { fill_round(s, c.x, c.y, c.w, c.h, 14, T->carte); stroke_round(s, c.x, c.y, c.w, c.h, 14, accent()); }
        int is = c.w - 16 < 64 ? c.w - 16 : 64;
        if (is > 8) draw_icon(s, w->icon, c.x + (c.w - is) / 2, c.y + 16, is);
        surface_t t = *s; set_clip(&t, (rect_t){ c.x + 4, c.y + 90, c.w - 8, 24 });
        int lt = text_width(font_ui, w->title);
        draw_text(&t, font_ui, lt > c.w - 8 ? c.x + 4 : c.x + (c.w - lt) / 2, c.y + 92, w->title, T->texte);
    }
}

/* ================================================================ calendrier et notifications */
static const char *MOIS[] = { "Janvier", "Février", "Mars", "Avril", "Mai", "Juin", "Juillet", "Août",
                              "Septembre", "Octobre", "Novembre", "Décembre" };
static int jour_semaine(int a, int m, int j) {          /* 0 = lundi */
    static const int t[] = { 0, 3, 2, 5, 0, 3, 5, 1, 4, 6, 2, 4 };
    if (m < 3) a--;
    return ((a + a / 4 - a / 100 + a / 400 + t[m - 1] + j) % 7 + 6) % 7;
}
static int jours_du_mois(int a, int m) {
    static const int n[] = { 31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31 };
    return n[m - 1] + (m == 2 && a % 4 == 0 && (a % 100 || a % 400 == 0));
}
static rect_t cal_rect(void) {
    int n = 0; while (wm_notification(n) && n < 4) n++;
    int h = 300 + (n ? 30 + n * 30 : 0);
    int y = ancre_cal.y - h - 10; if (y < 4) y = 4;
    int x = ancre_cal.x + ancre_cal.w - 300; if (x < 4) x = 4;
    return (rect_t){ x, y, 300, h };
}
static rect_t cal_fleche(int i) { rect_t r = cal_rect(); return (rect_t){ r.x + r.w - 76 + i * 34, r.y + 12, 30, 28 }; }
static void calendrier_dessiner(surface_t *s) {
    const theme_t *T = theme_ui();
    rect_t r = cal_rect();
    wm_verre(s, r, 18);
    char t[40];
    snprintf(t, sizeof t, "%s %d", MOIS[mois_affiche - 1], an_affiche);
    draw_text(s, font_h2, r.x + 16, r.y + 14, t, T->texte);
    for (int i = 0; i < 2; i++) {
        rect_t f = cal_fleche(i);
        fill_round(s, f.x, f.y, f.w, f.h, 8, choix == 200 + i ? accent() : T->carte);
        draw_text_center(s, font_bold, f, i ? ">" : "<", choix == 200 + i ? RGB(255, 255, 255) : T->texte);
    }
    static const char *j[] = { "lu", "ma", "me", "je", "ve", "sa", "di" };
    int cw = (r.w - 24) / 7;
    for (int i = 0; i < 7; i++) draw_text_center(s, font_ui, (rect_t){ r.x + 12 + i * cw, r.y + 52, cw, 20 }, j[i], T->doux);
    int an, mo, jo;
    wm_aujourdhui(&an, &mo, &jo);
    int debut = jour_semaine(an_affiche, mois_affiche, 1);
    for (int d = 1; d <= jours_du_mois(an_affiche, mois_affiche); d++) {
        int k = debut + d - 1;
        rect_t c = { r.x + 12 + (k % 7) * cw, r.y + 78 + (k / 7) * 34, cw, 30 };
        bool auj = d == jo && mois_affiche == mo && an_affiche == an;
        if (auj) fill_round(s, c.x + (cw - 30) / 2, c.y, 30, 30, 15, accent());
        char n[4]; snprintf(n, sizeof n, "%d", d);
        draw_text_center(s, font_ui, c, n, auj ? RGB(255, 255, 255) : k % 7 >= 5 ? T->doux : T->texte);
    }
    const char *m;
    if (wm_notification(0)) {
        fill_rect(s, r.x + 12, r.y + 292, r.w - 24, 1, T->ligne);
        draw_text(s, font_bold, r.x + 16, r.y + 298, "Notifications", T->texte);
        for (int i = 0; i < 4 && (m = wm_notification(i)); i++) {
            rect_t n = { r.x + 12, r.y + 326 + i * 30, r.w - 24, 26 };
            fill_round(s, n.x, n.y, n.w, n.h, 8, T->carte);
            surface_t k = *s; set_clip(&k, (rect_t){ n.x + 6, n.y, n.w - 12, n.h });
            draw_text(&k, font_ui, n.x + 10, n.y + (n.h - font_ui->height) / 2, m, T->texte);
        }
    }
}

/* ================================================================ interface commune */
void sur_menu_basculer(void) { ouvert = ouvert == O_MENU ? O_RIEN : O_MENU; choix = -1; }

void sur_calendrier_basculer(rect_t ancre) {
    if (ouvert == O_CALENDRIER) { sur_fermer(); return; }
    int j;
    wm_aujourdhui(&an_affiche, &mois_affiche, &j);
    ancre_cal = ancre;
    ouvert = O_CALENDRIER; choix = -1;
}

void sur_dessiner(surface_t *s) {
    if (ouvert == O_MENU) menu_dessiner(s);
    else if (ouvert == O_RECHERCHE) recherche_dessiner(s);
    else if (ouvert == O_CONTEXTE) contexte_dessiner(s);
    else if (ouvert == O_ALTTAB) alttab_dessiner(s);
    else if (ouvert == O_CALENDRIER) calendrier_dessiner(s);
}

static int sous(int x, int y) {
    if (ouvert == O_MENU) {
        for (int i = 0; i < NAPPS; i++) if (dans(menu_appli(i), x, y)) return i;
        for (int i = 0; i < 3; i++) if (dans(menu_pied(i), x, y)) return 100 + i;
    } else if (ouvert == O_RECHERCHE) {
        for (int i = 0; i < nres; i++) if (dans(rech_ligne(i), x, y)) return i;
    } else if (ouvert == O_CONTEXTE) {
        for (int i = 0; i < nctx(); i++) if (dans(ctx_ligne(i), x, y)) return i;
    } else if (ouvert == O_CALENDRIER) {
        for (int i = 0; i < 2; i++) if (dans(cal_fleche(i), x, y)) return 200 + i;
    }
    return -1;
}

bool sur_survol(int x, int y) {
    if (ouvert == O_RIEN || ouvert == O_ALTTAB) return false;
    int n = sous(x, y);
    if (ouvert == O_RECHERCHE && n < 0) return false;    /* on garde le choix du clavier */
    if (n == choix) return false;
    choix = n;
    return true;
}

bool sur_clic(int x, int y) {
    if (ouvert == O_RIEN || ouvert == O_ALTTAB) return false;
    int n = sous(x, y);
    if (ouvert == O_MENU) {
        if (dans(menu_champ(), x, y)) { recherche_ouvrir(); return true; }
        if (n >= 100) {
            sur_fermer();
            if (n == 100) reglages_verrouiller();
            else if (n == 101) reboot();
            else power_off();
            return true;
        }
        if (n >= 0) { sur_fermer(); wm_lancer(APPS[n].cible); return true; }
        if (dans(menu_rect(), x, y)) return true;
        sur_fermer();
        return false;
    }
    if (ouvert == O_RECHERCHE) {
        if (n >= 0) recherche_lancer(n);
        else if (!dans(rech_rect(), x, y)) sur_fermer();
        return true;
    }
    if (ouvert == O_CONTEXTE) {
        sur_fermer();
        if (n >= 0) {
            const char *c = ctx()[n].cible;
            if (!strcmp(c, "ctx:recherche")) recherche_ouvrir();
            else if (!strcmp(c, "ctx:ouvrir")) wm_lancer(ctx_chemin);
            else if (!strcmp(c, "ctx:jeter")) { jeter(ctx_chemin); wm_dirty(); }
            else if (!strcmp(c, "dock:ouvrir")) { if (dock_fenetre && wm_alive(dock_fenetre)) wm_focus(dock_fenetre); else wm_lancer(dock_cible); }
            else if (!strcmp(c, "dock:epingle")) { P.epingles ^= 1 << dock_rang; prefs_enregistrer(); }
            else if (!strcmp(c, "dock:fermer")) { if (dock_fenetre && wm_alive(dock_fenetre)) wm_close(dock_fenetre); }
            else wm_lancer(c);
        }
        return true;
    }
    if (ouvert == O_CALENDRIER) {
        if (n == 200 && --mois_affiche < 1) { mois_affiche = 12; an_affiche--; }
        if (n == 201 && ++mois_affiche > 12) { mois_affiche = 1; an_affiche++; }
        if (dans(cal_rect(), x, y)) return true;
        sur_fermer();
        return dans(ancre_cal, x, y);
    }
    return false;
}

void sur_droit_dock(int x, int y, int rang, bool epingle, const char *cible, struct window *fenetre);
void sur_droit(int x, int y) { nctx_dock = 0; ctx_chemin[0] = 0; cx = x; cy = y; ouvert = O_CONTEXTE; choix = -1; }
void sur_droit_dock(int x, int y, int rang, bool epingle, const char *cible, struct window *fenetre) {
    sur_droit(x, y);
    dock_rang = rang;
    dock_fenetre = fenetre;
    strncpy(dock_cible, cible, sizeof dock_cible - 1);
    if (fenetre || *cible) ctx_dock[nctx_dock++] = (appli_t){ fenetre ? "Afficher" : "Ouvrir", ICON_FOLDER, "dock:ouvrir" };
    if (rang >= 0) ctx_dock[nctx_dock++] = (appli_t){ epingle ? "Retirer du Dock" : "Garder dans le Dock", ICON_DISK, "dock:epingle" };
    if (fenetre) ctx_dock[nctx_dock++] = (appli_t){ "Fermer", ICON_CORBEILLE, "dock:fermer" };
    if (!nctx_dock) ouvert = O_RIEN;
}
void sur_droit_fichier(int x, int y, const char *chemin) {
    sur_droit(x, y);
    strncpy(ctx_chemin, chemin, sizeof ctx_chemin - 1);
}

bool sur_touche(int k) {
    if (k == KEY_ALTTAB) {
        int n = nb_fenetres();
        if (!n) return true;
        if (ouvert != O_ALTTAB) { ouvert = O_ALTTAB; choix = n > 1 ? 1 : 0; }
        else choix = (choix + 1) % n;
        return true;
    }
    if (k == KEY_ALT_FIN) {
        if (ouvert == O_ALTTAB) {
            int n = nb_fenetres();
            window_t *w = n ? wm_fenetre(n - 1 - choix % n) : 0;
            sur_fermer();
            if (w) wm_focus(w);
        }
        return true;
    }
    if (k == KEY_CHERCHER) { if (ouvert == O_RECHERCHE) sur_fermer(); else recherche_ouvrir(); return true; }
    if (ouvert == O_RIEN) return false;
    if (k == 27) { sur_fermer(); return true; }
    if (ouvert == O_RECHERCHE) {
        if (k == '\n') recherche_lancer(choix);
        else if (k == KEY_DOWN) { if (nres) choix = (choix + 1) % nres; }
        else if (k == KEY_UP) { if (nres) choix = (choix + nres - 1) % nres; }
        else if (k == '\b') { while (qn > 0 && ((uint8_t)q[qn - 1] & 0xC0) == 0x80) qn--; if (qn) qn--; q[qn] = 0; choix = 0; chercher(); }
        else if (k >= 32 && k < 256 && qn < 48) {
            if (k < 0x80) q[qn++] = k;
            else { q[qn++] = 0xC0 | (k >> 6); q[qn++] = 0x80 | (k & 0x3F); }
            q[qn] = 0; choix = 0; chercher();
        }
        return true;
    }
    if (ouvert == O_MENU && k > 32 && k < 256) {            /* taper dans le menu lance la recherche */
        recherche_ouvrir();
        return sur_touche(k);
    }
    return true;
}
