/* BTOS — application « Fichiers » : barre latérale, grille ou liste, menu du clic droit,
 * renommer, dupliquer, copier-coller, Corbeille avec restauration. */
#include "systeme.h"
#include "wm.h"
#include "vfs.h"
#include "fichiers.h"

#define CORBEILLE "/Corbeille"
#define ORIGINES "/Reglages/corbeille.txt"
#define MAXI 128
#define NMENU_F 8

static bool dans(rect_t r, int x, int y) { return x >= r.x && y >= r.y && x < r.x + r.w && y < r.y + r.h; }
static bool finit_par(const char *s, const char *f) {
    int a = strlen(s), b = strlen(f);
    return a >= b && !stricmp(s + a - b, f);
}
bool est_image(const char *n) { return finit_par(n, ".png") || finit_par(n, ".jpg") || finit_par(n, ".jpeg") || finit_par(n, ".bmp"); }

int icone_fichier(const vfs_file_t *f) {
    if (f->is_dir) return ICON_FOLDER;
    if (finit_par(f->name, ".exe")) return ICON_EXE;
    if (finit_par(f->name, ".html") || finit_par(f->name, ".htm")) return ICON_BROWSER;
    if (est_image(f->name)) return ICON_IMAGE;
    if (finit_par(f->name, ".txt") || finit_par(f->name, ".md") || finit_par(f->name, ".ini")) return ICON_TEXT;
    return ICON_FILE;
}

/* ================================================================ opérations */
static void joindre(const char *dir, const char *nom, char *out, int max) {
    snprintf(out, max, "%s/%s", strcmp(dir, "/") ? dir : "", nom);
}

/* un nom libre dans le dossier : « note.txt », « note 2.txt »... */
void nom_libre(const char *dir, const char *nom, char *out, int max) {
    joindre(dir, nom, out, max);
    if (!vfs_find(out)) return;
    char base[96], ext[24] = "";
    strncpy(base, nom, sizeof base - 1); base[sizeof base - 1] = 0;
    for (int i = strlen(base) - 1; i > 0; i--)
        if (base[i] == '.') { strncpy(ext, base + i, sizeof ext - 1); base[i] = 0; break; }
    for (int k = 2; k < 1000; k++) {
        char n[128];
        snprintf(n, sizeof n, "%s %d%s", base, k, ext);
        joindre(dir, n, out, max);
        if (!vfs_find(out)) return;
    }
}

/* copie un fichier ou un dossier entier vers un nouveau chemin. Tout ou rien : si un seul élément
 * ne peut pas être copié (stockage plein, chemin trop long), la copie partielle est retirée et la
 * fonction répond faux, pour qu'un déplacement n'efface jamais l'original. */
bool copier_vers(const char *source, const char *dest) {
    vfs_file_t *f = vfs_find(source);
    if (!f || vfs_find(dest)) return false;
    int ls = strlen(source), ld = strlen(dest);
    if (!strnicmp(dest, source, ls) && (dest[ls] == '/' || !dest[ls])) return false;    /* un dossier dans lui-même */
    if (ld > 126) return false;
    if (!f->is_dir) return vfs_write(dest, f->data, f->size) != 0;
    int n = vfs_count();                                   /* seulement ce qui existait avant la copie */
    for (int i = 0; i < n; i++) {                          /* on vérifie d'abord que tous les chemins tiennent */
        const char *nom = vfs_get(i)->name;
        if (!strnicmp(nom, source, ls) && nom[ls] == '/' && ld + (int)strlen(nom + ls) > 126) return false;
    }
    if (!vfs_mkdir(dest)) return false;
    for (int i = 0; i < n; i++) {
        vfs_file_t *e = vfs_get(i);
        if (strnicmp(e->name, source, ls) || e->name[ls] != '/') continue;
        char d[128];
        snprintf(d, sizeof d, "%s%s", dest, e->name + ls);
        if (e->is_dir ? !vfs_mkdir(d) : !vfs_write(d, e->data, e->size)) {
            vfs_remove(dest);
            return false;
        }
    }
    return true;
}

static void noter_origine(const char *dans_corbeille, const char *origine) {
    static char t[4096];
    vfs_file_t *f = vfs_find(ORIGINES);
    int n = snprintf(t, sizeof t, "%s\t%s\n", dans_corbeille, origine);
    if (f && f->size < sizeof t - n - 1) { memcpy(t + n, f->data, f->size); n += f->size; }
    vfs_write(ORIGINES, t, n);
}

static bool origine_de(const char *chemin, char *out, int max) {
    vfs_file_t *f = vfs_find(ORIGINES);
    if (!f) return false;
    const char *p = (const char *)f->data, *fin = p + f->size;
    int l = strlen(chemin);
    while (p < fin) {
        const char *e = p; while (e < fin && *e != '\n') e++;
        if (e - p > l + 1 && !strnicmp(p, chemin, l) && p[l] == '\t') {
            int n = e - p - l - 1;
            if (n >= max) n = max - 1;
            memcpy(out, p + l + 1, n); out[n] = 0;
            return true;
        }
        p = e + 1;
    }
    return false;
}

static bool dans_corbeille(const char *c) { return !strnicmp(c, CORBEILLE, strlen(CORBEILLE)) && (c[strlen(CORBEILLE)] == '/' || !c[strlen(CORBEILLE)]); }

/* les dossiers dont le système a besoin ne se renomment pas, ne se déplacent pas, ne se jettent pas */
static bool protege(const char *c) {
    static const char *p[] = { "/", CORBEILLE, "/Systeme", "/Reglages", "/Programmes", "/Documents", "/Images" };
    for (int i = 0; i < 7; i++) if (!stricmp(c, p[i])) return true;
    return !strnicmp(c, "/Systeme/", 9);
}

void jeter(const char *chemin) {
    if (protege(chemin)) { wm_notify("Cet élément appartient au système : il est protégé."); return; }
    if (dans_corbeille(chemin)) { vfs_remove(chemin); return; }        /* déjà à la corbeille : définitif */
    vfs_mkdir(CORBEILLE);
    char d[128];
    nom_libre(CORBEILLE, vfs_basename(chemin), d, sizeof d);
    char orig[128]; strncpy(orig, chemin, sizeof orig - 1); orig[sizeof orig - 1] = 0;
    if (copier_vers(orig, d)) { vfs_remove(orig); noter_origine(d, orig); }
    else wm_notify("Impossible de mettre à la corbeille : rien n'a été supprimé.");
}

static void restaurer(const char *chemin) {
    char orig[128], ici[128], dir[128];
    strncpy(ici, chemin, sizeof ici - 1); ici[sizeof ici - 1] = 0;
    if (!origine_de(ici, orig, sizeof orig)) nom_libre("/Documents", vfs_basename(ici), orig, sizeof orig);
    else {
        strncpy(dir, orig, sizeof dir);
        char *sl = 0; for (char *c = dir; *c; c++) if (*c == '/') sl = c;
        if (sl && sl != dir) *sl = 0; else strcpy(dir, "/");
        if (strcmp(dir, "/")) vfs_mkdir(dir);
        char libre[128];
        nom_libre(dir, vfs_basename(orig), libre, sizeof libre);
        strncpy(orig, libre, sizeof orig);
    }
    if (copier_vers(ici, orig)) vfs_remove(ici);
}

/* ================================================================ la fenêtre */
typedef struct {
    char dir[128];
    char passe[12][128]; int npasse;
    int sel, defil, haut;
    bool liste;
    char saisie[96]; int nsaisie; int mode;      /* 0, 1 renommer, 2 nouveau dossier, 3 nouveau document */
    int menu, mx, my, survol;                    /* menu du clic droit */
    char frappe[32]; int nfrappe; uint32_t derniere_frappe;
    char porte[128];                             /* élément en cours de glisser-déposer */
    bool glisse; int px, py;
    char presse[128]; bool couper;
} fich_t;

static char presse_fichier[128];                 /* partagé entre les fenêtres */
static bool presse_couper;

static const struct { const char *nom, *dir; int icone; } LIEUX[] = {
    { "Ordinateur", "/", ICON_DISK },            { "Documents", "/Documents", ICON_FOLDER },
    { "Images", "/Images", ICON_IMAGE },         { "Programmes", "/Programmes", ICON_EXE },
    { "Corbeille", CORBEILLE, ICON_CORBEILLE },
};
#define NLIEUX 5

static int lister(fich_t *g, vfs_file_t **out, int max) {
    int n = 0;
    for (int passe = 0; passe < 2; passe++)                  /* dossiers d'abord */
        for (int i = 0; i < vfs_count() && n < max; i++) {
            vfs_file_t *f = vfs_get(i);
            if (f->is_dir == (passe == 0) && vfs_in_dir(f->name, g->dir)) out[n++] = f;
        }
    for (int i = 1; i < n; i++) {                            /* ordre alphabétique */
        vfs_file_t *f = out[i];
        int j = i - 1;
        while (j >= 0 && out[j]->is_dir == f->is_dir && stricmp(vfs_basename(out[j]->name), vfs_basename(f->name)) > 0) { out[j + 1] = out[j]; j--; }
        out[j + 1] = f;
    }
    return n;
}

static int largeur_barre(rect_t c) { return c.w >= 520 ? 150 : 44; }
static rect_t zone_contenu(rect_t c) { int lb = largeur_barre(c); return (rect_t){ lb + 6, 50, c.w - lb - 6, c.h - 50 - 24 }; }
static rect_t case_de(fich_t *g, rect_t c, int i) {
    rect_t z = zone_contenu(c);
    if (g->liste) return (rect_t){ z.x + 8, z.y + 30 + i * 32 - g->defil, z.w - 16, 30 };
    int col = (z.w - 16) / 108; if (col < 1) col = 1;
    return (rect_t){ z.x + 8 + (i % col) * 108, z.y + 8 + (i / col) * 100 - g->defil, 102, 94 };
}

static void aller(window_t *w, const char *dir, bool memoriser) {
    fich_t *g = w->data;
    if (memoriser && g->dir[0] && strcmp(g->dir, dir)) {
        if (g->npasse == 12) { memmove(g->passe[0], g->passe[1], 11 * 128); g->npasse--; }
        strncpy(g->passe[g->npasse++], g->dir, 128);
    }
    strncpy(g->dir, dir, sizeof g->dir - 1);
    g->sel = -1; g->defil = 0; g->mode = 0; g->menu = 0;
    snprintf(w->title, sizeof w->title, "Fichiers - %s", strcmp(g->dir, "/") ? vfs_basename(g->dir) : "Ordinateur");
    wm_dirty();
}

static const char *article(fich_t *g, int i) {
    vfs_file_t *it[MAXI];
    int n = lister(g, it, MAXI);
    return i >= 0 && i < n ? it[i]->name : 0;
}

static void ouvrir(window_t *w, int i) {
    fich_t *g = w->data;
    const char *p = article(g, i);
    if (!p) return;
    char chemin[128]; strncpy(chemin, p, sizeof chemin - 1); chemin[sizeof chemin - 1] = 0;
    vfs_file_t *f = vfs_find(chemin);
    if (f && f->is_dir) aller(w, chemin, true);
    else open_path(chemin, 0);
}

static const char *ENTREES[NMENU_F] = { "Ouvrir", "Renommer", "Dupliquer", "Copier", "Couper", "Coller", "Mettre à la corbeille", "Nouveau dossier" };
static const char *entree(fich_t *g, int i) {
    if (dans_corbeille(g->dir)) {
        if (i == 1) return "Restaurer";
        if (i == 6) return "Supprimer pour toujours";
        if (i == 7) return "Vider la corbeille";
    }
    return ENTREES[i];
}
static bool permis(fich_t *g, int i) {
    if (i == 5) return presse_fichier[0] && vfs_find(presse_fichier);
    if (i == 7) return true;
    return g->sel >= 0;
}
static rect_t menu_rect(fich_t *g, rect_t c) {
    int x = g->mx, y = g->my, l = 220, h = 10 + NMENU_F * 28;
    if (x + l > c.w) x = c.w - l;
    if (y + h > c.h) y = c.h - h;
    return (rect_t){ x < 0 ? 0 : x, y < 0 ? 0 : y, l, h };
}

static void commencer_saisie(fich_t *g, int mode, const char *texte) {
    g->mode = mode;
    strncpy(g->saisie, texte, sizeof g->saisie - 1); g->saisie[sizeof g->saisie - 1] = 0;
    g->nsaisie = strlen(g->saisie);
}

static void valider_saisie(window_t *w) {
    fich_t *g = w->data;
    int mode = g->mode;
    g->mode = 0;
    if (!g->nsaisie || !strcmp(g->saisie, ".") || !strcmp(g->saisie, "..")) return;
    for (char *c = g->saisie; *c; c++) if (*c == '/' || *c == '\\') *c = '-';
    char d[128];
    if (mode == 1) {
        const char *p = article(g, g->sel);
        if (!p || !strcmp(vfs_basename(p), g->saisie)) return;
        char orig[128]; strncpy(orig, p, sizeof orig - 1); orig[sizeof orig - 1] = 0;
        joindre(g->dir, g->saisie, d, sizeof d);
        if (vfs_find(d) && stricmp(d, orig)) { wm_notify("Ce nom est déjà pris."); return; }
        if (!stricmp(d, orig)) return;                       /* seule la casse change : le système l'ignore */
        if (copier_vers(orig, d)) vfs_remove(orig);
        else wm_notify("Impossible de renommer.");
    } else if (mode == 2) {
        nom_libre(g->dir, g->saisie, d, sizeof d);
        vfs_mkdir(d);
    } else {
        nom_libre(g->dir, g->saisie, d, sizeof d);
        vfs_write(d, "", 0);
        app_notes(d);
    }
    g->sel = -1;
}

static void agir(window_t *w, int a) {
    fich_t *g = w->data;
    const char *p = article(g, g->sel);
    char chemin[128] = "";
    if (p) { strncpy(chemin, p, sizeof chemin - 1); chemin[sizeof chemin - 1] = 0; }
    bool corb = dans_corbeille(g->dir);
    if ((a == 1 || a == 4 || a == 6) && chemin[0] && protege(chemin)) { wm_notify("Cet élément appartient au système : il est protégé."); return; }
    switch (a) {
    case 0: if (chemin[0]) ouvrir(w, g->sel); break;
    case 1:
        if (!chemin[0]) break;
        if (corb) { restaurer(chemin); g->sel = -1; }
        else commencer_saisie(g, 1, vfs_basename(chemin));
        break;
    case 2: {
        if (!chemin[0]) break;
        char d[128];
        nom_libre(g->dir, vfs_basename(chemin), d, sizeof d);
        copier_vers(chemin, d);
        break;
    }
    case 3: case 4:
        if (!chemin[0]) break;
        strncpy(presse_fichier, chemin, sizeof presse_fichier - 1);
        presse_couper = a == 4;
        wm_notify(presse_couper ? "Prêt à déplacer : Coller dans le dossier voulu." : "Copié : Coller dans le dossier voulu.");
        break;
    case 5: {
        if (!permis(g, 5)) break;
        char d[128];
        nom_libre(g->dir, vfs_basename(presse_fichier), d, sizeof d);
        if (copier_vers(presse_fichier, d)) {
            if (presse_couper) { vfs_remove(presse_fichier); presse_fichier[0] = 0; }
        } else wm_notify("Impossible de coller ici.");
        break;
    }
    case 6:
        if (!chemin[0]) break;
        jeter(chemin);
        g->sel = -1;
        break;
    case 7:
        if (corb) {
            if (wm_confirm("Corbeille", "Supprimer définitivement tout le contenu\nde la corbeille ?")) {
                vfs_remove(CORBEILLE); vfs_remove(ORIGINES); vfs_mkdir(CORBEILLE);
                if (wm_alive(w)) g->sel = -1;
            }
        } else commencer_saisie(g, 2, "Nouveau dossier");
        break;
    }
    wm_dirty();
}

static rect_t btn(int i) { return (rect_t){ 8 + i * 36, 8, 32, 30 }; }
static rect_t btn_droite(rect_t c, int i) { return (rect_t){ c.w - 38 - i * 36, 8, 32, 30 }; }

static void petit_bouton(surface_t *s, rect_t c, rect_t r, const char *signe, bool actif) {
    r.x += c.x; r.y += c.y;
    fill_round(s, r.x, r.y, r.w, r.h, 8, theme_ui()->carte);
    draw_text_center(s, font_bold, r, signe, actif ? theme_ui()->texte : theme_ui()->doux);
}

static void texte_coupe(surface_t *s, rect_t r, const char *texte, uint32_t col, bool centre) {
    char t[160];
    strncpy(t, texte, sizeof t - 4); t[sizeof t - 4] = 0;
    if (text_width(font_ui, t) > r.w) {                     /* « Un nom trop lon... » */
        int n = strlen(t);
        do {
            do n--; while (n > 0 && ((uint8_t)t[n] & 0xC0) == 0x80);
            strcpy(t + n, "...");
        } while (n > 0 && text_width(font_ui, t) > r.w);
    }
    surface_t k = *s;
    rect_t z = s->clip;                                     /* on reste dans la zone déjà autorisée */
    int x0 = r.x > z.x ? r.x : z.x, y0 = r.y > z.y ? r.y : z.y;
    int x1 = r.x + r.w < z.x + z.w ? r.x + r.w : z.x + z.w, y1 = r.y + r.h < z.y + z.h ? r.y + r.h : z.y + z.h;
    set_clip(&k, (rect_t){ x0, y0, x1 - x0, y1 - y0 });
    int l = text_width(font_ui, t);
    int x = centre && l < r.w ? r.x + (r.w - l) / 2 : r.x;
    draw_text(&k, font_ui, x, r.y + (r.h - font_ui->height) / 2, t, col);
}

static void peindre(window_t *w, surface_t *s, rect_t c) {
    fich_t *g = w->data;
    const theme_t *T = theme_ui();
    fill_round(s, c.x, c.y, c.w, c.h, 10, T->fond);
    int lb = largeur_barre(c);
    fill_round(s, c.x, c.y, lb, c.h, 10, T->panneau);
    for (int i = 0; i < NLIEUX; i++) {
        rect_t r = { c.x + 6, c.y + 50 + i * 34, lb - 12, 30 };
        bool ici = !stricmp(g->dir, LIEUX[i].dir);
        if (ici) fill_round(s, r.x, r.y, r.w, r.h, 8, accent());
        draw_icon(s, LIEUX[i].icone, r.x + 6, r.y + 5, 20);
        if (lb > 60) draw_text(s, font_ui, r.x + 34, r.y + (r.h - font_ui->height) / 2, LIEUX[i].nom, ici ? RGB(255, 255, 255) : T->texte);
    }
    petit_bouton(s, c, btn(0), "<", g->npasse > 0);
    petit_bouton(s, c, btn(1), "^", strcmp(g->dir, "/") != 0);
    petit_bouton(s, c, btn_droite(c, 0), g->liste ? "#" : "=", true);
    petit_bouton(s, c, btn_droite(c, 1), "+", !dans_corbeille(g->dir));
    rect_t chemin = { c.x + 84, c.y + 8, c.w - 84 - 80, 30 };
    fill_round(s, chemin.x, chemin.y, chemin.w, chemin.h, 8, T->solide);
    texte_coupe(s, (rect_t){ chemin.x + 12, chemin.y, chemin.w - 20, chemin.h }, strcmp(g->dir, "/") ? g->dir + 1 : "Ordinateur", T->texte, false);

    rect_t z = zone_contenu(c);
    surface_t k = *s; set_clip(&k, (rect_t){ c.x + z.x, c.y + z.y, z.w, z.h });
    vfs_file_t *it[MAXI];
    int n = lister(g, it, MAXI);
    if (g->sel >= n) g->sel = n - 1;
    if (g->liste) {
        draw_text(&k, font_ui, c.x + z.x + 44, c.y + z.y + 6 - g->defil, "Nom", T->doux);
        draw_text(&k, font_ui, c.x + z.x + z.w - 80, c.y + z.y + 6 - g->defil, "Taille", T->doux);
    }
    for (int i = 0; i < n; i++) {
        rect_t r = case_de(g, c, i); r.x += c.x; r.y += c.y;
        if (r.y > c.y + z.y + z.h || r.y + r.h < c.y + z.y) continue;
        bool choisi = i == g->sel;
        const char *nom = vfs_basename(it[i]->name);
        if (g->liste) {
            if (choisi) fill_round(&k, r.x, r.y, r.w, r.h, 7, accent());
            else if (i & 1) fill_round(&k, r.x, r.y, r.w, r.h, 7, T->ligne);
            draw_icon(&k, icone_fichier(it[i]), r.x + 8, r.y + 4, 22);
            uint32_t col = choisi ? RGB(255, 255, 255) : T->texte;
            texte_coupe(&k, (rect_t){ r.x + 38, r.y, r.w - 140, r.h }, nom, col, false);
            char t[24] = "-";
            if (!it[i]->is_dir) {
                if (it[i]->size < 1024) snprintf(t, sizeof t, "%u o", it[i]->size);
                else if (it[i]->size < (1 << 20)) snprintf(t, sizeof t, "%u Ko", it[i]->size >> 10);
                else snprintf(t, sizeof t, "%u,%u Mo", it[i]->size >> 20, (it[i]->size >> 17) % 8 * 10 / 8);
            }
            draw_text(&k, font_ui, r.x + r.w - 76, r.y + (r.h - font_ui->height) / 2, t, choisi ? col : T->doux);
        } else {
            if (choisi) fill_round(&k, r.x, r.y, r.w, r.h, 10, (accent() & 0xFFFFFF) | 0x38000000u);
            draw_icon(&k, icone_fichier(it[i]), r.x + (r.w - 48) / 2, r.y + 8, 48);
            int l = text_width(font_ui, nom) + 10; if (l > r.w) l = r.w;
            if (choisi) fill_round(&k, r.x + (r.w - l) / 2, r.y + 64, l, 22, 6, accent());
            texte_coupe(&k, (rect_t){ r.x + 2, r.y + 64, r.w - 4, 22 }, nom, choisi ? RGB(255, 255, 255) : T->texte, true);
        }
    }
    int par_ligne = (z.w - 16) / 108; if (par_ligne < 1) par_ligne = 1;
    g->haut = g->liste ? 30 + n * 32 + 8 : 16 + (n + par_ligne - 1) / par_ligne * 100;
    if (!n) draw_text_center(&k, font_ui, (rect_t){ c.x + z.x, c.y + z.y + 40, z.w, 24 },
                             dans_corbeille(g->dir) ? "La corbeille est vide" : "Dossier vide (clic droit pour créer)", T->doux);
    char st[64]; snprintf(st, sizeof st, "%d élément%s", n, n > 1 ? "s" : "");
    draw_text(s, font_ui, c.x + lb + 16, c.y + c.h - 22, st, T->doux);

    if (g->glisse) {                                         /* l'icône suit le pointeur */
        vfs_file_t *f = vfs_find(g->porte);
        if (f) {
            draw_icon(s, icone_fichier(f), c.x + g->px - 18, c.y + g->py - 18, 36);
            const char *nom = vfs_basename(f->name);
            int lt = text_width(font_ui, nom) + 14;
            fill_round(s, c.x + g->px - lt / 2, c.y + g->py + 20, lt, 22, 8, accent());
            draw_text(s, font_ui, c.x + g->px - lt / 2 + 7, c.y + g->py + 22, nom, RGB(255, 255, 255));
        }
    }
    if (g->mode) {                                           /* saisie d'un nom */
        rect_t d = { c.x + c.w / 2 - 150, c.y + c.h / 2 - 50, 300, 100 };
        shadow(s, d.x, d.y, d.w, d.h, 14, 14, 90);
        fill_round(s, d.x, d.y, d.w, d.h, 14, T->solide);
        draw_text(s, font_bold, d.x + 16, d.y + 12, g->mode == 1 ? "Renommer" : g->mode == 2 ? "Nouveau dossier" : "Nouveau document", T->texte);
        fill_round(s, d.x + 14, d.y + 42, d.w - 28, 32, 8, T->fond);
        stroke_round(s, d.x + 14, d.y + 42, d.w - 28, 32, 8, accent());
        const char *v = g->saisie;
        while (*v && text_width(font_ui, v) > d.w - 52) v++;
        draw_text(s, font_ui, d.x + 24, d.y + 42 + (32 - font_ui->height) / 2, v, T->texte);
        fill_rect(s, d.x + 25 + text_width(font_ui, v), d.y + 49, 2, 18, accent());
        draw_text(s, font_ui, d.x + 16, d.y + 78, "Entrée pour valider, Échap pour annuler", T->doux);
    }
    if (g->menu) {
        rect_t m = menu_rect(g, c); m.x += c.x; m.y += c.y;
        wm_verre(s, m, 10);
        for (int i = 0; i < NMENU_F; i++) {
            rect_t r = { m.x + 5, m.y + 5 + i * 28, m.w - 10, 27 };
            bool ok = permis(g, i);
            if (ok && g->survol == i + 1) fill_round(s, r.x, r.y, r.w, r.h, 6, accent());
            draw_text(s, font_ui, r.x + 10, r.y + (r.h - font_ui->height) / 2, entree(g, i),
                      ok && g->survol == i + 1 ? RGB(255, 255, 255) : ok ? T->texte : T->doux);
        }
    }
}

static int case_sous(fich_t *g, rect_t c, int x, int y) {
    vfs_file_t *it[MAXI];
    int n = lister(g, it, MAXI);
    rect_t z = zone_contenu(c);
    if (!dans(z, x, y)) return -1;
    for (int i = 0; i < n; i++) if (dans(case_de(g, c, i), x, y)) return i;
    return -1;
}

static const char *cible_depot(fich_t *g, rect_t c, int x, int y) {
    int lb = largeur_barre(c);
    for (int i = 0; i < NLIEUX; i++) if (dans((rect_t){ 6, 50 + i * 34, lb - 12, 30 }, x, y)) return LIEUX[i].dir;
    int i = case_sous(g, c, x, y);
    const char *p = i >= 0 ? article(g, i) : 0;
    vfs_file_t *f = p ? vfs_find(p) : 0;
    return f && f->is_dir ? f->name : 0;
}

static void deposer(window_t *w, const char *cible) {
    fich_t *g = w->data;
    char dir[128], orig[128], d[128];
    strncpy(dir, cible, sizeof dir - 1); dir[sizeof dir - 1] = 0;
    strncpy(orig, g->porte, sizeof orig - 1); orig[sizeof orig - 1] = 0;
    int lo = strlen(orig);
    if (!strnicmp(dir, orig, lo) && (dir[lo] == '/' || !dir[lo])) return;      /* sur lui-même ou dans lui-même */
    if (!stricmp(dir, CORBEILLE)) { jeter(orig); return; }
    if (protege(orig)) { wm_notify("Cet élément appartient au système : il est protégé."); return; }
    if (strcmp(dir, "/") && !vfs_find(dir)) vfs_mkdir(dir);
    joindre(dir, vfs_basename(orig), d, sizeof d);
    if (!stricmp(d, orig)) return;                                             /* déjà là */
    nom_libre(dir, vfs_basename(orig), d, sizeof d);
    if (copier_vers(orig, d)) vfs_remove(orig);
    else wm_notify("Impossible de déplacer ici : rien n'a changé.");
}

static void souris(window_t *w, int ev, int x, int y) {
    fich_t *g = w->data;
    rect_t c = wm_client(w);
    if (ev == EV_MOVE) {
        if (!g->porte[0]) return;
        if (!g->glisse && (x - g->px) * (x - g->px) + (y - g->py) * (y - g->py) < 64) return;
        g->glisse = true; g->px = x; g->py = y;
        wm_dirty();
        return;
    }
    if (ev == EV_UP) {
        if (g->glisse) {
            const char *cible = cible_depot(g, c, x, y);
            if (cible) { deposer(w, cible); g->sel = -1; }
        }
        g->porte[0] = 0; g->glisse = false;
        wm_dirty();
        return;
    }
    if (ev != EV_DOWN && ev != EV_DBLCLICK && ev != EV_DROIT) return;
    wm_dirty();
    if (g->menu) {
        rect_t m = menu_rect(g, c);
        g->menu = 0;
        if (ev != EV_DROIT && dans(m, x, y)) {
            int i = (y - m.y - 5) / 28;
            if (i >= 0 && i < NMENU_F && permis(g, i)) agir(w, i);
            return;
        }
        if (ev != EV_DROIT) return;
    }
    if (g->mode) return;
    if (ev == EV_DROIT) {
        g->sel = case_sous(g, c, x, y);
        g->menu = 1; g->mx = x; g->my = y; g->survol = 0;
        return;
    }
    if (dans(btn(0), x, y)) { if (g->npasse) { char d[128]; strncpy(d, g->passe[--g->npasse], 128); aller(w, d, false); } return; }
    if (dans(btn(1), x, y)) {
        char d[128]; strncpy(d, g->dir, sizeof d);
        char *sl = 0; for (char *p = d; *p; p++) if (*p == '/') sl = p;
        if (sl && sl != d) *sl = 0; else strcpy(d, "/");
        aller(w, d, true);
        return;
    }
    if (dans(btn_droite(c, 0), x, y)) { g->liste = !g->liste; g->defil = 0; return; }
    if (dans(btn_droite(c, 1), x, y)) { if (!dans_corbeille(g->dir)) commencer_saisie(g, 3, "Sans titre.txt"); return; }
    int lb = largeur_barre(c);
    for (int i = 0; i < NLIEUX; i++)
        if (dans((rect_t){ 6, 50 + i * 34, lb - 12, 30 }, x, y)) {
            if (i && !vfs_find(LIEUX[i].dir)) vfs_mkdir(LIEUX[i].dir);
            aller(w, LIEUX[i].dir, true);
            return;
        }
    g->sel = case_sous(g, c, x, y);
    if (ev == EV_DBLCLICK && g->sel >= 0) { g->porte[0] = 0; ouvrir(w, g->sel); }
    else if (g->sel >= 0) {
        const char *p = article(g, g->sel);
        if (p) { strncpy(g->porte, p, sizeof g->porte - 1); g->px = x; g->py = y; g->glisse = false; }
    }
}

static bool survol(window_t *w, int x, int y) {
    fich_t *g = w->data;
    if (!g->menu) return false;
    rect_t m = menu_rect(g, wm_client(w));
    int i = dans(m, x, y) ? (y - m.y - 5) / 28 + 1 : 0;
    if (i == g->survol) return false;
    g->survol = i;
    return true;
}

static void molette(window_t *w, int dz) {
    fich_t *g = w->data;
    int max = g->haut - zone_contenu(wm_client(w)).h;
    g->defil += dz * 48;
    if (g->defil > max) g->defil = max;
    if (g->defil < 0) g->defil = 0;
}

static void touche(window_t *w, int k) {
    fich_t *g = w->data;
    vfs_file_t *it[MAXI];
    int n = lister(g, it, MAXI);
    if (g->mode) {
        if (k == '\n') valider_saisie(w);
        else if (k == 27) g->mode = 0;
        else if (k == '\b') { while (g->nsaisie > 0 && ((uint8_t)g->saisie[g->nsaisie - 1] & 0xC0) == 0x80) g->nsaisie--; if (g->nsaisie) g->nsaisie--; g->saisie[g->nsaisie] = 0; }
        else if (k >= 32 && k < 256 && g->nsaisie < 60) {
            if (k < 0x80) g->saisie[g->nsaisie++] = k;
            else { g->saisie[g->nsaisie++] = 0xC0 | (k >> 6); g->saisie[g->nsaisie++] = 0x80 | (k & 0x3F); }
            g->saisie[g->nsaisie] = 0;
        }
        return;
    }
    if (k > 32 && k < 127) {                              /* début d'un nom : on saute dessus */
        if (ticks - g->derniere_frappe > 100) g->nfrappe = 0;
        g->derniere_frappe = ticks;
        if (g->nfrappe < 30) g->frappe[g->nfrappe++] = k;
        g->frappe[g->nfrappe] = 0;
        for (int i = 0; i < n; i++)
            if (!strnicmp(vfs_basename(it[i]->name), g->frappe, g->nfrappe)) { g->sel = i; break; }
        return;
    }
    if (k == 27) g->menu = 0;
    else if (k == '\b') { if (g->npasse) { char d[128]; strncpy(d, g->passe[--g->npasse], 128); aller(w, d, false); } }
    else if (k == KEY_RIGHT || k == KEY_DOWN) g->sel = g->sel + 1 < n ? g->sel + 1 : n - 1;
    else if (k == KEY_LEFT || k == KEY_UP) g->sel = g->sel > 0 ? g->sel - 1 : 0;
    else if (k == '\n') ouvrir(w, g->sel);
    else if (k == KEY_DEL && g->sel >= 0) agir(w, 6);
    else if (k == KEY_CTRL + 'c' && g->sel >= 0) agir(w, 3);
    else if (k == KEY_CTRL + 'x' && g->sel >= 0) agir(w, 4);
    else if (k == KEY_CTRL + 'v') agir(w, 5);
}

static void fermeture(window_t *w) { kfree(w->data); w->data = 0; }

window_t *app_files(const char *dir) {
    vfs_mkdir("/Images");
    vfs_mkdir(CORBEILLE);
    window_t *w = wm_open("Fichiers", ICON_FILES, 720, 470);
    w->data = kcalloc(sizeof(fich_t));
    w->paint = peindre; w->mouse = souris; w->key = touche; w->scroll = molette; w->hover = survol; w->on_close = fermeture;
    aller(w, dir, false);
    return w;
}
