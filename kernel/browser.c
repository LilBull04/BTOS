/* BTOS — Navigateur web écrit de zéro.
 * Chargement HTTP via la pile réseau de BTOS, analyse HTML tolérante, mise en page
 * (titres, paragraphes, listes, liens, texte préformaté), historique, molette. */
#include "wm.h"
#include "net.h"
#include "tls.h"
#include "jpeg.h"
#include "png.h"
#include "js.h"
#include "jsrun.h"
#include "recherche.h"
#include "vfs.h"
#include "video.h"
#include "css.h"
#include "btnav.h"
#include "youtube.h"
#include "systeme.h"

static const uint32_t INK = RGB(20, 24, 40);
static const uint32_t LINK = RGB(60, 90, 230);
static const uint32_t ACC = RGB(80, 120, 255);
#define HOME "btos:accueil"

/* ================================================================ structures */
enum { F_UI, F_BOLD, F_H1, F_H2, F_MONO, F_FIELD = 250 /* case de saisie */, F_BOX = 251, F_VIDEO = 252, F_IMG = 253, F_BULLET = 254, F_HR = 255 };
/* morceau de page positionné : texte, image, puce, filet, vidéo ou fond d'un bloc (F_BOX : w, h, couleur, len = arrondi) */
typedef struct { int x, y; int off, len; uint8_t font, flags, radius; uint32_t color, bg; int16_t link; int16_t w, h;
                 uint8_t bw[4]; uint32_t bc[4]; } run_t;   /* bloc : bordures ; texte décoré : bw = retraits, bc[0] = bordure */
enum { RF_NOUL = 1, RF_OMBRE = 2, RF_DEGRADE_V = 4 };                         /* lien sans soulignement (text-decoration: none) */

/* image d'une page : chargée après le texte */
enum { IMG_WAIT, IMG_OK, IMG_FAIL };
typedef struct { char url[1024]; int state; int nw, nh; uint32_t *px; } img_t;
#define MAX_IMGS 48

typedef struct ytpage ytpage_t;              /* vue YouTube (voir plus bas) */

/* formulaires : les cases gardent ce qui a été tapé quand la page est remise en forme */
#define MAX_CHAMPS 96
#define MAX_FORMS 16
typedef struct { char nom[64], val[256], aide[80]; int8_t form; uint8_t cache, secret; int16_t js; } champ_t;     /* js : numéro pour les scripts, ou -1 */
typedef struct { char action[1024]; bool post; } formulaire_t;
#define URL_MAX 2048                       /* les liens publicitaires et de suivi sont très longs */

struct browser {
    window_t *w;
    bool mort, lecture, interne, images_reste;   /* onglet fermé ; mode lecture ; page btos: dessinée par btnav.c */
    int largeur;                           /* largeur à laquelle la page est affichée */
    char url[URL_MAX], title[128];
    char *html; int html_len;
    /* mise en page */
    run_t *runs; int nruns, cap_runs;
    char *pool; int pool_len, pool_cap;
    char **links; int nlinks, cap_links;
    int doc_h, laid_w, scroll;
    /* interface */
    char addr[URL_MAX]; int addr_len; bool addr_focus, addr_fresh;
    char hist[32][URL_MAX]; int nhist, pos;
    int hover_link;
    bool loading, secure;
    img_t imgs[MAX_IMGS]; int nimgs;
    bool img_loading, pending_push; char pending[URL_MAX]; int gen;
    char js_status[200];
    char status[160];
    video_t *vid; char vsrc[1024];         /* lecteur de la balise <video> (un seul par page) */
    ytpage_t *yt;                          /* page YouTube dessinée par BTOS (sinon nul) */
    css_sheet_t *css;                      /* feuilles de style de la page (sinon : feuille par défaut) */
    uint32_t page_bg;                      /* fond de <body> (0 = blanc) */
    int css_files;
    bool montrer_noscript;                 /* page presque vide : on montre quand même les <noscript> */
    champ_t champs[MAX_CHAMPS]; int nchamps, champ_actif;    /* champ_actif : -1 si aucune case choisie */
    formulaire_t forms[MAX_FORMS];
    bool erreur;                           /* page d'erreur de BTNav */
};

static void navigate(browser_t *b, const char *input, bool push);
static const char *moteur_adresse(void) {
    static const char *const moteurs[3] = { "https://www.bing.com/search?q=%s&setlang=fr&cc=FR", "https://search.brave.com/search?q=%s",
                                            "https://fr.wikipedia.org/w/index.php?search=%s" };
    return moteurs[P.moteur >= 0 && P.moteur < 3 ? P.moteur : 0];
}

static const font_t *fnt(int f) {
    switch (f) { case F_BOLD: return font_bold; case F_H1: return font_big; case F_H2: return font_h2; case F_MONO: return font_mono; }
    return font_ui;
}

/* ================================================================ pages internes */

/* ================================================================ outils URL */
static bool starts(const char *s, const char *p) { return !strnicmp(s, p, strlen(p)); }

static void url_encode(const char *s, char *out, int max) {
    int n = 0;
    static const char hex[] = "0123456789ABCDEF";
    for (; *s && n < max - 4; s++) {
        uint8_t c = *s;
        if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-' || c == '_' || c == '.') out[n++] = c;
        else if (c == ' ') out[n++] = '+';
        else { out[n++] = '%'; out[n++] = hex[c >> 4]; out[n++] = hex[c & 15]; }
    }
    out[n] = 0;
}

/* « http://hote:port/chemin » -> composants */
static bool url_split(const char *url, char *host, int *port, char *path, bool *https) {
    *https = starts(url, "https://");
    if (!starts(url, "http://") && !*https) return false;
    const char *p = url + (*https ? 8 : 7);
    int i = 0;
    while (*p && *p != '/' && *p != ':' && *p != '?' && i < 250) host[i++] = *p++;
    host[i] = 0;
    *port = *https ? 443 : 80;
    if (*p == ':') { p++; *port = 0; while (*p >= '0' && *p <= '9') *port = *port * 10 + *p++ - '0'; }
    if (*p == '/') strncpy(path, p, URL_MAX);
    else snprintf(path, URL_MAX, "/%s", p);
    for (char *c = path; *c; c++) if (*c == '#') { *c = 0; break; }
    return host[0] != 0;
}

static void normalize_path(char *url, int max) {
    char *start = strstr(url, "://");
    if (!start) return;
    char *path = start + 3;
    while (*path && *path != '/') path++;
    if (!*path) return;
    char out[URL_MAX]; int n = 0;
    char *q = path; char *query = 0;
    for (char *c = path; *c; c++) if (*c == '?') { query = c; break; }
    while (*q && q != query && n < URL_MAX - 12) {
        if (q[0] == '/' && q[1] == '.' && q[2] == '.' && (q[3] == '/' || q[3] == 0 || q + 3 == query)) {
            while (n > 0 && out[n - 1] != '/') n--;
            if (n > 0) n--;
            q += 3;
            continue;
        }
        if (q[0] == '/' && q[1] == '.' && (q[2] == '/' || q + 2 == query)) { q += 2; continue; }
        out[n++] = *q++;
    }
    if (!n) out[n++] = '/';
    out[n] = 0;
    char tail[URL_MAX] = "";
    if (query) strncpy(tail, query, sizeof tail);
    snprintf(path, max - (path - url), "%s%s", out, tail);
}

static bool url_resolve(const char *base, const char *href, char *out, int max) {
    while (*href == ' ') href++;
    if (!*href || href[0] == '#' || starts(href, "javascript:") || starts(href, "mailto:")) return false;
    if (starts(href, "http://") || starts(href, "https://") || starts(href, "btos:")) { strncpy(out, href, max); return true; }
    if (href[0] == '/' && href[1] == '/') { snprintf(out, max, "%s:%s", starts(base, "https://") ? "https" : "http", href); return true; }
    if (!starts(base, "http://") && !starts(base, "https://")) return false;
    const char *hs = base + (starts(base, "https://") ? 8 : 7), *he = hs;
    while (*he && *he != '/' && *he != '?') he++;
    if (href[0] == '/') snprintf(out, max, "%.*s%s", (int)(he - base), base, href);
    else if (href[0] == '?') {
        const char *q = he; while (*q && *q != '?') q++;
        snprintf(out, max, "%.*s%s", (int)(q - base), base, href);
    } else {
        const char *q = he, *slash = he;
        while (*q && *q != '?') { if (*q == '/') slash = q; q++; }
        if (slash == he && *he != '/') snprintf(out, max, "%.*s/%s", (int)(he - base), base, href);
        else snprintf(out, max, "%.*s/%s", (int)(slash - base), base, href);
    }
    normalize_path(out, max);
    return true;
}

/* ================================================================ mise en page HTML */
#define MAXD 256
/* décor d'un élément en ligne (bouton, étiquette) : bordure, retraits, numéro pour le dessiner d'un bloc */
typedef struct { uint32_t bc; uint16_t grp; uint8_t bw, pl, pr, pv; } deco_t;
/* élément ouvert : son style et l'état de mise en page à restaurer à sa fermeture */
typedef struct {
    char tag[12];
    css_style_t st;
    int disp;                       /* affichage retenu (les enfants d'un conteneur flex passent en ligne) */
    bool blocky;
    int left, right, indent, link, list_depth;
    bool link_css, no_ul;
    uint32_t inline_bg, cur_bg; int inline_rad;
    int box, mb, pb;                /* run du fond (ou -1), marge et retrait du bas */
    /* conteneur en colonnes (rangée flex ou grille) */
    int ncols, col, rang_y, rang_bas, cg, cd;       /* rangée en cours ; bords du contenu */
    short cx[CSS_MAX_COLS], cw[CSS_MAX_COLS];
    int ecart;
    int occupe;                     /* cet élément est posé dans une colonne : nombre de colonnes prises (0 : non) */
    short enfant[8]; int nenfants, y0;      /* rangée flex : début de chaque enfant, pour centrer ou espacer */
    deco_t deco; int marge_fin;
} frame_t;

typedef struct {
    browser_t *b;
    int left, right, x, y, indent;
    int line_first;          /* premier run de la ligne courante */
    bool space, line_empty;
    int gap;                 /* espace vertical déjà ajouté (évite les doublons) */
    int link; bool link_css, no_ul;
    int list_n[8]; int list_depth;
    char word[512]; int wlen;
    frame_t *fr; css_node_t *nodes; int depth;
    css_style_t root;
    const css_style_t *st;   /* style courant (élément ouvert le plus récent) */
    uint32_t inline_bg, cur_bg; int inline_rad;
    int vw;
    int form, nform, nchamp;              /* formulaire en cours (-1 : aucun), nombre de formulaires et de cases */
    deco_t deco; uint16_t ngrp;
} lay_t;

static int cur_font(lay_t *L) {
    const css_style_t *s = L->st;
    if (s->mono || s->pre) return F_MONO;
    if (s->font_px >= 26) return F_H1;
    if (s->font_px >= 19) return F_H2;
    if (s->weight >= 600) return F_BOLD;
    return F_UI;
}

static int pool_add(browser_t *b, const char *s, int n) {
    if (b->pool_len + n + 1 > b->pool_cap) {
        int nc = b->pool_cap ? b->pool_cap * 2 : 65536;
        while (nc < b->pool_len + n + 1) nc *= 2;
        char *np = kmalloc(nc);
        if (b->pool) { memcpy(np, b->pool, b->pool_len); kfree(b->pool); }
        b->pool = np; b->pool_cap = nc;
    }
    int off = b->pool_len;
    memcpy(b->pool + off, s, n);
    b->pool[off + n] = 0;
    b->pool_len += n + 1;
    return off;
}

static run_t *run_add(browser_t *b) {
    if (b->nruns == b->cap_runs) {
        int nc = b->cap_runs ? b->cap_runs * 2 : 1024;
        run_t *nr = kmalloc(nc * sizeof *nr);
        if (b->runs) { memcpy(nr, b->runs, b->nruns * sizeof *nr); kfree(b->runs); }
        b->runs = nr; b->cap_runs = nc;
    }
    run_t *r = &b->runs[b->nruns++];
    memset(r, 0, sizeof *r);
    return r;
}

static void finish_line(lay_t *L) {
    browser_t *b = L->b;
    int asc = 0, desc = 0, maxx = 0;
    for (int i = L->line_first; i < b->nruns; i++) {
        run_t *r = &b->runs[i];
        if (r->font == F_BOX) continue;
        if (r->font == F_IMG || r->font == F_VIDEO || r->font == F_FIELD) { if (r->h > asc) asc = r->h; if (r->x + r->w > maxx) maxx = r->x + r->w; continue; }
        if (r->font >= F_BULLET) continue;
        const font_t *f = fnt(r->font);
        int pv = (r->bg >> 24) >= 16 || r->bw[0] ? r->bw[2] : 0;
        if (f->ascent + pv > asc) asc = f->ascent + pv;
        if (f->height - f->ascent + pv > desc) desc = f->height - f->ascent + pv;
        if (L->st->align) { int e = r->x + text_width(f, b->pool + r->off); if (e > maxx) maxx = e; }
    }
    int h = asc + desc;
    if (!h) h = fnt(cur_font(L))->height;
    int shift = 0;                                  /* text-align: center / right */
    if (L->st->align && maxx > 0 && maxx < L->right) shift = L->st->align == 1 ? (L->right - maxx) / 2 : L->right - maxx;
    for (int i = L->line_first; i < b->nruns; i++) {
        run_t *r = &b->runs[i];
        if (r->font == F_BOX) continue;
        if (r->font == F_BULLET) r->y = L->y + asc * 6 / 10;
        else if (r->font == F_IMG || r->font == F_VIDEO || r->font == F_FIELD) r->y = L->y + asc - r->h;
        else if (r->font != F_HR) r->y = L->y + asc - fnt(r->font)->ascent;
        if (shift && r->font != F_HR) r->x += shift;
    }
    int air = 0;
    if (L->st->interligne > 120) { air = fnt(cur_font(L))->height * (L->st->interligne - 120) / 100; if (air > 14) air = 14; }
    L->y += h + 4 + air;
    L->line_first = b->nruns;
}

static void newline(lay_t *L, bool force) {
    if (L->line_empty && !force) return;
    finish_line(L);
    L->x = L->left + L->indent;
    L->line_empty = true;
    L->space = false;
    L->gap = 0;
}

static void vgap(lay_t *L, int g) {
    newline(L, false);
    if (L->gap < g) { L->y += g - L->gap; L->gap = g; }
}

static int lum(uint32_t c) { return (int)(((c >> 16) & 255) * 3 + ((c >> 8) & 255) * 6 + (c & 255)) / 10; }

/* ajoute un mot ; forced = couleur imposée (0 : couleur du style, ou des liens) */
static void emit(lay_t *L, const char *s, int n, uint32_t forced) {
    if (!n) return;
    browser_t *b = L->b;
    int f = cur_font(L);
    char tmp[512]; memcpy(tmp, s, n); tmp[n] = 0;
    int w = text_width(fnt(f), tmp);
    int sp = L->space && !L->line_empty ? fnt(f)->glyphs[0].adv : 0;
    if (!L->st->pre && !L->line_empty && L->x + sp + w > L->right) { newline(L, false); sp = 0; }
    L->x += sp;
    uint32_t col = forced ? forced : (L->link >= 0 && !L->link_css ? LINK : L->st->color);
    /* texte illisible (même teinte que le fond, ou fond en image que BTOS ne dessine pas) : on corrige */
    uint32_t bg = (L->inline_bg >> 24) >= 128 ? L->inline_bg : L->cur_bg;
    int d = lum(col) - lum(bg);
    if ((d < 0 ? -d : d) < 60 || (col >> 24) < 60) col = lum(bg) > 140 ? INK : RGB(245, 245, 245);
    run_t *r = run_add(b);
    r->x = L->x; r->y = L->y; r->off = pool_add(b, s, n); r->len = n; r->font = f;
    r->color = col; r->link = L->link;
    r->bg = L->inline_bg; r->radius = L->inline_rad; r->flags = L->link >= 0 && L->no_ul ? RF_NOUL : 0;
    if ((r->bg >> 24) >= 16 || L->deco.bw) {
        r->bw[0] = L->deco.bw; r->bw[1] = L->deco.grp ? L->deco.pl : 5; r->bw[2] = L->deco.grp ? L->deco.pv : 3; r->bw[3] = L->deco.grp ? L->deco.pr : 5;
        r->bc[0] = L->deco.bc; r->w = L->deco.grp;
    }
    L->x += w;
    L->line_empty = false; L->space = false; L->gap = 0;
}

static void flush_word(lay_t *L) {
    if (L->wlen) { emit(L, L->word, L->wlen, 0); L->wlen = 0; }
}

static void put_cp(lay_t *L, int cp) {
    if (L->wlen > 500) flush_word(L);
    if (L->st->upper) {                                   /* text-transform: uppercase */
        if (cp >= 'a' && cp <= 'z') cp -= 32;
        else if (cp >= 0xE0 && cp <= 0xFE && cp != 0xF7) cp -= 32;
    }
    if (cp == 0xA4) cp = 0x20AC;
    if (cp > 255) {
        const char *rep = "?";
        if (cp == 0x2019 || cp == 0x2018) rep = "'";
        else if (cp == 0x201C || cp == 0x201D) rep = "\"";
        else if (cp == 0x2013 || cp == 0x2014) rep = "-";
        else if (cp == 0x2026) rep = "...";
        else if (cp == 0x153) rep = "oe";
        else if (cp == 0x152) rep = "OE";
        else if (cp == 0x2022) rep = "\xc2\xb7";
        else if (cp == 0x20AC) rep = "EUR";
        else if (cp == 0x2192) rep = "->";
        int n = strlen(rep); memcpy(L->word + L->wlen, rep, n); L->wlen += n;
        return;
    }
    if (cp < 0x80) L->word[L->wlen++] = cp;
    else { L->word[L->wlen++] = 0xC0 | (cp >> 6); L->word[L->wlen++] = 0x80 | (cp & 0x3F); }
}

static int entity(const char **pp) {
    const char *p = *pp + 1;
    static const struct { const char *n; int cp; } ents[] = {
        {"amp",'&'},{"lt",'<'},{"gt",'>'},{"quot",'"'},{"apos",'\''},{"nbsp",' '},{"eacute",0xE9},{"egrave",0xE8},
        {"ecirc",0xEA},{"euml",0xEB},{"agrave",0xE0},{"acirc",0xE2},{"ccedil",0xE7},{"ugrave",0xF9},{"ucirc",0xFB},
        {"ocirc",0xF4},{"icirc",0xEE},{"iuml",0xEF},{"Eacute",0xC9},{"Agrave",0xC0},{"copy",0xA9},{"reg",0xAE},
        {"laquo",0xAB},{"raquo",0xBB},{"middot",0xB7},{"deg",0xB0},{"hellip",0x2026},{"mdash",0x2014},{"ndash",0x2013},
        {"rsquo",0x2019},{"lsquo",0x2018},{"ldquo",0x201C},{"rdquo",0x201D},{"euro",0x20AC},{"bull",0x2022},{"times",0xD7},
        {"uuml",0xFC},{"ouml",0xF6},{"auml",0xE4},{"szlig",0xDF},{"ntilde",0xF1},{"rarr",0x2192},
    };
    if (*p == '#') {
        p++;
        int v = 0, hex = (*p == 'x' || *p == 'X');
        if (hex) p++;
        while ((*p >= '0' && *p <= '9') || (hex && ((*p | 32) >= 'a' && (*p | 32) <= 'f'))) {
            v = v * (hex ? 16 : 10) + (*p <= '9' ? *p - '0' : (*p | 32) - 'a' + 10); p++;
        }
        if (*p == ';') p++;
        *pp = p;
        return v ? v : '?';
    }
    for (unsigned i = 0; i < sizeof ents / sizeof *ents; i++) {
        int l = strlen(ents[i].n);
        if (!strncmp(p, ents[i].n, l) && p[l] == ';') { *pp = p + l + 1; return ents[i].cp; }
    }
    *pp += 1;
    return '&';
}

/* lit un attribut (href, alt…) dans le texte d'une balise */
static bool attr(const char *tag, int tlen, const char *name, char *out, int max) {
    int nl = strlen(name);
    for (int i = 0; i + nl < tlen; i++) {
        if (strnicmp(tag + i, name, nl) || (i && tag[i - 1] != ' ' && tag[i - 1] != '\n' && tag[i - 1] != '\t')) continue;
        int j = i + nl;
        while (j < tlen && tag[j] == ' ') j++;
        if (j >= tlen || tag[j] != '=') continue;
        j++;
        while (j < tlen && tag[j] == ' ') j++;
        char q = (tag[j] == '"' || tag[j] == '\'') ? tag[j++] : 0;
        int n = 0;
        while (j < tlen && n < max - 1 && (q ? tag[j] != q : (tag[j] != ' ' && tag[j] != '>'))) {
            if (tag[j] == '&') {                       /* entités : &amp; &#039; &eacute;… */
                const char *ep = tag + j;
                int cp = entity(&ep);
                j = (int)(ep - tag);
                if (cp < 0x80) out[n++] = cp;
                else if (cp < 0x800 && n < max - 2) { out[n++] = 0xC0 | (cp >> 6); out[n++] = 0x80 | (cp & 0x3F); }
                else if (n < max - 3) { out[n++] = 0xE0 | (cp >> 12); out[n++] = 0x80 | ((cp >> 6) & 0x3F); out[n++] = 0x80 | (cp & 0x3F); }
                continue;
            }
            out[n++] = tag[j++];
        }
        out[n] = 0;
        return true;
    }
    return false;
}

static bool is(const char *name, const char *t) { return !stricmp(name, t); }

static bool url_resolve(const char *base, const char *href, char *out, int max);
static int img_register(browser_t *b, const char *src) {
    char u[URL_MAX];
    if (!url_resolve(b->url, src, u, sizeof u)) return -1;
    for (int i = 0; i < b->nimgs; i++) if (!strcmp(b->imgs[i].url, u)) return i;
    if (b->nimgs >= MAX_IMGS) return -1;
    img_t *im = &b->imgs[b->nimgs];
    strncpy(im->url, u, sizeof im->url);
    im->state = IMG_WAIT; im->px = 0; im->nw = im->nh = 0;
    return b->nimgs++;
}

/* attribut sans valeur (« hidden ») : on parcourt vraiment les attributs, pour ne pas le confondre avec class="hidden" */
static bool has_flag(const char *tag, int tlen, const char *name) {
    int nl = strlen(name), i = 0;
    while (i < tlen) {
        while (i < tlen && (tag[i] == ' ' || tag[i] == '\n' || tag[i] == '\t' || tag[i] == '\r' || tag[i] == '/')) i++;
        int s = i;
        while (i < tlen && tag[i] != '=' && tag[i] != ' ' && tag[i] != '\n' && tag[i] != '\t' && tag[i] != '>' && tag[i] != '/') i++;
        if (i - s == nl && !strnicmp(tag + s, name, nl)) return true;
        while (i < tlen && tag[i] == ' ') i++;
        if (i < tlen && tag[i] == '=') {
            i++;
            while (i < tlen && tag[i] == ' ') i++;
            if (i < tlen && (tag[i] == '"' || tag[i] == '\'')) { char q = tag[i++]; while (i < tlen && tag[i] != q) i++; i++; }
            else while (i < tlen && tag[i] != ' ' && tag[i] != '>') i++;
        }
        if (i == s) i++;
    }
    return false;
}

static bool is_alnum(char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-'; }

/* saute le contenu d'un élément masqué ; renvoie la position après </nom>, ou 0 si elle est introuvable */
static const char *skip_elem(const char *p, const char *end, const char *name) {
    int nl = strlen(name), d = 1;
    while (p < end) {
        if (*p != '<') { p++; continue; }
        if (end - p > 4 && !strncmp(p, "<!--", 4)) { const char *e = p + 4; while (e + 3 <= end && strncmp(e, "-->", 3)) e++; p = e + 3; continue; }
        if (end - p > 7 && !strnicmp(p, "<script", 7) && !is_alnum(p[7]) && strcmp(name, "script")) {
            p += 7; while (p + 9 <= end && strnicmp(p, "</script", 8)) p++;
            continue;
        }
        bool cl = p + 1 < end && p[1] == '/';
        const char *t = p + 1 + cl;
        if (end - t > nl && !strnicmp(t, name, nl) && !is_alnum(t[nl])) {
            if (cl) d--;
            else {
                const char *e = t; while (e < end && *e != '>') e++;
                if (e > t && e[-1] != '/') d++;
            }
            if (!d) { while (p < end && *p != '>') p++; return p < end ? p + 1 : end; }
        }
        p++;
    }
    return 0;
}

/* bloc sans texte (flèche, icône, espaceur) : on le traite en ligne pour ne pas casser la ligne */
static bool empty_elem(const char *p, const char *end, const char *name) {
    int nl = strlen(name), d = 1;
    const char *lim = end - p > 400 ? p + 400 : end;
    while (p < lim) {
        if (*p == '<') {
            bool cl = p + 1 < lim && p[1] == '/';
            const char *t = p + 1 + cl;
            if (lim - t > nl && !strnicmp(t, name, nl) && !is_alnum(t[nl])) { d += cl ? -1 : 1; if (!d) return true; }
            if (!cl && lim - t > 3 && (!strnicmp(t, "img", 3) || !strnicmp(t, "input", 5) || !strnicmp(t, "br", 2))) return false;
            while (p < lim && *p != '>') p++;
            p++;
            continue;
        }
        if (*p == '&' && lim - p > 6 && !strncmp(p, "&nbsp;", 6)) { p += 6; continue; }
        if (*p != ' ' && *p != '\n' && *p != '\t' && *p != '\r') return false;
        p++;
    }
    return false;
}

static bool in_list(const char *n, const char *const *l) { for (; *l; l++) if (!strcmp(n, *l)) return true; return false; }
static const char *const void_tags[] = { "br", "hr", "img", "input", "meta", "link", "wbr", "area", "base", "col", "embed",
                                         "param", "source", "track", "keygen", 0 };
static const char *const closes_p[] = { "p", "div", "ul", "ol", "dl", "h1", "h2", "h3", "h4", "h5", "h6", "table", "pre",
    "blockquote", "section", "article", "header", "footer", "nav", "main", "aside", "form", "hr", "figure", "address",
    "fieldset", "details", "menu", 0 };

static css_sheet_t *ua_sheet;
static const css_sheet_t *sheet_of(browser_t *b) {
    if (b->css) return b->css;
    if (!ua_sheet) ua_sheet = css_new();
    return ua_sheet;
}

static void vgap(lay_t *L, int g);
/* ferme l'élément ouvert le plus récent */
/* justify-content d'une rangée tenant sur une ligne : centrer, pousser à droite ou espacer */
static void repartir(lay_t *L, frame_t *f) {
    browser_t *b = L->b;
    newline(L, false);
    int debut = f->enfant[0], maxx = 0, haut = 1 << 30, bas = -1;
    if (L->y - f->y0 > 90 || debut >= b->nruns) return;              /* plusieurs lignes : on laisse */
    for (int i = debut; i < b->nruns; i++) {
        run_t *r = &b->runs[i];
        if (r->font >= F_FIELD) continue;
        if (r->y < haut) haut = r->y;
        if (r->y > bas) bas = r->y;
    }
    if (bas - haut > 14) return;                                     /* les enfants sont l'un sous l'autre */
    for (int i = debut; i < b->nruns; i++) {
        run_t *r = &b->runs[i];
        if (r->font == F_BOX || r->font == F_HR || r->font == F_BULLET) continue;
        int fin = r->x + (r->font < F_BULLET && r->font < F_FIELD ? text_width(fnt(r->font), b->pool + r->off) + r->bw[3] : r->w);
        if (fin > maxx) maxx = fin;
    }
    int libre = L->right - maxx;
    if (libre < 6) return;
    int n = f->nenfants;
    for (int k = 0; k < n; k++) {
        int a = f->enfant[k], z = k + 1 < n ? f->enfant[k + 1] : b->nruns;
        int d = f->st.justify == 1 ? libre / 2 : f->st.justify == 3 ? libre : f->st.justify == 2 ? (n > 1 ? libre * k / (n - 1) : 0)
                : libre * (2 * k + 1) / (2 * n);
        for (int i = a; i < z; i++) b->runs[i].x += d;
    }
}

static void pop_frame(lay_t *L) {
    frame_t *f = &L->fr[L->depth - 1];
    if (f->nenfants && f->st.justify) repartir(L, f);
    browser_t *b = L->b;
    flush_word(L);
    if (f->blocky) {
        newline(L, false);
        if (f->ncols && f->rang_bas > L->y) L->y = f->rang_bas;          /* la plus haute colonne fait la hauteur */
        L->y += f->pb;
        if (f->box >= 0) b->runs[f->box].h = L->y - b->runs[f->box].y;
        if (f->pb || f->box >= 0) L->gap = 0;
        L->left = f->left; L->right = f->right; L->indent = f->indent;
        L->x = L->left + L->indent;
    }
    if (!f->blocky) {
        if (L->deco.grp != f->deco.grp) L->x += L->deco.pr;          /* le retrait de droite du bouton */
        if (f->marge_fin) { L->x += f->marge_fin; L->space = false; }
    }
    L->link = f->link; L->link_css = f->link_css; L->no_ul = f->no_ul;
    L->inline_bg = f->inline_bg; L->inline_rad = f->inline_rad; L->cur_bg = f->cur_bg;
    L->deco = f->deco;
    L->list_depth = f->list_depth;
    if (f->disp == CSS_D_INLINE_BLOCK && !L->line_empty) L->space = true;
    int mb = f->blocky ? f->mb : -1;
    L->depth--;
    L->st = L->depth ? &L->fr[L->depth - 1].st : &L->root;
    int occupe = f->occupe;
    if (mb >= 0) vgap(L, mb);
    if (occupe && L->depth) {                       /* colonne terminée : on revient aux bords du conteneur */
        frame_t *par = &L->fr[L->depth - 1];
        if (L->y > par->rang_bas) par->rang_bas = L->y;
        par->col += occupe;
        L->left = par->cg; L->right = par->cd; L->indent = 0; L->x = L->left;
        L->y = par->rang_bas; L->gap = 0;
    }
}

/* ferme jusqu'à l'élément « name » (sauf si l'on rencontre d'abord l'un des « stops ») */
static void close_to(lay_t *L, const char *name, const char *const *stops) {
    for (int i = L->depth - 1; i >= 0; i--) {
        if (!strcmp(L->fr[i].tag, name)) { while (L->depth > i) pop_frame(L); return; }
        if (stops && in_list(L->fr[i].tag, stops)) return;
    }
}

/* balises fermées implicitement par HTML (<li> suivant, <p> suivi d'un bloc…) */
static void implicit_close(lay_t *L, const char *n) {
    static const char *const s_li[] = { "ul", "ol", "menu", 0 };
    static const char *const s_cell[] = { "tr", "table", 0 };
    static const char *const s_tr[] = { "table", 0 };
    static const char *const s_dl[] = { "dl", 0 };
    static const char *const s_p[] = { "div", "section", "article", "li", "td", "th", "body", "blockquote", "main", "header",
                                       "footer", "nav", "aside", "form", "button", "table", 0 };
    if (!strcmp(n, "li")) close_to(L, "li", s_li);
    else if (!strcmp(n, "td") || !strcmp(n, "th")) { close_to(L, "td", s_cell); close_to(L, "th", s_cell); }
    else if (!strcmp(n, "tr")) close_to(L, "tr", s_tr);
    else if (!strcmp(n, "dt") || !strcmp(n, "dd")) { close_to(L, "dt", s_dl); close_to(L, "dd", s_dl); }
    if (in_list(n, closes_p)) close_to(L, "p", s_p);
}

static int clampi(int v, int a, int z) { return v < a ? a : v > z ? z : v; }

/* ajoute une adresse de lien à la page ; renvoie son numéro, ou -1 */
static int lien_ajouter(browser_t *b, const char *href) {
    if (b->nlinks >= 4000) return -1;
    if (b->nlinks == b->cap_links) {
        int nc = b->cap_links ? b->cap_links * 2 : 128;
        char **nl = kmalloc(nc * sizeof *nl);
        if (b->links) { memcpy(nl, b->links, b->nlinks * sizeof *nl); kfree(b->links); }
        b->links = nl; b->cap_links = nc;
    }
    b->links[b->nlinks] = kmalloc(strlen(href) + 1);
    strcpy(b->links[b->nlinks], href);
    return b->nlinks++;
}

/* case de saisie (ou champ caché) : la place dans la page et retient sa valeur d'une mise en forme à l'autre */
static void poser_champ(lay_t *L, const char *tag, int tlen, const char *type, int largeur_css) {
    browser_t *b = L->b;
    int i = L->nchamp;
    if (i >= MAX_CHAMPS) return;
    L->nchamp++;
    champ_t *c = &b->champs[i];
    if (i >= b->nchamps) {
        memset(c, 0, sizeof *c);
        attr(tag, tlen, "name", c->nom, sizeof c->nom);
        attr(tag, tlen, "value", c->val, sizeof c->val);
        if (!attr(tag, tlen, "placeholder", c->aide, sizeof c->aide)) attr(tag, tlen, "aria-label", c->aide, sizeof c->aide);
        c->cache = !strnicmp(type, "hidden", 7);
        c->secret = !strnicmp(type, "password", 9);
        c->form = L->form;
        char num[8];
        c->js = -1;
        if (attr(tag, tlen, "data-btchamp", num, sizeof num)) { int v = 0; for (char *p = num; *p >= '0' && *p <= '9'; p++) v = v * 10 + *p - '0'; c->js = v; }
        b->nchamps = i + 1;
    }
    if (c->cache) return;
    int maxw = L->right - L->left - L->indent, w = largeur_css > 60 ? largeur_css : 280;
    if (w > maxw) w = maxw;
    if (w < 40) return;
    if (!L->line_empty && L->x + w > L->right) newline(L, false);
    else if (L->space && !L->line_empty) L->x += 6;
    run_t *r = run_add(b);
    r->x = L->x; r->y = L->y; r->w = w; r->h = 28; r->font = F_FIELD; r->off = i; r->len = 0; r->link = -1;
    L->x += w;
    L->line_empty = false; L->space = true; L->gap = 0;
}

/* Une rangée flex contient-elle de vraies colonnes (du texte, des images), ou seulement quelques mots côte à
 * côte (un menu) ? On regarde ses enfants directs, en ignorant ceux que le style masque. */
typedef struct { int n; int fixe[CSS_MAX_COLS], grow[CSS_MAX_COLS]; int gros, habille; } enfants_t;

static void compter_enfants(lay_t *L, const css_sheet_t *sheet, const char *p, const char *end, int largeur,
                            const css_style_t *conteneur, enfants_t *e) {
    memset(e, 0, sizeof *e);
    int prof = 0, texte = 0, compte = -1;
    if (L->depth >= MAXD - 1) return;            /* les enfants sont posés au cran L->depth, juste sous le conteneur */
    const char *lim = end - p > 60000 ? p + 60000 : end;          /* les très gros blocs suffisent à décider */
    while (p < lim) {
        if (*p != '<') { if ((uint8_t)*p > ' ' && compte >= 0) texte++; p++; continue; }
        if (lim - p > 4 && !strncmp(p, "<!--", 4)) { p += 4; while (p + 3 <= lim && strncmp(p, "-->", 3)) p++; p += 3; continue; }
        const char *s = p + 1;
        bool fin = *s == '/';
        if (fin) s++;
        char nom[16]; int n = 0;
        while (s < lim && (is_alnum(*s) || *s == '-') && n < 15) { char c = *s++; nom[n++] = c >= 'A' && c <= 'Z' ? c + 32 : c; }
        nom[n] = 0;
        while (s < lim && (is_alnum(*s) || *s == '-')) s++;
        const char *tag = s;
        char q = 0;
        while (s < lim && (q || *s != '>')) { if (*s == '"' || *s == '\'') q = q == *s ? 0 : (q ? q : *s); s++; }
        int tlen = (int)(s - tag);
        p = s < lim ? s + 1 : lim;
        if (!n) continue;
        if (!fin && (is(nom, "script") || is(nom, "style") || is(nom, "template") || is(nom, "svg") || is(nom, "noscript"))) {
            const char *apres = skip_elem(p, end, nom);
            p = apres ? apres : lim;
            continue;
        }
        bool vide = in_list(nom, void_tags) || (tlen && tag[tlen - 1] == '/');
        if (fin) {
            if (!prof) break;                                     /* fin du conteneur */
            prof--;
            if (!prof && compte >= 0) { if (texte > 50) e->gros++; compte = -1; }
            continue;
        }
        if (compte >= 0 && is(nom, "img")) texte += 40;
        if (!prof) {                                              /* un enfant direct : est-il visible ? */
            char id[64] = "", cls[300] = "", sty[200] = "";
            attr(tag, tlen, "id", id, sizeof id);
            attr(tag, tlen, "class", cls, sizeof cls);
            attr(tag, tlen, "style", sty, sizeof sty);
            css_style_t st;
            css_node(&L->nodes[L->depth], nom, id, cls);
            css_node_attrs(&L->nodes[L->depth], tag, tlen);
            css_compute(sheet, L->nodes, L->depth, sty, conteneur, largeur, L->vw, &st);
            bool cache = st.hide || st.invisible || st.hors_flux || has_flag(tag, tlen, "hidden") || is(nom, "input")
                         || is(nom, "br") || is(nom, "meta") || is(nom, "link");
            if (!cache) {
                if (e->n < CSS_MAX_COLS) {
                    e->fixe[e->n] = st.basis > 0 ? st.basis : st.width > 0 ? st.width : 0;
                    e->grow[e->n] = st.grow;
                }
                if (is(nom, "div") || is(nom, "section") || is(nom, "article") || is(nom, "aside"))
                    if (st.grow > 0 || (st.bg >> 24) >= 16 || st.bord[0] || st.bord[3] || st.ombre) e->habille++;
                compte = e->n++;
                texte = 0;
                if (vide) { if (is(nom, "img")) e->gros++; compte = -1; }
            }
        }
        if (!vide) prof++;
    }
}

/* choisit les colonnes d'un conteneur qui vient d'être ouvert (f->ncols = 0 : pas de colonnes) */
static void preparer_colonnes(lay_t *L, const css_sheet_t *sheet, frame_t *f, const char *p, const char *end) {
    int W = L->right - L->left, n = 0, px[CSS_MAX_COLS], part[CSS_MAX_COLS];
    int ecart = f->st.gap ? f->st.gap : 12;
    if (W < 300) return;
    if (f->st.display == CSS_D_GRID) {
        n = f->st.grid_n;
        for (int i = 0; i < n; i++) { px[i] = f->st.grid_px[i]; part[i] = f->st.grid_fr[i]; }
    } else {
        if (f->st.display != CSS_D_FLEX || f->st.flex_col) return;
        enfants_t e;
        compter_enfants(L, sheet, p, end, W, &f->st, &e);
        if (e.n < 2 || (e.gros < 1 && e.habille < 2)) return;  /* un menu : on le laisse en ligne */
        if (e.n > CSS_MAX_COLS) {                             /* des cartes qui passent à la ligne */
            if (!f->st.flex_wrap) return;
            int base = e.fixe[0] >= 120 ? e.fixe[0] : 240;
            n = (W + ecart) / (base + ecart);
            if (n > CSS_MAX_COLS) n = CSS_MAX_COLS;
            for (int i = 0; i < n; i++) { px[i] = 0; part[i] = 100; }
        } else {
            n = e.n;
            for (int i = 0; i < n; i++) {
                px[i] = e.fixe[i] > 0 && e.fixe[i] < W ? e.fixe[i] : 0;
                part[i] = px[i] ? 0 : e.grow[i] ? e.grow[i] * 100 : 100;
            }
        }
    }
    if (n < 2) return;
    /* les largeurs fixes d'abord, le reste se partage ; trop étroit : on reste l'un sous l'autre */
    int libre = W - ecart * (n - 1), parts = 0;
    for (int i = 0; i < n; i++) { if (px[i]) libre -= px[i]; else parts += part[i] ? part[i] : 100; }
    if (libre < 0 || (parts && libre < 90)) {
        if (n > 3) return;
        libre = W - ecart * (n - 1); parts = 100 * n;
        for (int i = 0; i < n; i++) { px[i] = 0; part[i] = 100; }
    }
    int x = L->left;
    for (int i = 0; i < n; i++) {
        int w = px[i] ? px[i] : (int)((long)libre * (part[i] ? part[i] : 100) / parts);
        if (w < 90) return;
        f->cx[i] = x; f->cw[i] = w;
        x += w + ecart;
    }
    f->ncols = n; f->col = 0; f->ecart = ecart;
    f->cg = L->left; f->cd = L->right;
    f->rang_y = f->rang_bas = L->y;
}

static void layout(browser_t *b, int width) {
    if (b->yt) {                                    /* la vue YouTube a sa propre mise en page */
        b->nruns = 0; b->pool_len = 0;
        for (int i = 0; i < b->nlinks; i++) kfree(b->links[i]);
        b->nlinks = 0; b->hover_link = -1;
        b->laid_w = width;
        return;
    }
    b->nruns = 0; b->pool_len = 0;
    for (int i = 0; i < b->nlinks; i++) kfree(b->links[i]);
    b->nlinks = 0;
    b->title[0] = 0;
    b->page_bg = 0;
    const css_sheet_t *sheet = sheet_of(b);
    if (b->lecture) {
        static css_sheet_t *lect;
        if (!lect) {
            static const char regles[] = "nav,header,footer,aside,button,iframe,[role=navigation],[role=banner],[role=complementary],"
                                         "[role=dialog],[aria-hidden=true]{display:none}";
            lect = css_new();
            css_parse(lect, regles, sizeof regles - 1);
        }
        sheet = lect;
    }
    lay_t L; memset(&L, 0, sizeof L);
    L.b = b; L.left = 28; L.right = width - 28; L.x = L.left; L.y = 22; L.form = -1;
    L.line_empty = true; L.link = -1;
    L.fr = kmalloc(MAXD * sizeof *L.fr);
    L.nodes = kmalloc(MAXD * sizeof *L.nodes);
    css_root_style(&L.root, INK);
    L.st = &L.root;
    L.cur_bg = RGB(255, 255, 255);
    L.vw = width;
    bool in_title = false, in_head = false;
    int tl = 0;
    const char *p = b->html, *end = b->html + b->html_len;
    while (p < end && *p) {
        if (*p == '<') {
            if (!strncmp(p, "<!--", 4)) { const char *e = p + 4; while (e + 3 <= end && strncmp(e, "-->", 3)) e++; p = e + 3; continue; }
            const char *s = p + 1;
            bool close = *s == '/';
            if (close) s++;
            if (!((*s | 32) >= 'a' && (*s | 32) <= 'z') && *s != '!') { put_cp(&L, '<'); p++; continue; }
            char name[16]; int n = 0;
            while (s < end && (((*s | 32) >= 'a' && (*s | 32) <= 'z') || (*s >= '0' && *s <= '9') || *s == '!' || *s == '-') && n < 15)
                { char c = *s++; name[n++] = (c >= 'A' && c <= 'Z') ? c + 32 : c; }
            name[n] = 0;
            while (s < end && is_alnum(*s)) s++;           /* nom trop long (éléments personnalisés) */
            const char *tag = s; const char *e = s;
            char q = 0;
            while (e < end && (q || *e != '>')) { if (*e == '"' || *e == '\'') q = q == *e ? 0 : (q ? q : *e); e++; }
            int tlen = e - tag;
            p = e < end ? e + 1 : end;

            /* <template> : le « shadow DOM » déclaratif est affiché, comme dans un navigateur ; le reste est ignoré,
             * en comptant les imbrications */
            if (is(name, "template")) {
                if (!close && !has_flag(tag, tlen, "shadowrootmode") && !has_flag(tag, tlen, "shadowroot")) {
                    const char *q2 = skip_elem(p, end, "template");
                    p = q2 ? q2 : end;
                }
                continue;
            }
            /* balises dont le contenu est ignoré */
            if (!close && (is(name, "script") || is(name, "style") || is(name, "svg") || is(name, "math"))) {
                char endtag[24]; snprintf(endtag, sizeof endtag, "</%s", name);
                int el = strlen(endtag);
                while (p < end && strnicmp(p, endtag, el)) p++;
                while (p < end && *p != '>') p++;
                if (p < end) p++;
                continue;
            }
            if (is(name, "title")) { in_title = !close; continue; }
            if (is(name, "head")) { in_head = !close; continue; }
            if (is(name, "body")) in_head = false;
            if (in_head || name[0] == '!') continue;
            flush_word(&L);
            if (close) {
                if (is(name, "br")) { if (L.line_empty) L.y += fnt(cur_font(&L))->height + 4; newline(&L, false); continue; }
                if (is(name, "form")) L.form = -1;
                close_to(&L, name, 0);
                continue;
            }

            /* ---- ouverture d'un élément : style calculé par le moteur CSS */
            bool vd = in_list(name, void_tags) || (tlen && tag[tlen - 1] == '/' && !is(name, "a") && !is(name, "div"));
            implicit_close(&L, name);
            char id[64] = "", cls[300] = "", sty[1400] = "";
            attr(tag, tlen, "id", id, sizeof id);
            attr(tag, tlen, "class", cls, sizeof cls);
            {                                               /* anciens attributs de présentation */
                char a[64]; int k = 0;
                if (attr(tag, tlen, "bgcolor", a, sizeof a)) k += snprintf(sty + k, sizeof sty - k, "background-color:%s;", a);
                if (is(name, "font") && attr(tag, tlen, "color", a, sizeof a)) k += snprintf(sty + k, sizeof sty - k, "color:%s;", a);
                if (!is(name, "img") && attr(tag, tlen, "align", a, sizeof a)) k += snprintf(sty + k, sizeof sty - k, "text-align:%s;", a);
                char st2[1200];
                if (attr(tag, tlen, "style", st2, sizeof st2)) snprintf(sty + k, sizeof sty - k, "%s", st2);
            }
            bool room = L.depth < MAXD - 1;
            css_style_t st;
            if (room) {
                css_node(&L.nodes[L.depth], name, id, cls);
                css_node_attrs(&L.nodes[L.depth], tag, tlen);
                css_compute(sheet, L.nodes, L.depth, sty, L.st, L.right - L.left - L.indent, L.vw, &st);
            } else st = *L.st;
            if (is(name, "noscript") && !b->montrer_noscript) st.hide = true;
            /* polices d'icônes : leur « texte » est le nom du dessin (« chevron_right »), qu'on ne sait pas dessiner */
            if ((is(name, "i") || is(name, "span")) && (strstr(cls, "material-icons") || strstr(cls, "material-symbols") ||
                strstr(cls, "ui-icons") || strstr(cls, "google-symbols"))) st.hide = true;
            bool root_el = is(name, "html") || is(name, "body");
            if (!root_el && (st.hide || st.invisible || has_flag(tag, tlen, "hidden"))) {      /* élément masqué */
                if (!vd) { const char *q2 = skip_elem(p, end, name); if (q2) p = q2; }
                continue;
            }

            if (is(name, "br")) { if (L.line_empty) L.y += fnt(cur_font(&L))->height + 4; newline(&L, false); continue; }
            if (is(name, "hr")) {
                vgap(&L, 8);
                run_t *r = run_add(b); r->x = L.left + L.indent; r->y = L.y; r->len = L.right - L.left - L.indent; r->font = F_HR; r->link = -1;
                if (st.bord[0]) { r->bw[0] = st.bord[0]; r->bc[0] = st.bordc[0]; }
                L.y += 10; L.gap = 10;
                continue;
            }
            if (is(name, "img")) {
                char alt[120] = "", src[URL_MAX] = "", ws[12] = "", hs[12] = "";
                attr(tag, tlen, "alt", alt, sizeof alt);
                attr(tag, tlen, "src", src, sizeof src);
                attr(tag, tlen, "width", ws, sizeof ws);
                attr(tag, tlen, "height", hs, sizeof hs);
                int dw = 0, dh = 0;
                for (char *c = ws; *c >= '0' && *c <= '9'; c++) dw = dw * 10 + *c - '0';
                for (char *c = hs; *c >= '0' && *c <= '9'; c++) dh = dh * 10 + *c - '0';
                if (st.width > 0 && !dw) dw = st.width;
                int idx = src[0] ? img_register(b, src) : -1;
                img_t *im = idx >= 0 ? &b->imgs[idx] : 0;
                if (im && im->state == IMG_OK) {                 /* taille réelle, ajustée aux attributs */
                    if (!dw && !dh) { dw = im->nw; dh = im->nh; }
                    else if (!dh) dh = dw * im->nh / im->nw;
                    else if (!dw) dw = dh * im->nw / im->nh;
                }
                int maxw = L.right - L.left - L.indent;
                if (dw > maxw) { dh = dh * maxw / dw; dw = maxw; }
                if (im && dw >= 8 && dh >= 8 && im->state != IMG_FAIL) {
                    if (!L.line_empty && L.x + dw > L.right) newline(&L, false);
                    else if (L.space && !L.line_empty) L.x += 4;
                    run_t *r = run_add(b);
                    r->x = L.x; r->y = L.y; r->w = dw; r->h = dh; r->font = F_IMG; r->off = idx; r->len = 0;
                    r->link = L.link;
                    L.x += dw; L.line_empty = false; L.space = false; L.gap = 0;
                } else if (alt[0] && dw != 1) {
                    char t[130]; snprintf(t, sizeof t, "[%s]", alt);
                    emit(&L, t, strlen(t), RGBA(20, 24, 40, 130));
                    L.space = true;
                }
                continue;
            }
            if (is(name, "input")) {
                char v[80] = "", ty[20] = "";
                attr(tag, tlen, "type", ty, sizeof ty);
                if (is(ty, "checkbox") || is(ty, "radio") || is(ty, "file")) continue;
                if (is(ty, "submit") || is(ty, "image") || is(ty, "button") || is(ty, "reset")) {
                    if (!attr(tag, tlen, "value", v, sizeof v) || !v[0]) snprintf(v, sizeof v, "%s", is(ty, "image") ? "OK" : "");
                    if (!v[0]) continue;
                    char cible[32];
                    int ancien = L.link, lien = -1;
                    if (L.form >= 0 && (is(ty, "submit") || is(ty, "image"))) {
                        snprintf(cible, sizeof cible, "btos:envoyer:%d", L.form);
                        lien = lien_ajouter(b, cible);
                    }
                    if (!L.line_empty) { L.x += 8; L.space = false; }
                    L.link = lien; L.inline_bg = RGB(228, 231, 240); L.inline_rad = 8;
                    emit(&L, v, strlen(v), INK);
                    L.link = ancien; L.inline_bg = 0; L.inline_rad = 0; L.space = true; L.x += 6;
                    continue;
                }
                int avant = b->nruns;
                poser_champ(&L, tag, tlen, ty, st.width);
                if (b->nruns > avant && b->runs[b->nruns - 1].font == F_FIELD && st.bord[0]) {
                    run_t *c = &b->runs[b->nruns - 1];
                    c->bw[0] = st.bord[0]; c->bc[0] = st.bordc[0]; c->radius = clampi(st.radius, 0, 14);
                }
                continue;
            }
            if (is(name, "textarea")) {                      /* case de recherche de certains sites (Google) */
                poser_champ(&L, tag, tlen, "text", st.width);
                const char *q2 = skip_elem(p, end, "textarea");
                if (q2) p = q2;
                continue;
            }
            if (is(name, "form")) {
                if (L.nform < MAX_FORMS) {
                    formulaire_t *fo = &b->forms[L.nform];
                    char m[8] = "";
                    fo->action[0] = 0;
                    attr(tag, tlen, "action", fo->action, sizeof fo->action);
                    attr(tag, tlen, "method", m, sizeof m);
                    fo->post = !stricmp(m, "post");
                    L.form = L.nform++;
                }
            }
            if (is(name, "select")) {                        /* liste déroulante : on montre le premier choix */
                const char *q2 = skip_elem(p, end, "select");
                const char *o = p, *oe = q2 ? q2 : end;
                while (o < oe && strnicmp(o, "<option", 7)) o++;
                while (o < oe && *o != '>') o++;
                char t[80] = "["; int k = 1;
                for (o++; o < oe && *o != '<' && k < 70; o++) if (*o != '\n' && *o != '\r') t[k++] = *o;
                while (k > 1 && t[k - 1] == ' ') k--;
                if (k > 1) { t[k++] = ']'; t[k] = 0; emit(&L, t, k, RGBA(20, 24, 40, 150)); L.space = true; }
                if (q2) p = q2;
                continue;
            }
            if (vd || !room) continue;

            /* ---- on empile l'élément */
            frame_t *f = &L.fr[L.depth];
            strncpy(f->tag, name, sizeof f->tag - 1); f->tag[sizeof f->tag - 1] = 0;
            f->st = st;
            int disp = st.display;
            frame_t *par = L.depth ? &L.fr[L.depth - 1] : 0;
            if (par && par->disp == CSS_D_FLEX && !par->st.flex_col
                && (disp == CSS_D_BLOCK || disp == CSS_D_LIST_ITEM || disp == CSS_D_TABLE || disp == CSS_D_FLEX))
                disp = CSS_D_INLINE_BLOCK;                   /* éléments d'une rangée flex : côte à côte */
            if (disp == CSS_D_CONTENTS) disp = CSS_D_INLINE;
            bool en_colonne = par && par->ncols && !st.hors_flux && !is(name, "br");
            if (en_colonne) disp = st.display == CSS_D_GRID ? CSS_D_GRID : st.display == CSS_D_FLEX ? CSS_D_FLEX : CSS_D_BLOCK;
            if (!en_colonne && (disp == CSS_D_BLOCK || disp == CSS_D_FLEX) && !root_el && (st.bg >> 24) < 16 && empty_elem(p, end, name))
                disp = CSS_D_INLINE;
            f->disp = disp;
            f->blocky = disp == CSS_D_BLOCK || disp == CSS_D_FLEX || disp == CSS_D_GRID || disp == CSS_D_LIST_ITEM || disp == CSS_D_TABLE || disp == CSS_D_TABLE_ROW;
            f->ncols = 0; f->occupe = 0;
            f->left = L.left; f->right = L.right; f->indent = L.indent; f->link = L.link; f->list_depth = L.list_depth;
            f->link_css = L.link_css; f->no_ul = L.no_ul;
            f->inline_bg = L.inline_bg; f->inline_rad = L.inline_rad; f->cur_bg = L.cur_bg;
            f->deco = L.deco; f->marge_fin = 0;
            f->box = -1; f->mb = 0; f->pb = 0;
            f->nenfants = 0; f->y0 = 0;
            if (par && par->st.display == CSS_D_FLEX && !par->st.flex_col && !par->ncols && par->st.justify && par->nenfants < 8)
                par->enfant[par->nenfants++] = b->nruns;
            if (en_colonne) {                        /* on place l'élément dans la colonne suivante */
                int prend = st.toute_la_largeur ? par->ncols : 1;
                newline(&L, false);
                if (par->col + prend > par->ncols) {
                    par->col = 0;
                    par->rang_y = par->rang_bas + par->ecart;
                    par->rang_bas = par->rang_y;
                }
                f->occupe = prend;
                L.left = par->cx[par->col];
                L.right = prend == 1 ? L.left + par->cw[par->col] : par->cd;
                L.indent = 0; L.x = L.left; L.y = par->rang_y; L.gap = 0;
                f->left = L.left; f->right = L.right; f->indent = 0;
            }
            L.depth++;
            L.st = &f->st;
            bool has_bg = (st.bg >> 24) >= 16;
            if (root_el && (st.bg >> 24) >= 128) { b->page_bg = st.bg | 0xFF000000u; L.cur_bg = b->page_bg; has_bg = false; }

            if (f->blocky) {
                bool head = name[0] == 'h' && name[1] >= '1' && name[1] <= '6' && !name[2];
                bool list = is(name, "ul") || is(name, "ol") || is(name, "menu");
                int dt = head ? 16 : (is(name, "p") || is(name, "table")) ? 10 : (list || is(name, "blockquote")) ? (L.list_depth ? 2 : 8)
                       : is(name, "pre") ? 8 : is(name, "li") ? 3 : 2;
                int db = head ? 8 : is(name, "p") ? 10 : list ? (L.list_depth ? 2 : 8) : (is(name, "pre") || is(name, "blockquote")) ? 8 : 2;
                vgap(&L, st.m_set[0] && !st.m_auto[0] ? clampi(st.m[0], 0, 40) : dt);
                f->mb = st.m_set[2] && !st.m_auto[2] ? clampi(st.m[2], 0, 40) : db;
                /* boîte : marges, largeur maximale (centrée si margin: auto), retraits */
                int ol = L.left + L.indent, W = L.right - ol;
                int ml = st.m_auto[3] ? 0 : clampi(st.m[3], 0, W / 3), mr = st.m_auto[1] ? 0 : clampi(st.m[1], 0, W / 3);
                int bw = W - ml - mr;
                bool encadre = !root_el && (st.bord[0] || st.bord[1] || st.bord[2] || st.bord[3] || st.ombre);
                int lim = st.max_width > 0 ? st.max_width : -1;
                if (st.width > 0 && (st.m_auto[1] || st.m_auto[3] || has_bg || encadre)) lim = lim > 0 && lim < st.width ? lim : st.width;
                if (lim >= 120 && lim < bw) {
                    if (st.m_auto[3] && st.m_auto[1]) ml += (bw - lim) / 2;
                    else if (st.m_auto[3]) ml += bw - lim;
                    bw = lim;
                }
                int bl = ol + ml;
                int pl = clampi(st.p[3], 0, bw / 4), pr = clampi(st.p[1], 0, bw / 4);
                int pt = clampi(st.p[0], 0, 48);
                f->pb = clampi(st.p[2], 0, 48);
                if (has_bg || encadre) {
                    run_t *r = run_add(b);
                    r->font = F_BOX; r->x = bl; r->y = L.y; r->w = bw; r->h = 0; r->color = has_bg ? st.bg : 0; r->link = -1;
                    for (int i = 0; i < 4; i++) { r->bw[i] = st.bord[i]; r->bc[i] = st.bordc[i]; }
                    r->bg = has_bg ? st.bg2 : 0;
                    r->flags = (st.ombre ? RF_OMBRE : 0) | (st.grad_v ? RF_DEGRADE_V : 0);
                    r->radius = clampi(st.radius, 0, 16);
                    f->box = b->nruns - 1;
                    if ((st.bg >> 24) >= 128) L.cur_bg = st.bg;
                    if (!pt) pt = 6;
                    if (!f->pb) f->pb = 6;
                    if (!pl) pl = 8;
                    if (!pr) pr = 8;
                    pl += st.bord[3]; pr += st.bord[1]; pt += st.bord[0]; f->pb += st.bord[2];
                }
                if (pt) { L.y += pt; L.gap = 0; }
                L.left = bl + pl; L.right = bl + bw - pr; L.indent = 0; L.x = L.left;
                if (L.right - L.left < 60) { L.left = f->left; L.right = f->right; L.indent = f->indent; L.x = L.left + L.indent; }
                preparer_colonnes(&L, sheet, f, p, end);
                f->y0 = L.y;
                if (list) { if (L.list_depth < 8) L.list_n[L.list_depth] = is(name, "ol") ? 1 : 0; L.list_depth++; }
                if (disp == CSS_D_LIST_ITEM && !st.list_none) {           /* puce ou numéro */
                    int d = L.list_depth ? L.list_depth - 1 : 0;
                    char bullet[12];
                    run_t *r = run_add(b);
                    if (d < 8 && L.list_n[d]) {
                        snprintf(bullet, sizeof bullet, "%d.", L.list_n[d]++);
                        int bwid = text_width(fnt(cur_font(&L)), bullet);
                        r->x = L.left - bwid - 8; r->off = pool_add(b, bullet, strlen(bullet)); r->len = strlen(bullet);
                        r->font = cur_font(&L);
                    } else { r->x = L.left - 14; r->font = F_BULLET; }
                    r->y = L.y; r->color = ACC; r->link = -1;
                }
            } else if (disp == CSS_D_TABLE_CELL) {
                if (!L.line_empty) { L.x += 18; L.space = false; }
            } else if (disp == CSS_D_INLINE_BLOCK) {
                if (!L.line_empty) L.space = true;
            }
            f->marge_fin = 0;
            if (!f->blocky && !root_el) {
                bool trait = st.bord[0] || st.bord[2] || st.bord[3];
                if (st.m_set[3] && !st.m_auto[3] && !L.line_empty && st.m[3] > 0) { L.x += clampi(st.m[3], 0, 40); L.space = false; }
                if (st.m_set[1] && !st.m_auto[1] && st.m[1] > 0) f->marge_fin = clampi(st.m[1], 0, 40);
                if (has_bg || trait) {
                    int rempli = st.p[0] || st.p[1] || st.p[2] || st.p[3];
                    L.deco.grp = ++L.ngrp ? L.ngrp : ++L.ngrp;
                    L.deco.bw = trait ? (st.bord[0] ? st.bord[0] : st.bord[2] ? st.bord[2] : st.bord[3]) : 0;
                    L.deco.bc = st.bord[0] ? st.bordc[0] : st.bord[2] ? st.bordc[2] : st.bordc[3];
                    L.deco.pl = rempli ? clampi(st.p[3], 0, 36) : 5;
                    L.deco.pr = rempli ? clampi(st.p[1], 0, 36) : 5;
                    L.deco.pv = rempli ? clampi(st.p[0] > st.p[2] ? st.p[0] : st.p[2], 0, 14) : 3;
                    if (!L.line_empty && L.space) { L.x += fnt(cur_font(&L))->glyphs[0].adv; L.space = false; }
                    L.x += L.deco.pl;
                    L.inline_bg = has_bg ? st.bg : 0; L.inline_rad = clampi(st.radius, 0, 22);
                    if (has_bg && (st.bg >> 24) >= 128) L.cur_bg = st.bg;
                }
            } else if (f->blocky) { L.inline_bg = 0; L.deco = (deco_t){ 0, 0, 0, 0, 0, 0 }; }
            if (st.color_set) L.link_css = true;
            char clic[12];
            if (attr(tag, tlen, "data-btclic", clic, sizeof clic) && b->nlinks < 4000) {     /* la page écoute ce clic */
                char cible[URL_MAX + 40], href[URL_MAX] = "";
                if (is(name, "a")) attr(tag, tlen, "href", href, sizeof href);
                else if (is(name, "button") && L.form >= 0) {
                    char ty[12] = "";
                    attr(tag, tlen, "type", ty, sizeof ty);
                    if (!is(ty, "button") && !is(ty, "reset")) snprintf(href, sizeof href, "btos:envoyer:%d", L.form);
                }
                snprintf(cible, sizeof cible, "btclic:%s %s", clic, href);
                if (is(name, "a") && b->nruns && b->runs[b->nruns - 1].link >= 0 && !L.line_empty) L.space = true;
                L.link = lien_ajouter(b, cible);
                L.link_css = st.color_set || !is(name, "a");
                L.no_ul = st.no_underline || !is(name, "a");
                if (is(name, "button") && !(st.bg >> 24)) { L.inline_bg = RGB(228, 231, 240); L.inline_rad = 8; }
                continue;
            }
            if (is(name, "a")) {
                /* deux liens qui se suivent : les sites les séparent avec du CSS, on met un espace */
                if (b->nruns && b->runs[b->nruns - 1].link >= 0 && !L.line_empty) L.space = true;
                char href[URL_MAX];
                if (attr(tag, tlen, "href", href, sizeof href) && b->nlinks < 4000) {
                    L.link = lien_ajouter(b, href);
                    L.link_css = st.color_set;
                    L.no_ul = st.no_underline;
                }
                continue;
            }
            if (is(name, "button") && L.form >= 0) {
                char ty[12] = "";
                attr(tag, tlen, "type", ty, sizeof ty);
                if (!is(ty, "button") && !is(ty, "reset")) {
                    char cible[32];
                    snprintf(cible, sizeof cible, "btos:envoyer:%d", L.form);
                    L.link = lien_ajouter(b, cible);
                    L.no_ul = true; L.link_css = true;
                }
            }
            if (is(name, "video")) {                     /* lecteur vidéo (flux BTV1 de la passerelle du PC) */
                char src[URL_MAX] = "", ws[12] = "", hs[12] = "", ds[12] = "";
                attr(tag, tlen, "src", src, sizeof src);
                attr(tag, tlen, "width", ws, sizeof ws);
                attr(tag, tlen, "height", hs, sizeof hs);
                attr(tag, tlen, "data-duree", ds, sizeof ds);
                int dw = 0, dh = 0, dur = 0;
                for (char *c = ws; *c >= '0' && *c <= '9'; c++) dw = dw * 10 + *c - '0';
                for (char *c = hs; *c >= '0' && *c <= '9'; c++) dh = dh * 10 + *c - '0';
                for (char *c = ds; *c >= '0' && *c <= '9'; c++) dur = dur * 10 + *c - '0';
                if (dw <= 0) dw = 640;
                if (dh <= 0) dh = dw * 9 / 16;
                int maxw = L.right - L.left - L.indent;
                if (dw > maxw) { dh = dh * maxw / dw; dw = maxw; }
                char full[URL_MAX];
                if (src[0] && url_resolve(b->url, src, full, sizeof full) && starts(full, "http://")) {
                    if (!b->vid || strcmp(b->vsrc, full)) {
                        if (b->vid) video_close(b->vid);
                        b->vid = video_open(full, dur);
                        strncpy(b->vsrc, full, sizeof b->vsrc);
                    }
                    if (!L.line_empty) newline(&L, false);
                    run_t *r = run_add(b);
                    r->x = L.x; r->y = L.y; r->w = dw; r->h = dh + 34; r->font = F_VIDEO;
                    r->link = -1;
                    L.x += dw; L.line_empty = false; L.space = false; L.gap = 0;
                    newline(&L, false);
                }
                continue;
            }
            continue;
        }

        /* texte */
        int cp;
        if (*p == '&') cp = entity(&p);
        else cp = utf8_next(&p);
        if (in_title) { if (tl < 120) { if (cp == '\n' || cp == '\t') cp = ' '; if (cp < 256 && cp >= 32) { if (cp < 0x80) b->title[tl++] = cp; else { b->title[tl++] = 0xC0 | (cp >> 6); b->title[tl++] = 0x80 | (cp & 0x3F); } b->title[tl] = 0; } } continue; }
        if (in_head) continue;
        if (L.st->pre) {
            if (cp == '\n') { flush_word(&L); if (L.line_empty) L.y += fnt(F_MONO)->height + 4; newline(&L, false); continue; }
            if (cp == '\r') continue;
            if (cp == '\t') { for (int k = 0; k < 4; k++) put_cp(&L, ' '); continue; }
            put_cp(&L, cp);
            continue;
        }
        if (cp == ' ' || cp == '\n' || cp == '\t' || cp == '\r' || cp == 0xA0) { flush_word(&L); L.space = true; continue; }
        put_cp(&L, cp);
    }
    flush_word(&L);
    while (L.depth) pop_frame(&L);
    newline(&L, false);
    kfree(L.fr); kfree(L.nodes);
    b->doc_h = L.y + 30;
    b->laid_w = width;
    /* titre : on retire les espaces superflus */
    while (b->title[0] == ' ') memmove(b->title, b->title + 1, strlen(b->title));
}

/* ================================================================ chargement */
/* ================================================================ pages qui exigent JavaScript */
/* longueur approximative du texte visible et nombre de scripts */
static bool page_a_du_texte(const char *h, int len);
static void page_stats(const char *h, int len, int *text, int *scripts) {
    *text = 0; *scripts = 0;
    for (int i = 0; i < len; i++) {
        if (h[i] != '<') { if ((uint8_t)h[i] > ' ') (*text)++; continue; }
        if (!strnicmp(h + i, "<noscript", 9)) {          /* ne compte pas comme du contenu */
            while (i < len && strnicmp(h + i, "</noscript", 10)) i++;
        }
        if (!strnicmp(h + i, "<script", 7) || !strnicmp(h + i, "<style", 6)) {
            bool sc = !strnicmp(h + i, "<script", 7);
            if (sc) (*scripts)++;
            const char *endtag = sc ? "</script" : "</style";
            int el = strlen(endtag);
            while (i < len && strnicmp(h + i, endtag, el)) i++;
        }
        if (!strnicmp(h + i, "<head", 5) && h[i + 5] != 'e') { /* l'en-tête ne compte pas comme du texte visible */
            while (i < len && strnicmp(h + i, "</head", 6)) { if (!strnicmp(h + i, "<script", 7)) (*scripts)++; i++; }
        }
        while (i < len && h[i] != '>') i++;
    }
}
static bool page_a_du_texte(const char *h, int len) {
    int texte, scripts;
    page_stats(h, len, &texte, &scripts);
    return texte >= 40;
}

/* Cherche <meta http-equiv="refresh" content="N;url=..."> : renvoie l'URL cible (navigateur sans JavaScript) */
static bool meta_refresh(const char *h, int len, char *out, int max) {
    for (int i = 0; i + 10 < len && i < 200000; i++) {
        /* une redirection placée dans <noscript> vise les navigateurs sans JavaScript (Google renvoie ainsi
         * vers « activez JavaScript ») : on ne la suit pas */
        if (!strnicmp(h + i, "<noscript", 9)) {
            while (i + 10 < len && strnicmp(h + i, "</noscript", 10)) i++;
            continue;
        }
        if (strnicmp(h + i, "<meta", 5)) continue;
        int e = i; while (e < len && h[e] != '>') e++;
        bool refresh = false;
        for (int k = i; k + 7 < e; k++) if (!strnicmp(h + k, "refresh", 7)) { refresh = true; break; }
        if (!refresh) continue;
        for (int k = i; k + 4 < e; k++) {
            if (strnicmp(h + k, "url=", 4)) continue;
            k += 4;
            if (h[k] == '\'' || h[k] == '"') k++;
            int n = 0;
            while (k < e && h[k] != '"' && h[k] != '\'' && h[k] != ' ' && n < max - 1) {
                if (!strncmp(h + k, "&amp;", 5)) { out[n++] = '&'; k += 5; continue; }
                out[n++] = h[k++];
            }
            out[n] = 0;
            return n > 0;
        }
    }
    return false;
}

/* Ajoute en haut de la page un bandeau expliquant que le site a besoin de JavaScript */
static char *js_banner(const char *host, const char *html, int len, int *outlen) {
    char ban[2048];
    int n = snprintf(ban, sizeof ban,
        "<h2>Page vide dans BTOS</h2>"
        "<p>La connexion a réussi (%s), mais ce site construit toute sa page avec un JavaScript que BTOS ne gère pas "
        "encore.</p><ul>", host);
    if (strstr(host, "google."))
        n += snprintf(ban + n, sizeof ban - n,
            "<li>Pour chercher sur le web, tapez vos mots-clés dans la barre d'adresse : "
            "Les recherches passent par <a href=\"https://www.bing.com/\">Bing</a>.</li>");
    if (strstr(host, "youtube.") || strstr(host, "youtu.be"))
        n += snprintf(ban + n, sizeof ban - n,
            "<li>Pour parcourir les vidéos sans JavaScript, essayez une interface alternative à YouTube (service externe "
            "qui récupère YouTube pour vous) : <a href=\"https://yewtu.be/feed/popular\">yewtu.be</a> ou "
            "<a href=\"https://inv.nadeko.net/feed/popular\">inv.nadeko.net</a>. La lecture des vidéos n'est pas encore "
            "possible dans BTOS (il faut un décodeur vidéo).</li>");
    n += snprintf(ban + n, sizeof ban - n, "</ul><hr>");
    char *o = kmalloc(n + len + 1);
    memcpy(o, ban, n); memcpy(o + n, html, len); o[n + len] = 0;
    *outlen = n + len;
    return o;
}

static void yt_free(browser_t *b);
struct page_ctx;
static void vider_contexte(struct page_ctx *p);
/* La dernière page à scripts reste « vivante » : ses boutons et menus réagissent. Une seule à la fois. */
static js_t *vivant;
static browser_t *vivant_b;
static struct page_ctx *vivant_pc;
static bool vivant_neuf;                  /* le prochain set_html est celui de cette page : ne pas la jeter */
static bool vivant_occupe, vivant_a_jeter;
static void vivant_liberer(void) {
    if (vivant_occupe) { vivant_a_jeter = true; return; }
    vivant_a_jeter = false;
    if (vivant) js_free(vivant);
    if (vivant_pc) vider_contexte(vivant_pc);
    vivant = 0; vivant_b = 0; vivant_pc = 0; vivant_neuf = false;
}
static void set_html(browser_t *b, const char *html, int len) {
    if (b == vivant_b) { if (vivant_neuf) vivant_neuf = false; else vivant_liberer(); }
    yt_free(b);
    css_free(b->css); b->css = 0; b->css_files = 0; b->page_bg = 0;
    if (b->vid) { video_close(b->vid); b->vid = 0; b->vsrc[0] = 0; }   /* nouvelle page : on arrête la vidéo */
    for (int i = 0; i < b->nimgs; i++) if (b->imgs[i].px) kfree(b->imgs[i].px);
    b->nimgs = 0;
    if (b->html) kfree(b->html);
    b->html = kmalloc(len + 1);
    memcpy(b->html, html, len);
    b->html[len] = 0;
    b->html_len = len;
    b->laid_w = 0;
    b->title[0] = 0;
    for (int i = 0; i + 7 < len; i++)
        if (!strnicmp(b->html + i, "<title>", 7)) {
            int j = i + 7, n = 0;
            while (j < len && b->html[j] != '<' && n < 124) { char c = b->html[j++]; b->title[n++] = (c == '\n' || c == '\t') ? ' ' : c; }
            if (j < len && (b->html[j] & 0xC0) == 0x80) {          /* coupé au milieu d'une lettre accentuée */
                while (n && (b->title[n - 1] & 0xC0) == 0x80) n--;
                if (n) n--;
            }
            b->title[n] = 0;
            break;
        }
    b->scroll = 0;
    b->hover_link = -1;
    b->nchamps = 0;
    b->champ_actif = -1;
    b->interne = false; b->erreur = false;
}

static void error_page(browser_t *b, const char *title, const char *msg, const char *url) {
    char h[2048];
    int n = snprintf(h, sizeof h, "<title>%s</title><h1>%s</h1><p>%s</p>", title, title, msg);
    if (url && starts(url, "https://")) {
        char enc[600]; url_encode(url, enc, sizeof enc);
        n += snprintf(h + n, sizeof h - n,
            "<h2>Que faire ?</h2><ul>"
            "<li><a href=\"%s\">Réessayer</a></li>"
            "<li><a href=\"http://frogfind.com/read.php?a=%s\">Ouvrir une version simplifiée via FrogFind</a> "
            "(service externe qui récupère la page à votre place).</li>"
            "<li><a href=\"btos:accueil\">Retour à l'accueil</a></li></ul>", url, enc);
    } else n += snprintf(h + n, sizeof h - n, "<p><a href=\"btos:accueil\">Retour à l'accueil</a></p>");
    set_html(b, h, n);
    b->erreur = true;
}


/* ================================================================ JavaScript des pages */
typedef struct { char id[64]; char *html; bool text; } mutation_t;
typedef struct {
    const char *src; int len;          /* HTML d'origine */
    char *out; int olen, ocap;         /* sortie de document.write du script courant */
    mutation_t mut[32]; int nmut;
    char title[128]; bool title_set;
    char base[URL_MAX]; int requetes;           /* adresse de la page, et lectures déjà faites par ses scripts */
} page_ctx_t;
static void vider_contexte(struct page_ctx *p) { page_ctx_t *c = (page_ctx_t *)p; if (c->out) kfree(c->out); kfree(c); }

/* les deux derniers morceaux du nom : « api.exemple.fr » et « www.exemple.fr » sont le même site */
static const char *domaine(const char *h) {
    const char *fin = h + strlen(h), *p = fin;
    int points = 0;
    while (p > h) { if (p[-1] == '.' && ++points == 2) break; p--; }
    if (fin - p <= 7 && points == 2) { p--; while (p > h && p[-1] != '.') p--; }   /* « bbc.co.uk » */
    return p;
}
/* fetch() et XMLHttpRequest des pages : même site seulement, jamais de https vers http, une trentaine au plus */
static char *pg_requete(void *ud, const char *url, int *len, int *status, char *type, int tmax) {
    page_ctx_t *pc = ud;
    char host[256], path[URL_MAX], host0[256], path0[URL_MAX];
    int port, port0;
    bool https, https0;
    if (++pc->requetes > 30) return 0;
    if (!url_split(url, host, &port, path, &https) || !url_split(pc->base, host0, &port0, path0, &https0)) return 0;
    if (stricmp(domaine(host), domaine(host0)) || (https0 && !https)) return 0;
    http_resp_t r;
    if (!http_get(host, port, path, https, &r)) return 0;
    if (r.len > 1500000) { kfree(r.body); return 0; }
    char *c = kmalloc(r.len + 1);
    if (!c) { kfree(r.body); return 0; }
    memcpy(c, r.body, r.len);
    c[r.len] = 0;
    *len = r.len;
    *status = r.status;
    strncpy(type, r.ctype, tmax - 1);
    type[tmax - 1] = 0;
    kfree(r.body);
    return c;
}

static void pc_append(page_ctx_t *p, const char *s, int n) {
    if (p->olen + n + 1 > p->ocap) {
        int nc = (p->ocap + n) * 2 + 256;
        char *nb = kmalloc(nc);
        if (p->out) { memcpy(nb, p->out, p->olen); kfree(p->out); }
        p->out = nb; p->ocap = nc;
    }
    memcpy(p->out + p->olen, s, n); p->olen += n; p->out[p->olen] = 0;
}
static void pg_write(void *ud, const char *s, int n) { pc_append(ud, s, n); }
static void pg_patienter(void *ud) { (void)ud; wm_curseur_vivant(); }
static void pg_alert(void *ud, const char *m) { (void)ud; wm_message_box("Message de la page", m); }
static void pg_print(void *ud, const char *s, int n) { (void)ud; kprintf("[js] %.*s", n, s); }

/* trouve l'élément id="..." : renvoie le début et la fin de son contenu */
static bool find_elem(const char *h, int len, const char *id, int *cs, int *ce) {
    int il = strlen(id);
    for (int i = 0; i + il + 4 < len; i++) {
        if (strnicmp(h + i, "id=", 3)) continue;
        int k = i + 3; char q = (h[k] == '"' || h[k] == '\'') ? h[k++] : 0;
        if (strncmp(h + k, id, il) || (q ? h[k + il] != q : (h[k + il] != ' ' && h[k + il] != '>'))) continue;
        int st = i; while (st > 0 && h[st] != '<') st--;
        char tag[16]; int t = 0;
        for (int x = st + 1; x < len && t < 15 && (((h[x] | 32) >= 'a' && (h[x] | 32) <= 'z') || (h[x] >= '0' && h[x] <= '9')); x++) tag[t++] = h[x];
        tag[t] = 0;
        int x = i; while (x < len && h[x] != '>') x++;
        if (x >= len) return false;
        *cs = x + 1;
        int depth = 1, tl = t;
        for (int y = *cs; y + tl + 2 < len; y++) {
            if (h[y] != '<') continue;
            if (h[y + 1] == '/' && !strnicmp(h + y + 2, tag, tl)) { if (--depth == 0) { *ce = y; return true; } }
            else if (!strnicmp(h + y + 1, tag, tl) && !((h[y + 1 + tl] | 32) >= 'a' && (h[y + 1 + tl] | 32) <= 'z')) depth++;
        }
        *ce = len;
        return true;
    }
    return false;
}

static bool pg_get(void *ud, const char *id, char *out, int max) {
    page_ctx_t *p = ud;
    for (int m = p->nmut - 1; m >= 0; m--) if (!strcmp(p->mut[m].id, id)) { snprintf(out, max, "%s", p->mut[m].html); return true; }
    int cs, ce;
    if (!find_elem(p->src, p->len, id, &cs, &ce)) return false;
    int n = ce - cs; if (n > max - 1) n = max - 1;
    memcpy(out, p->src + cs, n); out[n] = 0;
    return true;
}
static void pg_set(void *ud, const char *id, const char *html, bool text) {
    page_ctx_t *p = ud;
    if (p->nmut == 32) return;
    mutation_t *m = &p->mut[p->nmut++];
    strncpy(m->id, id, sizeof m->id);
    int n = strlen(html);
    m->html = kmalloc(n * 5 + 1);
    if (!text) memcpy(m->html, html, n + 1);
    else {                                              /* textContent : on échappe le HTML */
        int k = 0;
        for (int i = 0; i < n; i++) {
            if (html[i] == '<') { memcpy(m->html + k, "&lt;", 4); k += 4; }
            else if (html[i] == '>') { memcpy(m->html + k, "&gt;", 4); k += 4; }
            else if (html[i] == '&') { memcpy(m->html + k, "&amp;", 5); k += 5; }
            else m->html[k++] = html[i];
        }
        m->html[k] = 0;
    }
}


typedef struct { js_t *js; const char *s; int len; const char *url; bool ok; char *r; int n; } dom_appel_t;
static void sp_charger(void *p) { dom_appel_t *a = p; a->ok = js_dom_charger(a->js, a->s, a->len, a->url); }
static void sp_ecrit(void *p) { dom_appel_t *a = p; js_dom_ecrit(a->js, a->s, a->len); }
static void sp_fin(void *p) { dom_appel_t *a = p; a->r = js_dom_fin(a->js, &a->n); }
static void sp_clic(void *p) { dom_appel_t *a = p; a->n = js_dom_clic(a->js, a->len); }
static void sp_saisie(void *p) { dom_appel_t *a = p; js_dom_saisie(a->js, a->len, a->s); }
static void sp_html(void *p) { dom_appel_t *a = p; a->r = js_dom_html(a->js, &a->n); }
static void page_actualiser(browser_t *b);

/* Exécute les scripts de la page dans l'ordre et renvoie le HTML transformé (ou NULL si aucun script). */
static char *run_page_scripts(window_t *w, browser_t *b, const char *html, int len, int *outlen) {
    page_ctx_t *pc = kcalloc(sizeof *pc);
    pc->src = html; pc->len = len;
    strncpy(pc->base, b->url, sizeof pc->base - 1);
    js_host_t h; memset(&h, 0, sizeof h);
    h.ud = pc; h.print = pg_print; h.write = pg_write; h.alert = pg_alert; h.get_html = pg_get; h.set_html = pg_set; h.requete = pg_requete; h.patienter = pg_patienter;
    h.title = b->title;
    js_t *js = 0;
    int ok = 0, bad = 0, scripts = 0, ext = 0, scripts_vus = 0;
    bool dom = false, trop_long = false;
    uint32_t temps_js = 0;
    char first_err[160] = "";
    char *res = 0; int rlen = 0, rcap = 0;
    int copied = 0;
    #define RAPP(s, n) do { int _n = (n); if (rlen + _n + 1 > rcap) { int nc = (rcap + _n) * 2 + 1024; char *nb = kmalloc(nc); if (res) { memcpy(nb, res, rlen); kfree(res); } res = nb; rcap = nc; } memcpy(res + rlen, (s), _n); rlen += _n; res[rlen] = 0; } while (0)
    for (int i = 0; i + 8 < len; i++) {
        if (html[i] != '<' || strnicmp(html + i, "<script", 7) || ((html[i + 7] | 32) >= 'a' && (html[i + 7] | 32) <= 'z')) continue;
        int te = i; while (te < len && html[te] != '>') te++;
        if (te >= len) break;
        char type[48] = "", src[URL_MAX] = "";
        attr(html + i + 7, te - i - 7, "type", type, sizeof type);
        attr(html + i + 7, te - i - 7, "src", src, sizeof src);
        scripts_vus++;
        int ce = te + 1;
        while (ce + 9 <= len && strnicmp(html + ce, "</script", 8)) ce++;
        int end = ce; while (end < len && html[end] != '>') end++;
        if (end < len) end++;
        bool runnable = !type[0] || strstr(type, "javascript") || strstr(type, "ecmascript");
        if (!runnable) { i = end - 1; continue; }
        scripts++;
        if (!js) {
            js = js_new(96u << 20, &h); if (!js) js = js_new(32u << 20, &h); if (!js) break;
            js_set_limit(js, 8000000);
            dom_appel_t a = { js, html, len, b->url, false, 0, 0 };
            kjs_sur_pile(sp_charger, &a);
            dom = a.ok;
        }
        const char *code = html + te + 1; int clen = ce - te - 1;
        uint8_t *dl = 0;
        if (src[0]) {                                     /* script externe : seulement s'il est raisonnable */
            char u[URL_MAX], host[256], path[URL_MAX]; int port; bool https;
            if (ext >= 6 || !url_resolve(b->url, src, u, sizeof u) || !url_split(u, host, &port, path, &https)) { i = end - 1; continue; }
            ext++;
            snprintf(b->status, sizeof b->status, "Chargement d'un script (%s)...", host);
            wm_dirty(); wm_pump();
            http_resp_t r;
            bool got = http_get(host, port, path, https, &r);
            if (!wm_alive(w)) { if (got) kfree(r.body); break; }
            if (!got || r.status != 200 || r.len > 450000) { if (got) kfree(r.body); i = end - 1; continue; }
            dl = r.body; code = (char *)r.body; clen = r.len;
        }
        snprintf(b->status, sizeof b->status, "Exécution de JavaScript (%d)...", scripts);
        wm_dirty();
        pc->olen = 0;
        char err[200];
        if (temps_js > 1500) { if (dl) kfree(dl); trop_long = true; break; }          /* 15 s de scripts au plus */
        if (dom) js_dom_script(js, scripts_vus - 1);
        uint32_t debut_js = ticks;
        bool reussi = kjs_run(js, code, clen, 0, 0, err, sizeof err);
        temps_js += ticks - debut_js;
        if (reussi) ok++;
        else { bad++; if (!first_err[0]) snprintf(first_err, sizeof first_err, "%s", err); }
        if (dl) kfree(dl);
        if (!wm_alive(w)) break;
        if (dom) {                                        /* le DOM reçoit ce que le script a écrit */
            if (pc->olen) { dom_appel_t a = { js, pc->out, pc->olen, 0, false, 0, 0 }; kjs_sur_pile(sp_ecrit, &a); }
            i = end - 1;
            continue;
        }
        /* le script est remplacé par ce qu'il a écrit avec document.write */
        RAPP(html + copied, i - copied);
        if (pc->olen) RAPP(pc->out, pc->olen);
        copied = end;
        i = end - 1;
    }
    if (dom) {
        dom_appel_t a = { js, 0, 0, 0, false, 0, 0 };
        if (wm_alive(w)) kjs_sur_pile(sp_fin, &a);
        char *neuf = a.r;
        int n = a.n;
        if (res) kfree(res);
        if (trop_long) snprintf(b->js_status, sizeof b->js_status, "JavaScript arrêté après 15 s (%d scripts exécutés) : la page est affichée telle quelle", ok);
        else if (bad) snprintf(b->js_status, sizeof b->js_status, "JavaScript : %d/%d scripts exécutés (%s)", ok, ok + bad, first_err);
        else snprintf(b->js_status, sizeof b->js_status, "JavaScript : %d script%s exécuté%s", ok, ok > 1 ? "s" : "", ok > 1 ? "s" : "");
        if (neuf) {                              /* par prudence : un script raté ne doit pas vider la page */
            int avant, apres, s1, s2;
            page_stats(html, len, &avant, &s1);
            page_stats(neuf, n, &apres, &s2);
            if (apres < avant / 3) { kfree(neuf); neuf = 0; }
        }
        if (neuf) *outlen = n;
        vivant_liberer();
        if (neuf && js_dom_cliquables(js)) { vivant = js; vivant_b = b; vivant_pc = (struct page_ctx *)pc; vivant_neuf = true; pc->src = 0; pc->len = 0; }
        else { js_free(js); if (pc->out) kfree(pc->out); kfree(pc); }
        return neuf;
    }
    if (js) js_free(js);
    if (!scripts) { kfree(pc); if (res) kfree(res); return 0; }
    RAPP(html + copied, len - copied);
    /* modifications faites par getElementById(...).innerHTML = ... */
    for (int m = 0; m < pc->nmut; m++) {
        int cs, ce2;
        if (find_elem(res, rlen, pc->mut[m].id, &cs, &ce2)) {
            int nl = strlen(pc->mut[m].html);
            char *nr = kmalloc(rlen - (ce2 - cs) + nl + 1);
            memcpy(nr, res, cs); memcpy(nr + cs, pc->mut[m].html, nl); memcpy(nr + cs + nl, res + ce2, rlen - ce2);
            rlen = rlen - (ce2 - cs) + nl; nr[rlen] = 0;
            kfree(res); res = nr;
        }
        kfree(pc->mut[m].html);
    }
    if (pc->out) kfree(pc->out);
    kfree(pc);
    if (bad) snprintf(b->js_status, sizeof b->js_status, "JavaScript : %d/%d scripts exécutés (%s)", ok, ok + bad, first_err);
    else snprintf(b->js_status, sizeof b->js_status, "JavaScript : %d script%s exécuté%s", ok, ok > 1 ? "s" : "", ok > 1 ? "s" : "");
    *outlen = rlen;
    return res;
}

/* ================================================================ YouTube
 * Les pages YouTube contiennent leurs données dans un script « var ytInitialData = {...}; ».
 * Le moteur JavaScript de BTOS exécute ces données, puis le script /Systeme/youtube.js qui construit la page. */
static bool is_youtube(const char *host) {
    return !stricmp(host, "youtube.com") || !stricmp(host, "www.youtube.com") || !stricmp(host, "m.youtube.com") || !stricmp(host, "youtu.be");
}

/* extrait l'objet littéral qui suit « name = » (accolades équilibrées, chaînes respectées) */
static bool extract_obj(const char *h, int len, const char *name, int *start, int *end) {
    int nl = strlen(name);
    for (int i = 0; i + nl + 4 < len; i++) {
        if (strncmp(h + i, name, nl)) continue;
        int k = i + nl;
        if (h[k] == '"' || h[k] == '\'') k++;
        if (h[k] == ']') k++;
        while (k < len && h[k] == ' ') k++;
        if (h[k] != '=') continue;
        k++;
        while (k < len && h[k] == ' ') k++;
        if (h[k] != '{') continue;
        int depth = 0; char q = 0;
        for (int x = k; x < len; x++) {
            char c = h[x];
            if (q) { if (c == '\\') x++; else if (c == q) q = 0; continue; }
            if (c == '"' || c == '\'') q = c;
            else if (c == '{') depth++;
            else if (c == '}' && --depth == 0) { *start = k; *end = x + 1; return true; }
        }
        return false;
    }
    return false;
}

static char *youtube_page(window_t *w, browser_t *b, const char *html, int len, int *outlen, char *err, int emax) {
    vfs_file_t *rf = vfs_find("/Systeme/youtube.js");
    if (!rf) { snprintf(err, emax, "script /Systeme/youtube.js introuvable"); return 0; }
    static const char *names[] = { "ytInitialData", "ytInitialPlayerResponse" };
    int total = rf->size + 64, s[2] = {0}, e[2] = {0};
    bool have[2];
    for (int i = 0; i < 2; i++) { have[i] = extract_obj(html, len, names[i], &s[i], &e[i]); if (have[i]) total += e[i] - s[i] + 64; }
    if (!have[0] && !have[1]) { snprintf(err, emax, "données YouTube introuvables dans la page"); return 0; }
    char *src = kmalloc(total); int n = 0;
    for (int i = 0; i < 2; i++) if (have[i]) {
        n += snprintf(src + n, total - n, "var %s = ", names[i]);
        memcpy(src + n, html + s[i], e[i] - s[i]); n += e[i] - s[i];
        src[n++] = ';'; src[n++] = '\n';
    }
    memcpy(src + n, rf->data, rf->size); n += rf->size;
    snprintf(b->status, sizeof b->status, "Le moteur JavaScript lit les données YouTube (%d Ko)...", n / 1024);
    wm_dirty(); wm_pump();
    if (!wm_alive(w)) { kfree(src); return 0; }
    page_ctx_t *pc = kcalloc(sizeof *pc);
    js_host_t h; memset(&h, 0, sizeof h);
    h.ud = pc; h.write = pg_write; h.print = pg_print; h.alert = pg_alert; h.patienter = pg_patienter;
    js_t *js = js_new(80u << 20, &h);
    char *out = 0;
    if (!js) snprintf(err, emax, "mémoire insuffisante (lancez QEMU avec -m 512)");
    else {
        js_set_limit(js, 60000000);
        uint32_t t0 = ticks;
        if (kjs_run(js, src, n, 0, 0, err, emax) && pc->olen) {
            out = pc->out; pc->out = 0; *outlen = pc->olen;
            snprintf(b->js_status, sizeof b->js_status, "YouTube affiché par le moteur JavaScript de BTOS (%d,%d s)",
                     (ticks - t0) / 100, (ticks - t0) / 10 % 10);
        } else if (!err[0]) snprintf(err, emax, "le script d'affichage n'a rien produit");
        js_free(js);
    }
    if (pc->out) kfree(pc->out);
    kfree(pc); kfree(src);
    return out;
}

/* ================================================================ Vue YouTube
 * Quand youtube.com passe par la passerelle du PC, celle-ci renvoie des données en texte simple (format « BTYT1 »,
 * voir tools/passerelle-youtube.py) et le navigateur dessine lui-même une page dans le style de YouTube :
 * barre de recherche, catégories, grille de miniatures, page vidéo avec lecteur, description et suggestions. */
#define YT_MAX 24
#define YT_HDR 58
static void draw_img(surface_t *s, img_t *im, int x, int y, int w, int h, bool hover);
typedef struct { char id[16], title[200], chan[80], views[40], dur[16]; int img; } ytcard_t;
enum { H_CARD, H_CHIP, H_QUAL, H_PLAYER, H_LOGO, H_SEARCH, H_GO };
typedef struct { rect_t r; int kind, arg; } ythit_t;
struct ytpage {
    bool watch;
    char query[120];
    ytcard_t cards[YT_MAX]; int ncards;
    char vid[16], title[200], chan[80], views[40], date[20], qual[16];
    char *desc; int desc_len;
    ythit_t hits[64]; int nhits;
    char sq[120]; int sql; bool sfocus;   /* barre de recherche : texte tapé, curseur actif */
    int affiche, guide;                   /* grande image d'une vidéo ; largeur de la colonne de gauche */
};
static bool yt_direct;                    /* miniatures prises chez YouTube (sans la passerelle) */
/* l'accueil propose des vidéos proches de la dernière recherche tapée (rien n'est envoyé d'autre) */
static char yt_derniere[120] = "youtubeurs français";

static uint32_t YT_TXT = RGB(15, 15, 15), YT_GRIS = RGB(96, 96, 96), YT_PUCE = RGB(242, 242, 242), YT_FOND = RGB(255, 255, 255),
                YT_BORD = RGB(204, 204, 204);
static const uint32_t YT_ROUGE = RGB(255, 0, 0);
static void yt_theme(bool sombre) {
    YT_FOND = sombre ? RGB(15, 15, 15) : RGB(255, 255, 255);
    YT_TXT  = sombre ? RGB(241, 241, 241) : RGB(15, 15, 15);
    YT_GRIS = sombre ? RGB(170, 170, 170) : RGB(96, 96, 96);
    YT_PUCE = sombre ? RGB(39, 39, 39) : RGB(242, 242, 242);
    YT_BORD = sombre ? RGB(64, 64, 64) : RGB(204, 204, 204);
}
#define YT_GUIDE 74
static const struct { const char *nom; int cat; } YT_MENU[] = { { "Accueil", 0 }, { "Musique", 1 }, { "Jeux", 2 }, { "Actus", 3 }, { "Sport", 4 } };
#define YT_NMENU 5
static const char *yt_cats[] = { "Tous", "Musique", "Jeux vidéo", "Actualités", "Sport", "Science", "Humour", "Cuisine" };
#define YT_NCATS 8
static const char *yt_quals[] = { "basse", "moyenne", "haute" };

static void yt_free(browser_t *b) {
    if (!b->yt) return;
    if (b->yt->desc) kfree(b->yt->desc);
    kfree(b->yt);
    b->yt = 0;
}

/* copie le champ n° i (séparés par des tabulations) de la ligne [l, e) */
static void yt_field(const char *l, const char *e, int i, char *out, int max) {
    while (i > 0 && l < e) { if (*l++ == '\t') i--; }
    int n = 0;
    while (l < e && *l != '\t' && n < max - 1) out[n++] = *l++;
    while (n > 0 && ((uint8_t)out[n - 1] & 0xC0) == 0x80 && l < e && *l != '\t') n--;   /* pas de caractère UTF-8 coupé */
    if (n > 0 && ((uint8_t)out[n - 1] & 0xC0) == 0xC0 && l < e && *l != '\t') n--;
    out[n] = 0;
}

static int yt_num(const char *l, const char *e, int i) {
    char t[16]; yt_field(l, e, i, t, sizeof t);
    int v = 0; for (char *c = t; *c >= '0' && *c <= '9'; c++) v = v * 10 + *c - '0';
    return v;
}

static void yt_parse(browser_t *b, const char *d, int len) {
    yt_free(b);
    ytpage_t *y = kcalloc(sizeof *y);
    b->yt = y;
    y->affiche = -1;
    int dcap = len + 1;
    y->desc = kmalloc(dcap); y->desc[0] = 0;
    const char *p = d, *end = d + len;
    while (p < end) {
        const char *e = p; while (e < end && *e != '\n') e++;
        if (e - p >= 2 && p[1] == '\t') {
            char k = p[0];
            if (k == 'T') { yt_field(p, e, 1, b->title, sizeof b->title); }
            else if (k == 'Q') {
                yt_field(p, e, 1, y->query, sizeof y->query);
                bool cat = false;
                for (int i = 1; i < YT_NCATS; i++) if (!stricmp(y->query, yt_cats[i])) cat = true;
                if (!cat) { strncpy(y->sq, y->query, sizeof y->sq - 1); y->sql = strlen(y->sq); }
            }
            else if (k == 'V' && y->ncards < YT_MAX) {
                ytcard_t *c = &y->cards[y->ncards++];
                yt_field(p, e, 1, c->id, sizeof c->id);
                yt_field(p, e, 2, c->title, sizeof c->title);
                yt_field(p, e, 3, c->chan, sizeof c->chan);
                yt_field(p, e, 4, c->views, sizeof c->views);
                yt_field(p, e, 5, c->dur, sizeof c->dur);
                char u[128]; snprintf(u, sizeof u, yt_direct ? "https://i.ytimg.com/vi/%s/mqdefault.jpg" : "http://10.0.2.2:8090/thumb?v=%s", c->id);
                c->img = img_register(b, u);
            } else if (k == 'P') {
                char src[400]; yt_field(p, e, 1, src, sizeof src);
                if (b->vid) video_close(b->vid);
                b->vid = video_open(src, yt_num(p, e, 4));
                strncpy(b->vsrc, src, sizeof b->vsrc);
                y->watch = true;
            } else if (k == 'I') {
                yt_field(p, e, 1, y->vid, sizeof y->vid);
                yt_field(p, e, 2, y->title, sizeof y->title);
                yt_field(p, e, 3, y->chan, sizeof y->chan);
                yt_field(p, e, 4, y->views, sizeof y->views);
                yt_field(p, e, 5, y->date, sizeof y->date);
                yt_field(p, e, 6, y->qual, sizeof y->qual);
                y->watch = true;
                if (yt_direct) { char u[128]; snprintf(u, sizeof u, "https://i.ytimg.com/vi/%s/mqdefault.jpg", y->vid); y->affiche = img_register(b, u); }
            } else if (k == 'D' && y->desc_len + (e - p) + 2 < dcap) {
                memcpy(y->desc + y->desc_len, p + 2, e - p - 2);
                y->desc_len += e - p - 2;
                y->desc[y->desc_len++] = '\n';
                y->desc[y->desc_len] = 0;
            }
        }
        p = e + 1;
    }
    b->laid_w = 0;
    b->scroll = 0;
}

/* écrit un texte sur au plus maxl lignes de largeur maxw (« ... » si ça déborde) ; s peut être nul.
 * Renvoie le nombre de lignes utilisées. */
static int yt_wrap(surface_t *s, const font_t *f, int x, int y, int maxw, int lh, const char *t, uint32_t col, int maxl) {
    char line[260];
    int lines = 0;
    const char *p = t;
    while (*p && lines < maxl) {
        while (*p == ' ') p++;
        if (*p == '\n') { p++; lines++; continue; }
        int n = 0, last_sp = -1;
        const char *q = p, *cut = p;
        while (*q && *q != '\n' && n < (int)sizeof line - 8) {
            const char *c0 = q;
            utf8_next(&q);
            int k = q - c0;
            memcpy(line + n, c0, k); line[n + k] = 0;
            if (text_width(f, line) > maxw) break;
            n += k;
            if (*c0 == ' ') { last_sp = n - 1; cut = q; }
        }
        bool more = *q && *q != '\n';
        if (more && last_sp > 0 && lines < maxl - 1) { n = last_sp; q = cut; }
        if (more && lines == maxl - 1) {                   /* dernière ligne : on coupe avec « … » */
            while (n > 0) {
                line[n] = 0;
                char tmp[270]; snprintf(tmp, sizeof tmp, "%s...", line);   /* la police n'a pas le caractère « … » */
                if (text_width(f, tmp) <= maxw) { strcpy(line, tmp); n = strlen(line); break; }
                do n--; while (n > 0 && ((uint8_t)line[n] & 0xC0) == 0x80);
            }
        }
        line[n] = 0;
        if (s) draw_text(s, f, x, y + lines * lh, line, col);
        lines++;
        p = q;
        if (*p == '\n') p++;
    }
    return lines;
}

static uint32_t yt_avatar_color(const char *name) {
    static const uint32_t pal[] = { RGB(239, 108, 0), RGB(0, 137, 123), RGB(94, 53, 177), RGB(216, 27, 96),
                                    RGB(30, 136, 229), RGB(67, 160, 71), RGB(109, 76, 65), RGB(84, 110, 122) };
    uint32_t h = 0; for (const char *c = name; *c; c++) h = h * 31 + (uint8_t)*c;
    return pal[h % 8];
}

static void yt_avatar(surface_t *s, int cx, int cy, int r, const char *name) {
    fill_circle(s, cx, cy, r, yt_avatar_color(name));
    char ini[8] = "?"; const char *p = name;
    if (*p) { const char *q = p; utf8_next(&q); int k = q - p; memcpy(ini, p, k); ini[k] = 0; if (ini[0] >= 'a' && ini[0] <= 'z') ini[0] -= 32; }
    draw_text(s, font_bold, cx - text_width(font_bold, ini) / 2, cy - font_bold->height / 2, ini, RGB(255, 255, 255));
}

static void yt_hit(ytpage_t *y, int x, int yy, int w, int h, int kind, int arg) {
    if (y->nhits < 64) y->hits[y->nhits++] = (ythit_t){ { x, yy, w, h }, kind, arg };
}

/* petite pastille arrondie (catégories, qualités) ; renvoie sa largeur */
static int yt_chip(surface_t *s, int x, int y, const char *t, bool on) {
    int w = text_width(font_ui, t) + 24;
    if (s) {
        fill_round(s, x, y, w, 32, 8, on ? YT_TXT : YT_PUCE);
        draw_text(s, font_ui, x + 12, y + (32 - font_ui->height) / 2, t, on ? YT_FOND : YT_TXT);
    }
    return w;
}

/* carte « grille » : miniature 16:9, durée, avatar, titre sur 2 lignes, chaîne, vues ; renvoie la hauteur */
static int yt_card_grid(browser_t *b, surface_t *s, ytcard_t *c, int x, int y, int cw) {
    int th = cw * 9 / 16;
    if (s) {
        if (c->img >= 0) draw_img(s, &b->imgs[c->img], x, y, cw, th, false);
        else fill_round(s, x, y, cw, th, 10, YT_PUCE);
        if (c->dur[0]) {
            int dw = text_width(font_ui, c->dur) + 10;
            fill_round(s, x + cw - dw - 8, y + th - 26, dw, 20, 4, RGBA(0, 0, 0, 200));
            draw_text(s, font_ui, x + cw - dw - 3, y + th - 26 + (20 - font_ui->height) / 2, c->dur, RGB(255, 255, 255));
        }
        yt_avatar(s, x + 18, y + th + 12 + 18, 18, c->chan);
    }
    int tx = x + 48, tw = cw - 52, ty = y + th + 12;
    int nl = yt_wrap(s, font_bold, tx, ty, tw, 21, c->title, YT_TXT, 2);
    ty += nl * 21 + 4;
    if (s) {
        yt_wrap(s, font_ui, tx, ty, tw, 19, c->chan, YT_GRIS, 1);
        yt_wrap(s, font_ui, tx, ty + 19, tw, 19, c->views, YT_GRIS, 1);
    }
    return th + 12 + 2 * 21 + 4 + 38 + 8;
}

/* carte « liste » (suggestions) : petite miniature à gauche ; renvoie la hauteur */
static int yt_card_row(browser_t *b, surface_t *s, ytcard_t *c, int x, int y, int w) {
    int tw = 168, th = 94;
    if (s) {
        if (c->img >= 0) draw_img(s, &b->imgs[c->img], x, y, tw, th, false);
        else fill_round(s, x, y, tw, th, 8, YT_PUCE);
        if (c->dur[0]) {
            int dw = text_width(font_ui, c->dur) + 10;
            fill_round(s, x + tw - dw - 4, y + th - 24, dw, 20, 4, RGBA(0, 0, 0, 200));
            draw_text(s, font_ui, x + tw - dw + 1, y + th - 24 + (20 - font_ui->height) / 2, c->dur, RGB(255, 255, 255));
        }
    }
    int tx = x + tw + 10, ww = w - tw - 10;
    int nl = yt_wrap(s, font_bold, tx, y, ww, 20, c->title, YT_TXT, 2);
    if (s) {
        yt_wrap(s, font_ui, tx, y + nl * 20 + 4, ww, 18, c->chan, YT_GRIS, 1);
        yt_wrap(s, font_ui, tx, y + nl * 20 + 22, ww, 18, c->views, YT_GRIS, 1);
    }
    return th + 10;
}

/* met en page (s nul) ou dessine la vue YouTube dans la zone pr ; met à jour b->doc_h et les zones cliquables */
static void yt_render(browser_t *b, surface_t *s, rect_t pr) {
    ytpage_t *y = b->yt;
    y->nhits = 0;
    int w = pr.w;
    surface_t cs;                                       /* contenu, sous l'en-tête, décalé par le défilement */
    if (s) { cs = *s; set_clip(&cs, (rect_t){ pr.x, pr.y + YT_HDR, pr.w, pr.h - YT_HDR - 4 }); }
    surface_t *c = s ? &cs : 0;
    int ox = pr.x, oy = pr.y + YT_HDR - b->scroll;      /* origine du contenu à l'écran */
    int cy = 12;                                        /* position courante dans le contenu */
    y->guide = !y->watch && w >= 620 ? YT_GUIDE : 0;
    int large = w;                                      /* largeur totale, colonne comprise */
    ox += y->guide; w -= y->guide;

    if (!y->watch) {
        /* catégories */
        int x = 16;
        for (int i = 0; i < YT_NCATS; i++) {
            bool on = i == 0 ? !y->query[0] : !stricmp(y->query, yt_cats[i]);
            int cw = text_width(font_ui, yt_cats[i]) + 24;
            if (x + cw > w - 16) break;
            yt_chip(c, ox + x, oy + cy, yt_cats[i], on);
            yt_hit(y, y->guide + x, cy, cw, 32, H_CHIP, i);
            x += cw + 10;
        }
        cy += 32 + 18;
        if (y->query[0] && stricmp(y->query, "tendances")) {
            bool cat = false;
            for (int i = 1; i < YT_NCATS; i++) if (!stricmp(y->query, yt_cats[i])) cat = true;
            if (!cat) {
                char t[160]; snprintf(t, sizeof t, "Résultats pour « %s »", y->query);
                if (c) draw_text(c, font_h2, ox + 16, oy + cy, t, YT_TXT);
                cy += font_h2->height + 14;
            }
        }
        /* grille */
        int cols = (w - 32 + 16) / (220 + 16);
        if (cols < 1) cols = 1;
        if (cols > 4) cols = 4;
        int cw = (w - 32 - (cols - 1) * 16) / cols;
        for (int i = 0; i < y->ncards; i += cols) {
            int rowh = 0;
            for (int k = 0; k < cols && i + k < y->ncards; k++) {
                int x0 = 16 + k * (cw + 16);
                int h = yt_card_grid(b, c, &y->cards[i + k], ox + x0, oy + cy, cw);
                yt_hit(y, y->guide + x0, cy, cw, h, H_CARD, i + k);
                if (h > rowh) rowh = h;
            }
            cy += rowh + 8;
        }
        if (!y->ncards) { if (c) draw_text(c, font_ui, ox + 16, oy + cy, "Aucune vidéo trouvée.", YT_GRIS); cy += 30; }
    } else {
        bool wide = w >= 880;
        int side = wide ? 340 : 0;
        int mw = w - 32 - (wide ? side + 20 : 0);
        int ph = mw * 9 / 16 + 34;
        if (ph > 560) { ph = 560; mw = (ph - 34) * 16 / 9; }
        if (c && b->vid) video_draw(b->vid, c, ox + 16, oy + cy, mw, ph);
        else if (c) {                                   /* l'image de la vidéo et comment la lire */
            fill_round(c, ox + 16, oy + cy, mw, ph, 12, RGB(0, 0, 0));
            if (y->affiche >= 0) { int lv = (ph - 40) * 16 / 9 < mw ? (ph - 40) * 16 / 9 : mw; draw_img(c, &b->imgs[y->affiche], ox + 16 + (mw - lv) / 2, oy + cy, lv, ph - 40, false); }
            int px = ox + 16 + mw / 2, py = oy + cy + (ph - 40) / 2;
            fill_round(c, px - 34, py - 24, 68, 48, 12, RGBA(255, 0, 0, 220));
            for (int k = 0; k < 18; k++) fill_rect(c, px - 7 + k, py - 11 + k * 11 / 18, 1, 22 - k * 22 / 18, RGB(255, 255, 255));
            draw_text_center(c, font_ui, (rect_t){ ox + 16, oy + cy + ph - 32, mw, 22 },
                             "Lecture : lancer tools/passerelle-youtube.sh sur le PC", RGB(220, 220, 220));
        }
        yt_hit(y, 16, cy, mw, ph, H_PLAYER, 0);
        int my = cy + ph + 14;
        my += yt_wrap(c, font_h2, ox + 16, oy + my, mw, font_h2->height + 4, y->title, YT_TXT, 2) * (font_h2->height + 4) + 10;
        /* chaîne + qualités */
        if (c) {
            yt_avatar(c, ox + 16 + 20, oy + my + 20, 20, y->chan);
            yt_wrap(c, font_bold, ox + 16 + 50, oy + my + 10, mw / 2, 20, y->chan, YT_TXT, 1);
        }
        int qx = 16 + mw;
        for (int i = 2; i >= 0 && b->vid; i--) {
            int qw = text_width(font_ui, yt_quals[i]) + 24;
            qx -= qw;
            yt_chip(c, ox + qx, oy + my + 4, yt_quals[i], !stricmp(y->qual, yt_quals[i]));
            yt_hit(y, qx, my + 4, qw, 32, H_QUAL, i);
            qx -= 8;
        }
        if (c && b->vid) draw_text(c, font_ui, ox + qx - text_width(font_ui, "Qualité") - 4, oy + my + 4 + (32 - font_ui->height) / 2, "Qualité", YT_GRIS);
        my += 40 + 12;
        /* description */
        char head[100]; snprintf(head, sizeof head, "%s%s%s", y->views, y->views[0] && y->date[0] ? "  ·  " : "", y->date);
        int dl = yt_wrap(0, font_ui, 0, 0, mw - 24, 20, y->desc, YT_TXT, 14);
        int dh = 12 + 22 + dl * 20 + 12;
        if (c) {
            fill_round(c, ox + 16, oy + my, mw, dh, 12, YT_PUCE);
            draw_text(c, font_bold, ox + 28, oy + my + 12, head, YT_TXT);
            yt_wrap(c, font_ui, ox + 28, oy + my + 12 + 22, mw - 24, 20, y->desc, YT_TXT, 14);
        }
        my += dh + 20;
        /* suggestions */
        int sx = wide ? 16 + mw + 20 : 16, sy = wide ? cy : my, sw = wide ? side : w - 32;
        if (y->ncards) {
            if (!wide) { if (c) draw_text(c, font_h2, ox + sx, oy + sy, "À suivre", YT_TXT); sy += font_h2->height + 12; }
            for (int i = 0; i < y->ncards; i++) {
                int h = yt_card_row(b, c, &y->cards[i], ox + sx, oy + sy, sw);
                yt_hit(y, sx, sy, sw, h, H_CARD, i);
                sy += h;
            }
        }
        cy = my > sy ? my : sy;
    }
    b->doc_h = YT_HDR + cy + 20;
    w = large;
    if (s && y->guide) {                                /* colonne de gauche, fixe */
        surface_t gs = *s; set_clip(&gs, (rect_t){ pr.x, pr.y + YT_HDR, YT_GUIDE, pr.h - YT_HDR - 4 });
        fill_rect(&gs, pr.x, pr.y + YT_HDR, YT_GUIDE, pr.h - YT_HDR, YT_FOND);
        for (int i = 0; i < YT_NMENU; i++) {
            int gx = pr.x + 5, gy = pr.y + YT_HDR + 6 + i * 64, cx = gx + 32, cy2 = gy + 20;
            bool ici = YT_MENU[i].cat == 0 ? !y->query[0] : !stricmp(y->query, yt_cats[YT_MENU[i].cat]);
            if (ici) fill_round(&gs, gx, gy, 64, 58, 10, YT_PUCE);
            switch (i) {
            case 0:
                for (int k = 0; k < 9; k++) fill_rect(&gs, cx - k, cy2 - 9 + k, 2 * k + 1, 1, YT_TXT);
                fill_rect(&gs, cx - 7, cy2, 5, 9, YT_TXT); fill_rect(&gs, cx + 3, cy2, 5, 9, YT_TXT); fill_rect(&gs, cx - 2, cy2, 5, 3, YT_TXT);
                break;
            case 1:
                fill_circle(&gs, cx - 4, cy2 + 6, 4, YT_TXT); fill_rect(&gs, cx - 2, cy2 - 9, 2, 15, YT_TXT); fill_rect(&gs, cx, cy2 - 9, 8, 4, YT_TXT);
                break;
            case 2:
                fill_round(&gs, cx - 11, cy2 - 6, 22, 14, 7, YT_TXT);
                fill_rect(&gs, cx - 7, cy2, 6, 2, YT_FOND); fill_rect(&gs, cx - 5, cy2 - 2, 2, 6, YT_FOND); fill_circle(&gs, cx + 5, cy2 + 1, 2, YT_FOND);
                break;
            case 3:
                stroke_round(&gs, cx - 9, cy2 - 9, 18, 18, 3, YT_TXT);
                for (int k = 0; k < 3; k++) fill_rect(&gs, cx - 5, cy2 - 4 + k * 4, 11, 2, YT_TXT);
                break;
            default:
                stroke_round(&gs, cx - 9, cy2 - 9, 18, 18, 9, YT_TXT); stroke_round(&gs, cx - 8, cy2 - 8, 16, 16, 8, YT_TXT);
                fill_circle(&gs, cx, cy2, 3, YT_TXT);
            }
            draw_text_center(&gs, font_ui, (rect_t){ gx, gy + 34, 64, 20 }, YT_MENU[i].nom, YT_TXT);
        }
    }

    /* en-tête fixe : logo, barre de recherche */
    if (s) {
        surface_t hs = *s; set_clip(&hs, (rect_t){ pr.x, pr.y, pr.w, YT_HDR });
        fill_round(&hs, pr.x, pr.y, pr.w, YT_HDR + 12, 12, YT_FOND);
        fill_rect(&hs, pr.x, pr.y + YT_HDR - 1, pr.w, 1, YT_BORD);
        int lx = pr.x + 18, ly = pr.y + 18;
        fill_round(&hs, lx, ly, 30, 21, 6, YT_ROUGE);
        for (int k = 0; k < 9; k++) fill_rect(&hs, lx + 12 + k, ly + 5 + k / 2, 1, 11 - (k / 2) * 2, RGB(255, 255, 255));
        draw_text(&hs, font_bold, lx + 36, ly + (21 - font_bold->height) / 2, "YouTube", YT_TXT);
        int sw2 = pr.w - 260; if (sw2 > 540) sw2 = 540; if (sw2 < 160) sw2 = 160;
        int sx = pr.x + (pr.w - sw2) / 2 + 40; if (sx < pr.x + 150) sx = pr.x + 150;
        int sy = pr.y + 11;
        fill_round(&hs, sx, sy, sw2, 36, 18, y->sfocus ? RGB(62, 166, 255) : YT_BORD);
        fill_round(&hs, sx + 1, sy + 1, sw2 - 2, 34, 17, YT_FOND);
        fill_round(&hs, sx + sw2 - 64, sy + 1, 63, 34, 17, YT_PUCE);
        fill_rect(&hs, sx + sw2 - 64, sy + 1, 1, 34, YT_BORD);
        int mx = sx + sw2 - 36, my2 = sy + 16;              /* loupe */
        stroke_round(&hs, mx - 7, my2 - 7, 13, 13, 6, YT_TXT); stroke_round(&hs, mx - 6, my2 - 6, 11, 11, 5, YT_TXT);
        draw_line(&hs, mx + 4, my2 + 4, mx + 9, my2 + 9, YT_TXT); draw_line(&hs, mx + 5, my2 + 4, mx + 10, my2 + 9, YT_TXT);
        const char *q = y->sql || y->sfocus ? y->sq : "Rechercher";
        surface_t ts = hs; set_clip(&ts, (rect_t){ sx + 16, sy, sw2 - 90, 36 });
        int tw = text_width(font_ui, q), tx0 = sx + 18;
        if (tw > sw2 - 96) tx0 -= tw - (sw2 - 96);          /* texte long : on voit la fin */
        draw_text(&ts, font_ui, tx0, sy + (36 - font_ui->height) / 2, q, y->sql || y->sfocus ? YT_TXT : YT_GRIS);
        if (y->sfocus) fill_rect(&ts, tx0 + (y->sql ? tw : 0) + 1, sy + 9, 2, 18, RGB(28, 98, 185));
    }
    {   /* zones cliquables de l'en-tête : coordonnées négatives = fixes (non défilées) */
        int sw2 = w - 260; if (sw2 > 540) sw2 = 540; if (sw2 < 160) sw2 = 160;
        int sx = (w - sw2) / 2 + 40; if (sx < 150) sx = 150;
        yt_hit(y, 10, -YT_HDR, 130, YT_HDR, H_LOGO, 0);
        yt_hit(y, sx + sw2 - 64, -YT_HDR, 64, YT_HDR, H_GO, 0);
        yt_hit(y, sx, -YT_HDR, sw2 - 64, YT_HDR, H_SEARCH, 0);
    }
}

static void yt_search(window_t *w, browser_t *b) {
    ytpage_t *y = b->yt;
    if (!y->sql) return;
    strncpy(yt_derniere, y->sq, sizeof yt_derniere - 1);
    char enc[400], u[512];
    url_encode(y->sq, enc, sizeof enc);
    snprintf(u, sizeof u, "https://www.youtube.com/results?search_query=%s", enc);
    y->sfocus = false;
    navigate(b, u, true);
}

/* touche tapée dans la barre de recherche YouTube ; vrai si traitée */
static bool yt_key(window_t *w, browser_t *b, int k) {
    ytpage_t *y = b->yt;
    if (!y->sfocus) {                               /* taper une lettre commence une recherche */
        if (k <= 32 || k >= 256) return false;
        y->sfocus = true; y->sql = 0; y->sq[0] = 0;
    }
    if (k == '\n') { yt_search(w, b); return true; }
    if (k == 27) { y->sfocus = false; return true; }
    if (k == '\b') {
        while (y->sql > 0 && ((uint8_t)y->sq[y->sql - 1] & 0xC0) == 0x80) y->sql--;
        if (y->sql) y->sql--;
        y->sq[y->sql] = 0;
        return true;
    }
    if (k >= 32 && k < 256 && y->sql < (int)sizeof y->sq - 3) {
        if (k < 0x80) y->sq[y->sql++] = k;
        else { y->sq[y->sql++] = 0xC0 | (k >> 6); y->sq[y->sql++] = 0x80 | (k & 0x3F); }
        y->sq[y->sql] = 0;
        return true;
    }
    return k >= 32 && k < 256;
}

/* clic dans la vue YouTube (x, y relatifs à la zone client) ; vrai si traité */
static bool yt_click(window_t *w, browser_t *b, rect_t pr, int x, int y) {
    ytpage_t *yp = b->yt;
    if (x < pr.x || x >= pr.x + pr.w || y < pr.y || y >= pr.y + pr.h) return false;
    int rx = x - pr.x;
    bool in_hdr = y < pr.y + YT_HDR;
    int ry = in_hdr ? y - pr.y - YT_HDR : y - pr.y - YT_HDR + b->scroll;
    yp->sfocus = false;
    if (yp->guide && !in_hdr && rx < yp->guide) {          /* colonne de gauche */
        int i = (y - pr.y - YT_HDR - 6) / 64;
        if (i >= 0 && i < YT_NMENU) {
            char q[64], u[512];
            if (!YT_MENU[i].cat) navigate(b, "https://www.youtube.com/", true);
            else { url_encode(yt_cats[YT_MENU[i].cat], q, sizeof q); snprintf(u, sizeof u, "https://www.youtube.com/results?search_query=%s", q); navigate(b, u, true); }
        }
        return true;
    }
    for (int i = 0; i < yp->nhits; i++) {
        ythit_t *h = &yp->hits[i];
        if ((h->r.y < 0) != in_hdr) continue;
        if (rx < h->r.x || rx >= h->r.x + h->r.w || ry < h->r.y || ry >= h->r.y + h->r.h) continue;
        char u[URL_MAX];
        switch (h->kind) {
        case H_PLAYER: if (b->vid) video_click(b->vid, rx - h->r.x, ry - h->r.y, h->r.w, h->r.h); return true;
        case H_CARD: snprintf(u, sizeof u, "https://www.youtube.com/watch?v=%s", yp->cards[h->arg].id); navigate(b, u, true); return true;
        case H_LOGO: navigate(b, "https://www.youtube.com/", true); return true;
        case H_QUAL: snprintf(u, sizeof u, "https://www.youtube.com/watch?v=%s&q=%s", yp->vid, yt_quals[h->arg]); navigate(b, u, false); return true;
        case H_CHIP:
            if (!h->arg) navigate(b, "https://www.youtube.com/", true);
            else {
                char q[64]; url_encode(yt_cats[h->arg], q, sizeof q);
                snprintf(u, sizeof u, "https://www.youtube.com/results?search_query=%s", q);
                navigate(b, u, true);
            }
            return true;
        case H_SEARCH:
            yp->sfocus = true;
            strcpy(b->status, "Tapez votre recherche puis Entrée");
            return true;
        case H_GO:
            if (yp->sql) yt_search(w, b);
            else yp->sfocus = true;
            return true;
        }
    }
    return true;
}

/* Passerelle YouTube du PC (tools/passerelle-youtube.py, joignable en 10.0.2.2:8090) : yt-dlp y prépare les pages
 * et les vidéos. Le résultat est mémorisé 20 secondes pour ne pas la sonder à chaque page. */
#define GW_HOST "10.0.2.2"
#define GW_PORT 8090
static bool gateway_ok(void) {
    static bool known, ok;
    static uint32_t when;
    if (known && ticks - when < 100 * 20) return ok;
    http_resp_t r;
    bool got = http_get(GW_HOST, GW_PORT, "/ping", false, &r);
    ok = got && r.status == 200 && r.len >= 4 && !memcmp(r.body, "BTOS", 4);
    if (got) kfree(r.body);
    known = true; when = ticks;
    return ok;
}

/* feuilles de style de la page : balises <style> et fichiers <link rel="stylesheet"> (48 au plus, 6 Mo en
 * tout, et pas plus de 40 s de chargement : au-delà on affiche avec ce qu'on a) */
static bool css_tag_ok(const char *tag, int tlen) {
    char m[80];
    if (attr(tag, tlen, "media", m, sizeof m) && !strstr(m, "screen") && !strstr(m, "all") && strstr(m, "print")) return false;
    return true;
}

static void load_styles(window_t *w, browser_t *b) {
    if (!b->html || b->yt) return;
    css_sheet_t *sh = css_new();
    char page[URL_MAX]; strncpy(page, b->url, sizeof page);
    int files = 0, total = 0;
    uint32_t depart = ticks;
    char *html = kmalloc(b->html_len + 1);                     /* copie : la page peut changer pendant un chargement */
    memcpy(html, b->html, b->html_len + 1);
    const char *h = html, *end = html + b->html_len;
    for (const char *p = h; p < end; p++) {
        if (*p != '<') continue;
        if (end - p > 4 && !strncmp(p, "<!--", 4)) { p += 4; while (p + 3 <= end && strncmp(p, "-->", 3)) p++; continue; }
        /* les styles d'un <template> sont réservés à un composant isolé : les appliquer à toute la page la casse */
        if (end - p > 10 && !strnicmp(p, "<template", 9) && !is_alnum(p[9])) {
            const char *q = p + 9; while (q < end && *q != '>') q++;
            const char *q2 = skip_elem(q < end ? q + 1 : end, end, "template");
            p = q2 ? q2 - 1 : end - 1;
            continue;
        }
        if (end - p > 8 && !strnicmp(p, "<script", 7) && !is_alnum(p[7])) { p += 7; while (p + 9 <= end && strnicmp(p, "</script", 8)) p++; continue; }
        if (end - p > 7 && !strnicmp(p, "<style", 6) && !is_alnum(p[6])) {
            const char *t = p + 6, *q = t; while (q < end && *q != '>') q++;
            bool ok = css_tag_ok(t, (int)(q - t));
            const char *body = q < end ? q + 1 : end, *e = body;
            while (e + 7 <= end && strnicmp(e, "</style", 7)) e++;
            if (e + 7 > end) e = end;
            if (ok) css_parse(sh, body, (int)(e - body));
            p = e;
            continue;
        }
        if (end - p > 6 && !strnicmp(p, "<link", 5) && !is_alnum(p[5])) {
            const char *t = p + 5, *q = t; while (q < end && *q != '>') q++;
            int tl = (int)(q - t);
            char rel[64] = "", href[URL_MAX] = "", u[512], host[256], path[URL_MAX]; int port; bool https;
            attr(t, tl, "rel", rel, sizeof rel);
            for (char *c = rel; *c; c++) if (*c >= 'A' && *c <= 'Z') *c += 32;
            if (!strstr(rel, "stylesheet") || strstr(rel, "alternate") || !css_tag_ok(t, tl)) continue;
            if (!attr(t, tl, "href", href, sizeof href) || files >= 48 || total > (6 << 20) || ticks - depart > 4000 || b->pending[0] || b->mort) continue;
            if (!url_resolve(page, href, u, sizeof u) || !url_split(u, host, &port, path, &https)) continue;
            files++;
            snprintf(b->status, sizeof b->status, "Chargement de la mise en page (%d)...", files);
            wm_dirty(); wm_pump();
            if (!wm_alive(w)) { kfree(html); css_free(sh); return; }
            for (int saut = 0; saut < 3; saut++) {             /* une feuille peut être redirigée */
                http_resp_t r;
                bool got = http_get(host, port, path, https, &r);
                if (!wm_alive(w)) { if (got) kfree(r.body); kfree(html); css_free(sh); return; }
                if (got && r.status == 200 && r.len > 0) { css_parse(sh, (char *)r.body, r.len); total += r.len; }
                char suite[URL_MAX];
                bool redirige = got && r.status >= 300 && r.status < 400 && r.location[0]
                                && url_resolve(u, r.location, suite, sizeof suite);
                if (got) kfree(r.body);
                if (!redirige) break;
                strncpy(u, suite, sizeof u);
                if (!url_split(u, host, &port, path, &https)) break;
            }
        }
    }
    kfree(html);
    if (strcmp(page, b->url)) { css_free(sh); return; }        /* une autre page a été ouverte entre-temps */
    css_free(b->css);
    b->css = sh; b->css_files = files;
    b->laid_w = 0;
    wm_dirty();
}

/* certains services (DataDome, Cloudflare...) refusent tout ce qui n'est pas un navigateur complet */
static bool protege_antirobot(int statut, const char *corps, int len) {
    if (statut == 202 && len < 200) return true;                  /* Amazon : page vide en attendant un robot-test */
    if (statut != 202 && statut != 403 && statut != 429 && statut != 503) return false;
    static const char *const signes[] = { "AwsWafIntegration", "awsWafCookieDomainList", "captcha-delivery", "enable JS and disable", "cf-challenge", "cf_chl_", "challenge-platform",
                                          "Just a moment", "g-recaptcha", "hcaptcha", "Enable JavaScript and cookies" };
    for (int i = 0; i + 8 < len && i < 60000; i++)
        for (unsigned k = 0; k < sizeof signes / sizeof *signes; k++) {
            const char *m = signes[k];
            if (corps[i] != m[0]) continue;
            int j = 1;
            while (m[j] && i + j < len && corps[i + j] == m[j]) j++;
            if (!m[j]) return true;
        }
    return false;
}

static void page_antirobot(browser_t *b, const char *hote) {
    char h[1400];
    int n = snprintf(h, sizeof h,
        "<title>Vérification anti-robot</title><h1>Ce site bloque BTNav</h1>"
        "<p><b>%.80s</b> passe par un service anti-robot qui n'accepte que les grands navigateurs. "
        "Ce n'est pas une panne de BTNav, et il n'y a pas de réglage à changer.</p>"
        "<h2>Ce que tu peux faire</h2><ul>"
        "<li>Ouvrir cette adresse dans le navigateur de ton PC (nécessaire pour créer un compte ou se connecter).</li>"
        "<li><a href=\"btos:distant\">Utiliser Chrome distant</a>, qui affiche le Chrome de ton PC dans BTOS.</li>"
        "<li><a href=\"https://www.bing.com/search?q=%.80s\">Chercher des pages à propos de ce site</a></li>"
        "<li><a href=\"btos:accueil\">Retour à l'accueil</a></li></ul>", hote, hote);
    set_html(b, h, n);
    b->erreur = true;
}

static void load(browser_t *b, const char *url_in) {
    window_t *w = b->w;
    char url[URL_MAX]; strncpy(url, url_in, sizeof url);
    strncpy(b->url, url, sizeof b->url);
    strncpy(b->addr, url, sizeof b->addr); b->addr_len = strlen(b->addr);
    if (starts(url, "fichier:")) {                       /* page HTML enregistrée sur le disque */
        vfs_file_t *f = vfs_find(url + 8);
        if (f && !f->is_dir && f->size < (4u << 20)) {
            set_html(b, (const char *)f->data, f->size);
            load_styles(w, b);                           /* les <style> de la page */
            if (!wm_alive(w)) return;
            strcpy(b->status, "Fichier de cet ordinateur");
        } else {
            error_page(b, "Fichier introuvable", "Ce fichier n'existe pas ou est trop gros pour être affiché.", 0);
            strcpy(b->status, "Erreur");
        }
        return;
    }
    if (starts(url, "btos:")) {
        static const struct { const char *url, *titre; } internes[] = {
            { HOME, "Accueil" }, { "btos:favoris", "Favoris" }, { "btos:historique", "Historique" }, { "btos:parametres", "Paramètres" } };
        if (!stricmp(url, "btos:distant")) { app_remote(0); strncpy(b->url, HOME, sizeof b->url); strncpy(url, HOME, sizeof url); }
        const char *titre = 0;
        for (int i = 0; i < 4; i++) if (!stricmp(url, internes[i].url)) titre = internes[i].titre;
        if (titre) {
            set_html(b, "", 0);
            strncpy(b->title, titre, sizeof b->title - 1);
            b->interne = true;
            b->scroll = 0;
        }
        else error_page(b, "Page inconnue", "Cette page interne de BTOS n'existe pas.", 0);
        strcpy(b->status, "Page interne");
        return;
    }
    if (!net.configured) {
        error_page(b, "Pas de connexion", "Aucune connexion réseau n'est active. Vérifiez que la machine a une carte réseau "
                   "compatible (Realtek RTL8139 ou Intel e1000) et un accès DHCP.", 0);
        strcpy(b->status, "Hors ligne");
        return;
    }
    b->loading = true;
    bool via_gw = false, yt_no_gw = false;
    for (int hop = 0; hop < 6; hop++) {
        char host[256], path[URL_MAX]; int port; bool https;
        if (!url_split(url, host, &port, path, &https)) { error_page(b, "Adresse invalide", url, 0); break; }
        snprintf(b->status, sizeof b->status, https ? "Connexion chiffrée à %s..." : "Connexion à %s...", host);
        wm_dirty(); wm_pump();
        via_gw = false;
        if (is_youtube(host)) {
            if (gateway_ok()) {                     /* vrai YouTube (vidéo comprise) via yt-dlp sur le PC */
                if (!stricmp(host, "youtu.be") && path[1]) { char id[64]; strncpy(id, path + 1, sizeof id); id[11] = 0; snprintf(path, sizeof path, "/watch?v=%s", id); }
                strcpy(host, GW_HOST); port = GW_PORT; https = false; via_gw = true;
                { char ap[400]; snprintf(ap, sizeof ap, "/api%s", path[0] == '/' ? path : "/"); strcpy(path, ap); }
                snprintf(b->status, sizeof b->status, "YouTube : le PC prépare la page (yt-dlp)...");
                wm_dirty(); wm_pump();
                if (!wm_alive(w)) return;
            } else yt_no_gw = true;
        }
        uint32_t t0 = ticks;
        http_resp_t r;
        b->secure = false;              /* pas de cadenas avant d'avoir vérifié */
        if (is_youtube(host) && !via_gw) {
            if (!stricmp(host, "youtu.be") && path[1]) {
                char id[16]; strncpy(id, path + 1, 12); id[11] = 0;
                strcpy(host, "www.youtube.com");
                snprintf(path, sizeof path, "/watch?v=%s", id);
            }
            /* sans compte, l'accueil de YouTube est vide : on demande les vidéos du moment */
            if (!path[0] || !strcmp(path, "/")) {
                char enc[300]; url_encode(yt_derniere, enc, sizeof enc);
                snprintf(path, sizeof path, "/results?search_query=%s", enc);
            }
        }
        if (is_youtube(host)) {                     /* refus des cookies facultatifs (bannière de consentement) */
            http_cookie = "SOCS=CAI; CONSENT=PENDING+987";
            http_ua = "Mozilla/5.0 (X11; Linux x86_64) AppleWebKit/537.36 (KHTML, like Gecko) Chrome/131.0.0.0 Safari/537.36 BTOS/0.5";
        }
        if (via_gw) http_wait_ms = 90000;          /* yt-dlp peut mettre plusieurs secondes à répondre */
        bool ok = http_get(host, port, path, https, &r);
        http_cookie = http_ua = 0; http_wait_ms = 0;
        if (!wm_alive(w)) { if (ok) kfree(r.body); return; }
        if (!ok) { error_page(b, "Impossible d'afficher la page", r.error, https ? url : 0); strcpy(b->status, "Erreur"); break; }
        b->secure = https;
        if (protege_antirobot(r.status, (const char *)r.body, r.len)) {
            page_antirobot(b, host);
            strcpy(b->status, "Ce site n'accepte que les grands navigateurs");
            kfree(r.body);
            break;
        }
        if (r.status >= 300 && r.status < 400 && r.location[0]) {
            char next[URL_MAX];
            kfree(r.body);
            if (!url_resolve(url, r.location, next, sizeof next)) break;
            strncpy(url, next, sizeof url);
            strncpy(b->url, url, sizeof b->url);
            continue;
        }
        uint32_t ms = (ticks - t0) * 10;
        if (!via_gw && is_youtube(host) && r.status == 200) {
            char recherche[120] = "", video[16] = "";
            const char *q = strstr(url, "search_query=");
            if (q) {                                        /* « Jeux+vid%C3%A9o » -> « Jeux vidéo » */
                int n = 0;
                for (q += 13; *q && *q != '&' && n < (int)sizeof recherche - 1; q++) {
                    int c = (uint8_t)*q;
                    if (c == '+') c = ' ';
                    else if (c == '%' && q[1] && q[2]) {
                        int v = 0;
                        for (int i = 1; i <= 2; i++) { char x = q[i]; v = v * 16 + (x >= '0' && x <= '9' ? x - '0' : (x | 32) - 'a' + 10); }
                        if (v >= 32) c = v;
                        q += 2;
                    }
                    recherche[n++] = c;
                }
                recherche[n] = 0;
            }
            const char *v = strstr(url, "/watch?v=");
            if (v) { strncpy(video, v + 9, 12); video[11] = 0; }
            else if (!strcmp(host, "www.youtube.com") && starts(path, "/watch?v=")) { strncpy(video, path + 9, 12); video[11] = 0; }
            int lt = 0;
            char *texte = youtube_extraire((const char *)r.body, r.len, recherche, video, &lt);
            if (texte) {
                set_html(b, "", 0);
                yt_direct = true;
                yt_parse(b, texte, lt);
                yt_direct = false;
                kfree(texte);
                kfree(r.body);
                snprintf(b->status, sizeof b->status, "YouTube - %u ms - certificat vérifié", ms);
                yt_no_gw = false;
                break;
            }
        }
        if (via_gw && r.status == 200 && r.len >= 6 && !memcmp(r.body, "BTYT1\n", 6)) {   /* vue YouTube */
            set_html(b, "", 0);
            yt_parse(b, (char *)r.body, r.len);
            kfree(r.body);
            snprintf(b->status, sizeof b->status, "YouTube via la passerelle du PC (yt-dlp) - %u ms", ms);
            strncpy(b->addr, url, sizeof b->addr); b->addr_len = strlen(b->addr);
            via_gw = false; yt_no_gw = false;
            break;
        }
        char *resultats = 0;
        int nres = 0;
        if (r.status == 200 && !stricmp(host, "www.bing.com") && starts(path, "/search"))
            resultats = recherche_bing((const char *)r.body, r.len, path, &nres);
        if (resultats) {                                      /* la recherche, dans notre présentation */
            set_html(b, resultats, nres);
            kfree(resultats);
        } else if (starts(r.ctype, "text/plain")) {
            char *h = kmalloc(r.len + 32);
            int n = snprintf(h, 32, "<pre>");
            memcpy(h + n, r.body, r.len); n += r.len; memcpy(h + n, "</pre>", 6); n += 6;
            set_html(b, h, n); kfree(h);
        } else if (r.ctype[0] && !starts(r.ctype, "text/html") && !starts(r.ctype, "application/xhtml")) {
            char m[300]; snprintf(m, sizeof m, "Ce fichier (%s, %d Ko) ne peut pas encore être affiché.", r.ctype, r.len / 1024);
            error_page(b, "Type de fichier non pris en charge", m, 0);
        } else if (r.status >= 400 && page_a_du_texte((char *)r.body, r.len)) {
            set_html(b, (char *)r.body, r.len);
        } else if (r.status >= 400) {                        /* refus sans rien à lire : le dire, pas de page blanche */
            char m[200]; snprintf(m, sizeof m, "Le site a refusé la demande (réponse %d) et n'a envoyé aucune page.", r.status);
            error_page(b, "Page refusée par le site", m, url);
        } else {
            /* redirection <meta refresh> (souvent dans <noscript>) */
            char mr[URL_MAX], next[URL_MAX];
            if (hop < 5 && r.len < 300000 && meta_refresh((char *)r.body, r.len, mr, sizeof mr)
                && url_resolve(url, mr, next, sizeof next) && strcmp(next, url)) {
                kfree(r.body);
                strncpy(url, next, sizeof url);
                strncpy(b->url, url, sizeof b->url);
                continue;
            }
            int text, scripts;
            page_stats((char *)r.body, r.len, &text, &scripts);
            /* exécution du JavaScript de la page */
            b->js_status[0] = 0;
            int jl = 0;
            char *jh = 0;
            if (strstr((char *)r.body, "ytInitialData")) {
                char yerr[200] = "";
                jh = youtube_page(w, b, (char *)r.body, r.len, &jl, yerr, sizeof yerr);
                if (!wm_alive(w)) { if (jh) kfree(jh); kfree(r.body); return; }
                if (!jh) snprintf(b->js_status, sizeof b->js_status, "YouTube : %s", yerr);
                else { set_html(b, jh, jl); kfree(jh); kfree(r.body);
                       snprintf(b->status, sizeof b->status, "%s", b->js_status);
                       strncpy(b->addr, url, sizeof b->addr); b->addr_len = strlen(b->addr);
                       break; }
            }
            if (!jh && scripts && !b->js_status[0]) jh = run_page_scripts(w, b, (char *)r.body, r.len, &jl);
            if (!wm_alive(w)) { if (jh) kfree(jh); kfree(r.body); return; }
            const char *ph = jh ? jh : (char *)r.body; int plen = jh ? jl : r.len;
            int text2, scripts2;
            page_stats(ph, plen, &text2, &scripts2);
            b->montrer_noscript = text2 < 200;
            if (scripts >= 3 && text2 < 80) {
                int nl; char *h = js_banner(host, ph, plen, &nl);
                set_html(b, h, nl); kfree(h);
            } else set_html(b, ph, plen);
            if (jh) kfree(jh);
        }
        kfree(r.body);
        if (https) snprintf(b->status, sizeof b->status, "Terminé (%d) - %d,%d Ko en %u ms - %s - %s",
                            r.status, r.len / 1024, (r.len % 1024) * 10 / 1024, ms, tls_info.cipher,
                            tls_info.cert_checked ? "certificat vérifié" : "certificat non vérifié");
        else snprintf(b->status, sizeof b->status, "Terminé (%d) - %d,%d Ko en %u ms - connexion non chiffrée", r.status, r.len / 1024, (r.len % 1024) * 10 / 1024, ms);
        if (b->js_status[0]) snprintf(b->status, sizeof b->status, "%s", b->js_status);
        if (via_gw) snprintf(b->status, sizeof b->status, "YouTube via la passerelle du PC (yt-dlp) - %d Ko en %u ms", r.len / 1024, ms);
        strncpy(b->addr, url, sizeof b->addr); b->addr_len = strlen(b->addr);
        if (!b->yt && b->html_len) {                     /* mise en page du site (CSS) */
            char keep[160]; strncpy(keep, b->status, sizeof keep);
            load_styles(w, b);
            if (!wm_alive(w)) return;
            strncpy(b->status, keep, sizeof b->status);
        }
        break;
    }
    if (yt_no_gw && !via_gw)
        snprintf(b->status, sizeof b->status, "Pour regarder les vidéos : lancez tools/passerelle-youtube.sh sur le PC");
    b->loading = false;
}

/* les onglets de toutes les fenêtres : un seul chargement réseau à la fois */
#define MAX_PAGES 32
static browser_t *pages[MAX_PAGES];
static browser_t *en_charge;
static bool demande_en_attente(void) {
    for (int i = 0; i < MAX_PAGES; i++) if (pages[i] && !pages[i]->mort && pages[i]->pending[0]) return true;
    return false;
}

static void load_images(browser_t *b) {
    window_t *w = b->w;
    int gen = b->gen;
    b->images_reste = false;
    if (b->interne) return;
    layout(b, b->largeur > 100 ? b->largeur : 700);   /* la mise en page repère les balises <img> */
    b->img_loading = true;
    int done = 0, good = 0;
    for (int i = 0; i < b->nimgs && b->gen == gen && !b->mort && !demande_en_attente(); i++) {
        img_t *im = &b->imgs[i];
        if (im->state != IMG_WAIT) continue;
        char host[256], path[URL_MAX]; int port; bool https;
        if (!url_split(im->url, host, &port, path, &https)) { im->state = IMG_FAIL; continue; }
        snprintf(b->status, sizeof b->status, "Chargement des images (%d/%d)...", done + 1, b->nimgs);
        wm_dirty(); wm_pump();
        if (!wm_alive(w)) return;
        http_resp_t r;
        bool ok = http_get(host, port, path, https, &r);
        if (!wm_alive(w)) { if (ok) kfree(r.body); return; }
        im->state = IMG_FAIL;
        if (ok && r.status == 200 && r.len > 8) {
            int iw = 0, ih = 0;
            uint32_t *px = 0;
            if (r.body[0] == 0xFF && r.body[1] == 0xD8) px = jpeg_decode(r.body, r.len, &iw, &ih);
            else if (r.body[0] == 0x89 && r.body[1] == 'P' && r.body[2] == 'N' && r.body[3] == 'G') px = png_decode(r.body, r.len, &iw, &ih);
            if (px) { im->px = px; im->nw = iw; im->nh = ih; im->state = IMG_OK; good++; }
        }
        if (ok) kfree(r.body);
        done++;
        b->laid_w = 0;                    /* refait la mise en page avec la vraie taille */
        wm_dirty();
    }
    b->img_loading = false;
    if (b->gen == gen && done) {
        if (good == done) snprintf(b->status, sizeof b->status, "Terminé - %d image%s chargée%s", good, good > 1 ? "s" : "", good > 1 ? "s" : "");
        else snprintf(b->status, sizeof b->status, "Terminé - %d image%s sur %d (les autres sont indisponibles ou dans un format pas encore pris en charge)", good, good > 1 ? "s" : "", done);
    }
    /* interrompu pour un autre onglet : on reviendra finir ses images */
    if (b->gen == gen && !b->pending[0] && !b->mort)
        for (int i = 0; i < b->nimgs; i++) if (b->imgs[i].state == IMG_WAIT) b->images_reste = true;
}

/* les résultats de DuckDuckGo passent par « duckduckgo.com/l/?uddg=adresse », une page vide qui redirige en
 * JavaScript : on lit l'adresse visée et on y va directement */
static void sans_detour(char *url, int max) {
    const char *p = url;
    if (starts(p, "https://")) p += 8; else if (starts(p, "http://")) p += 7; else return;
    if (starts(p, "html.")) p += 5; else if (starts(p, "lite.")) p += 5;
    if (!starts(p, "duckduckgo.com/l/?")) return;
    const char *q = strstr(p, "uddg=");
    if (!q) return;
    char but[URL_MAX]; int n = 0;
    for (q += 5; *q && *q != '&' && n < (int)sizeof but - 1; q++) {
        int c = (uint8_t)*q, h = 0, i = 1;
        if (c == '%') {
            for (; i <= 2; i++) {
                char x = q[i];
                int v = x >= '0' && x <= '9' ? x - '0' : x >= 'a' && x <= 'f' ? x - 'a' + 10 : x >= 'A' && x <= 'F' ? x - 'A' + 10 : -1;
                if (v < 0) break;
                h = h * 16 + v;
            }
            if (i == 3 && h > ' ' && h != 127) { c = h; q += 2; }     /* ni espace ni caractère de contrôle */
        }
        but[n++] = c;
    }
    but[n] = 0;
    if (starts(but, "https://") || starts(but, "http://")) { strncpy(url, but, max - 1); url[max - 1] = 0; }
}

static void naviguer_un(browser_t *b, const char *input, bool push) {
    window_t *w = b->w;
    char url[URL_MAX];
    while (*input == ' ') input++;
    if (!*input) return;
    bool has_space = false, has_dot = false;
    for (const char *c = input; *c; c++) { if (*c == ' ') has_space = true; if (*c == '.') has_dot = true; }
    char cur_host[256] = ""; int cur_port; char cur_path[URL_MAX]; bool cur_https;
    url_split(b->url, cur_host, &cur_port, cur_path, &cur_https);
    bool yt_prefix = !strnicmp(input, "yt ", 3) || !strnicmp(input, "youtube ", 8);
    if (starts(input, "http://") || starts(input, "https://") || starts(input, "btos:") || starts(input, "fichier:")) strncpy(url, input, sizeof url);
    else if (yt_prefix || ((has_space || !has_dot) && is_youtube(cur_host) && stricmp(input, "youtube"))) {   /* recherche YouTube */
        const char *q = input;
        if (yt_prefix) { while (*q && *q != ' ') q++; while (*q == ' ') q++; }
        char enc[400]; url_encode(q, enc, sizeof enc);
        snprintf(url, sizeof url, "https://www.youtube.com/results?search_query=%s", enc);
    }
    else if (!stricmp(input, "youtube")) strcpy(url, "https://www.youtube.com/");
    else if (has_space || !has_dot) {                       /* recherche */
        char enc[400]; url_encode(input, enc, sizeof enc);
        snprintf(url, sizeof url, moteur_adresse(), enc);
    } else snprintf(url, sizeof url, "https://%s", input);
    /* Google n'accepte que les grands navigateurs : la même recherche part vers le moteur choisi */
    if (starts(url, "https://www.google.") && strstr(url, "/search?")) {
        const char *q = strstr(url, "?q=");
        if (!q) q = strstr(url, "&q=");
        if (q) {
            char mots[400]; int n = 0;
            for (q += 3; *q && *q != '&' && n < (int)sizeof mots - 1; q++) mots[n++] = *q;
            mots[n] = 0;
            if (n) snprintf(url, sizeof url, moteur_adresse(), mots);
        }
    }
    sans_detour(url, sizeof url);
    if (push) {
        if (b->pos < b->nhist - 1) b->nhist = b->pos + 1;
        if (b->nhist == 32) { memmove(b->hist[0], b->hist[1], 31 * URL_MAX); b->nhist--; }
        strncpy(b->hist[b->nhist], url, URL_MAX);
        b->pos = b->nhist++;
    }
    b->champ_actif = -1;
    b->gen++;
    int place = b->pos;                   /* la case d'historique de cette page */
    load(b, url);
    if (wm_alive(w) && push && place >= 0 && place == b->pos) strncpy(b->hist[place], b->url, URL_MAX);
    wm_dirty();
}

static void liberer(browser_t *b) {
    if (b == vivant_b) vivant_liberer();
    for (int i = 0; i < MAX_PAGES; i++) if (pages[i] == b) pages[i] = 0;
    if (b->vid) video_close(b->vid);
    yt_free(b);
    css_free(b->css);
    for (int i = 0; i < b->nlinks; i++) kfree(b->links[i]);
    for (int i = 0; i < b->nimgs; i++) if (b->imgs[i].px) kfree(b->imgs[i].px);
    if (b->links) kfree(b->links);
    if (b->runs) kfree(b->runs);
    if (b->pool) kfree(b->pool);
    if (b->html) kfree(b->html);
    kfree(b);
}

/* exécute les demandes en attente, puis finit les images interrompues */
static void planifier(void) {
    if (en_charge) return;
    for (;;) {
        browser_t *b = 0;
        for (int i = 0; i < MAX_PAGES && !b; i++)
            if (pages[i] && !pages[i]->mort && pages[i]->pending[0] && wm_alive(pages[i]->w)) b = pages[i];
        if (b) {
            char u[URL_MAX]; strncpy(u, b->pending, sizeof u);
            b->pending[0] = 0;
            en_charge = b;
            naviguer_un(b, u, b->pending_push);
            if (wm_alive(b->w) && !b->mort && !b->pending[0]) load_images(b);
            en_charge = 0;
        } else {
            for (int i = 0; i < MAX_PAGES && !b; i++)
                if (pages[i] && !pages[i]->mort && pages[i]->images_reste && wm_alive(pages[i]->w)) b = pages[i];
            if (!b) break;
            en_charge = b;
            load_images(b);
            en_charge = 0;
        }
        wm_dirty();
    }
    for (int i = 0; i < MAX_PAGES; i++) if (pages[i] && pages[i]->mort) liberer(pages[i]);
}

/* demandée pendant un chargement : le fichier en cours finit, puis on y va */
static void navigate(browser_t *b, const char *input, bool push) {
    if (b->mort || !*input) return;
    if (starts(input, "btos:") && b != en_charge) {   /* page interne : pas de réseau, on n'attend personne */
        b->pending[0] = 0;
        naviguer_un(b, input, push);
        return;
    }
    strncpy(b->pending, input, sizeof b->pending - 1);
    b->pending_push = push;
    planifier();
}

/* ================================================================ interface « page » (utilisée par btnav.c) */
/* le script a changé la page : on remet le nouveau HTML sans recharger les images ni remonter en haut */
static void page_actualiser(browser_t *b) {
    dom_appel_t a = { vivant, 0, 0, 0, false, 0, 0 };
    kjs_sur_pile(sp_html, &a);
    if (!a.r) return;
    if (b->html) kfree(b->html);
    b->html = kmalloc(a.n + 1);
    memcpy(b->html, a.r, a.n);
    b->html[a.n] = 0;
    b->html_len = a.n;
    kfree(a.r);
    b->laid_w = 0;
    b->nchamps = 0;
    b->champ_actif = -1;
    b->hover_link = -1;
    wm_dirty();
}

static bool in_r(rect_t r, int x, int y) { return x >= r.x && y >= r.y && x < r.x + r.w && y < r.y + r.h; }

static bool nuit;                       /* la page en cours de dessin est en mode sombre */
/* mode sombre : on retourne la luminosité en gardant la teinte (le blanc devient bleu nuit, le texte devient clair) */
static uint32_t teinte(uint32_t c) {
    if (!nuit) return c;
    int r = (c >> 16) & 255, g = (c >> 8) & 255, bl = c & 255;
    int mx = r > g ? r : g, mn = r < g ? r : g;
    if (bl > mx) mx = bl;
    if (bl < mn) mn = bl;
    int k = 255 - mx - mn;
    r = 22 + (r + k) * 218 / 255; g = 24 + (g + k) * 218 / 255; bl = 38 + (bl + k) * 210 / 255;
    return (c & 0xFF000000u) | (r << 16) | (g << 8) | bl;
}

static void draw_img(surface_t *s, img_t *im, int x, int y, int w, int h, bool hover) {
    if (im->state != IMG_OK) {
        fill_round(s, x, y, w, h, 8, RGBA(20, 24, 40, im->state == IMG_WAIT ? 25 : 15));
        return;
    }
    rect_t k = s->clip;
    int r = w > 60 && h > 60 ? 10 : 0;
    for (int j = 0; j < h; j++) {
        int ty = y + j;
        if (ty < k.y || ty >= k.y + k.h) continue;
        const uint32_t *srow = im->px + (j * im->nh / h) * im->nw;
        int inset = 0;
        if (r) {
            int yy = j < r ? r - j : (j >= h - r ? j - (h - r) + 1 : 0);
            if (yy) { int q = 0; while ((q + 1) * (q + 1) <= r * r - yy * yy) q++; inset = r - q; }
        }
        for (int i = inset; i < w - inset; i++) {
            int tx = x + i;
            if (tx < k.x || tx >= k.x + k.w) continue;
            uint32_t c = srow[i * im->nw / w], a = c >> 24;      /* PNG : transparence */
            if (!a) continue;
            uint32_t *dst = &s->px[ty * s->w + tx];
            uint32_t v = a == 255 ? c : blend(*dst, c, a);
            *dst = hover ? blend(v, RGB(255, 255, 255), 30) : v;
        }
    }
}

static int link_at(browser_t *b, rect_t pr, int x, int y) {
    for (int i = 0; i < b->nruns; i++) {
        run_t *rn = &b->runs[i];
        if (rn->font == F_IMG) {
            int ry = pr.y + rn->y - b->scroll;
            if (rn->link >= 0 && x >= pr.x + rn->x && x < pr.x + rn->x + rn->w && y >= ry && y < ry + rn->h) return rn->link;
            continue;
        }
        if (rn->link < 0 || rn->font >= F_BULLET) continue;
        const font_t *f = fnt(rn->font);
        int ry = pr.y + rn->y - b->scroll;
        if (x >= pr.x + rn->x && x < pr.x + rn->x + text_width(f, b->pool + rn->off) && y >= ry && y < ry + f->height) return rn->link;
    }
    return -1;
}

/* en mode lecture la page tient dans une colonne centrée */
static rect_t colonne(const browser_t *b, rect_t pr) {
    if (b->lecture && !b->interne && pr.w > 660) { pr.x += (pr.w - 660) / 2; pr.w = 660; }
    return pr;
}

/* le fond d'un bloc : ombre portée, couleur ou dégradé, puis bordures */
static void dessiner_bloc(surface_t *s, const run_t *r, int x, int y) {
    int w = r->w, h = r->h, rad = r->radius;
    if (w <= 0 || h <= 0) return;
    if (rad > h / 2) rad = h / 2;
    if (r->flags & RF_OMBRE)
        for (int k = 3; k >= 1; k--) fill_round(s, x - k + 1, y + 2, w + 2 * k - 2, h + k, rad + k, RGBA(16, 24, 40, 12));
    if ((r->color >> 24) >= 8) {
        if (rad) fill_round(s, x, y, w, h, rad, teinte(r->color));
        else fill_rect(s, x, y, w, h, teinte(r->color));
        if ((r->bg >> 24) >= 8) {                               /* dégradé, par bandes, sans toucher aux coins arrondis */
            bool v = r->flags & RF_DEGRADE_V;
            int n = v ? h : w;
            if (rad) {                                          /* les coins du côté « fin » prennent la seconde couleur */
                if (v) fill_round(s, x, y + h - 2 * rad - 1, w, 2 * rad + 1, rad, teinte(r->bg));
                else fill_round(s, x + w - 2 * rad - 1, y, 2 * rad + 1, h, rad, teinte(r->bg));
            }
            for (int i = 0; i < n; i += 3) {
                uint32_t a = r->color, z = r->bg;
                int t = n > 1 ? i * 255 / (n - 1) : 0;
                uint32_t c = RGB((((a >> 16) & 255) * (255 - t) + ((z >> 16) & 255) * t) / 255,
                                 (((a >> 8) & 255) * (255 - t) + ((z >> 8) & 255) * t) / 255,
                                 ((a & 255) * (255 - t) + (z & 255) * t) / 255);
                int bord = i < rad ? rad - i : i > n - 1 - rad ? rad - (n - 1 - i) : 0;
                if (i + 3 > n - rad && rad) bord = rad;
                if (v) fill_rect(s, x + bord, y + i, w - 2 * bord, i + 3 > h ? h - i : 3, teinte(c));
                else fill_rect(s, x + i, y + bord, i + 3 > w ? w - i : 3, h - 2 * bord, teinte(c));
            }
        }
    }
    bool pareil = r->bw[0] && r->bw[0] == r->bw[1] && r->bw[0] == r->bw[2] && r->bw[0] == r->bw[3]
                  && r->bc[0] == r->bc[1] && r->bc[0] == r->bc[2] && r->bc[0] == r->bc[3];
    if (pareil) {
        for (int t = 0; t < r->bw[0] && t < 6; t++) stroke_round(s, x + t, y + t, w - 2 * t, h - 2 * t, rad > t ? rad - t : 0, teinte(r->bc[0]));
        return;
    }
    if (r->bw[0]) fill_rect(s, x + rad, y, w - 2 * rad, r->bw[0], teinte(r->bc[0]));
    if (r->bw[2]) fill_rect(s, x + rad, y + h - r->bw[2], w - 2 * rad, r->bw[2], teinte(r->bc[2]));
    if (r->bw[3]) fill_rect(s, x, y + rad, r->bw[3], h - 2 * rad, teinte(r->bc[3]));
    if (r->bw[1]) fill_rect(s, x + w - r->bw[1], y + rad, r->bw[1], h - 2 * rad, teinte(r->bc[1]));
}

void page_peindre(browser_t *b, surface_t *s, rect_t plein, bool sombre) {
    rect_t pr = colonne(b, plein);
    b->largeur = pr.w;
    if (b->laid_w != pr.w) layout(b, pr.w);
    nuit = sombre && !b->yt;
    if (b->yt) yt_theme(sombre);
    uint32_t fond = b->yt ? YT_FOND : b->lecture ? RGB(247, 240, 225) : b->page_bg ? b->page_bg : RGB(252, 252, 255);
    fill_round(s, plein.x, plein.y, plein.w, plein.h, 12, teinte(fond));
    if (b->yt) yt_render(b, 0, pr);
    int max_scroll = b->doc_h - pr.h; if (max_scroll < 0) max_scroll = 0;
    if (b->scroll > max_scroll) b->scroll = max_scroll;
    if (b->scroll < 0) b->scroll = 0;
    surface_t pc = *s; set_clip(&pc, (rect_t){ pr.x, pr.y + 2, pr.w, pr.h - 4 });
    if (b->yt) yt_render(b, s, pr);
    for (int i = 0; i < (b->yt ? 0 : b->nruns); i++) {
        run_t *rn = &b->runs[i];
        int y = pr.y + rn->y - b->scroll;
        if (y > pr.y + pr.h || y + ((rn->font == F_IMG || rn->font == F_VIDEO || rn->font == F_BOX || rn->font == F_FIELD) ? rn->h : 40) < pr.y) continue;
        if (rn->font == F_BOX) {                                     /* fond d'un bloc (background) */
            if (rn->h > 0 && !b->lecture) dessiner_bloc(&pc, rn, pr.x + rn->x, y);
            continue;
        }
        if (rn->font == F_VIDEO) { video_draw(b->vid, &pc, pr.x + rn->x, y, rn->w, rn->h); continue; }
        if (rn->font == F_FIELD) {                                   /* case de saisie */
            champ_t *ch = &b->champs[rn->off];
            bool actif = b->champ_actif == rn->off;
            int x = pr.x + rn->x;
            int rc = rn->radius ? rn->radius : 8;
            fill_round(&pc, x, y, rn->w, rn->h, rc, teinte(RGB(255, 255, 255)));
            stroke_round(&pc, x, y, rn->w, rn->h, rc, actif ? ACC : teinte(rn->bw[0] ? rn->bc[0] : RGBA(20, 24, 40, 90)));
            for (int t = 1; t < rn->bw[0] && t < 3; t++) stroke_round(&pc, x + t, y + t, rn->w - 2 * t, rn->h - 2 * t, rc - t, actif ? ACC : teinte(rn->bc[0]));
            char montre[256];
            strncpy(montre, ch->val, sizeof montre);
            if (ch->secret) { int n = 0; for (const char *q = ch->val; *q; q++) if ((*q & 0xC0) != 0x80) montre[n++] = '*'; montre[n] = 0; }
            const char *aff = montre;
            while (*aff && text_width(font_ui, aff) > rn->w - 20) { aff++; while ((*aff & 0xC0) == 0x80) aff++; }  /* on voit la fin */
            surface_t ci = pc;                                       /* rien ne dépasse de la case */
            int y0 = y + (rn->h - font_ui->height) / 2;
            if (ch->val[0]) draw_text(&ci, font_ui, x + 8, y0, aff, teinte(INK));
            else if (ch->aide[0] && !actif) draw_text(&ci, font_ui, x + 8, y0, ch->aide, teinte(RGBA(20, 24, 40, 110)));
            if (actif) fill_rect(&ci, x + 9 + text_width(font_ui, ch->val[0] ? aff : ""), y + 6, 2, rn->h - 12, ACC);
            continue;
        }
        if (rn->font == F_HR) { fill_rect(&pc, pr.x + rn->x, y, rn->len, rn->bw[0] ? rn->bw[0] : 1, teinte(rn->bw[0] ? rn->bc[0] : RGBA(20, 24, 40, 50))); continue; }
        if (rn->font == F_BULLET) { fill_circle(&pc, pr.x + rn->x + 3, y, 3, ACC); continue; }
        if (rn->font == F_IMG) { draw_img(&pc, &b->imgs[rn->off], pr.x + rn->x, y, rn->w, rn->h, rn->link >= 0 && rn->link == b->hover_link); continue; }
        const font_t *f = fnt(rn->font);
        bool hov = rn->link >= 0 && rn->link == b->hover_link;
        uint32_t col = teinte(hov && !rn->bg ? RGB(30, 50, 180) : rn->color);
        if ((rn->bg >> 24) >= 16 || rn->bw[0]) {                     /* bouton ou étiquette : un seul fond par ligne */
            run_t *pv = i ? &b->runs[i - 1] : 0;
            if (!pv || pv->font >= F_FIELD || pv->y != rn->y || pv->w != rn->w || pv->bg != rn->bg || !rn->w) {
                int dernier = i;
                while (dernier + 1 < b->nruns && b->runs[dernier + 1].y == rn->y && b->runs[dernier + 1].w == rn->w
                       && b->runs[dernier + 1].font < F_FIELD && b->runs[dernier + 1].bg == rn->bg && rn->w) dernier++;
                run_t *z = &b->runs[dernier];
                int x0 = pr.x + rn->x - rn->bw[1], x1 = pr.x + z->x + text_width(fnt(z->font), b->pool + z->off) + z->bw[3];
                int hh = f->height + 2 * rn->bw[2], y0 = y - rn->bw[2];
                int rad = rn->radius < hh / 2 ? rn->radius : hh / 2;
                if ((rn->bg >> 24) >= 16) {
                    uint32_t bgc = hov ? blend(rn->bg, RGB(255, 255, 255), 40) | (rn->bg & 0xFF000000u) : rn->bg;
                    bgc = teinte(bgc);
                    if (rad) fill_round(&pc, x0, y0, x1 - x0, hh, rad, bgc);
                    else fill_rect(&pc, x0, y0, x1 - x0, hh, bgc);
                }
                for (int t = 0; t < rn->bw[0] && t < 4; t++)
                    stroke_round(&pc, x0 + t, y0 + t, x1 - x0 - 2 * t, hh - 2 * t, rad > t ? rad - t : 0, teinte(rn->bc[0]));
            }
        }
        draw_text(&pc, f, pr.x + rn->x, y, b->pool + rn->off, col);
        if (rn->link >= 0 && (!(rn->flags & RF_NOUL) || hov)) {
            int ux = pr.x + rn->x;
            run_t *pv = i ? &b->runs[i - 1] : 0;
            if (pv && pv->link == rn->link && pv->y == rn->y && pv->font < F_BULLET) ux = pr.x + pv->x + text_width(fnt(pv->font), b->pool + pv->off);
            fill_rect(&pc, ux, y + f->ascent + 2, pr.x + rn->x + text_width(f, b->pool + rn->off) - ux, 1, hov ? col : (col & 0xFFFFFFu) | 0x6E000000u);
        }
    }
    if (max_scroll > 0) {
        int th = pr.h * pr.h / b->doc_h; if (th < 30) th = 30;
        int ty = plein.y + 4 + (plein.h - 8 - th) * b->scroll / max_scroll;
        fill_round(s, plein.x + plein.w - 10, ty, 6, th, 3, teinte(RGBA(20, 24, 40, 70)));
    }
    nuit = false;
}

static void go_history(browser_t *b, int delta) {
    int np = b->pos + delta;
    if (np < 0 || np >= b->nhist) return;
    b->pos = np;
    char u[URL_MAX]; strncpy(u, b->hist[np], sizeof u);
    navigate(b, u, false);
}

static void envoyer(browser_t *b, int form) {
    if (form < 0 || form >= MAX_FORMS) {                 /* case sans formulaire : on cherche ce qui est tapé */
        if (b->champ_actif >= 0 && b->champs[b->champ_actif].val[0]) {
            char q[256]; strncpy(q, b->champs[b->champ_actif].val, sizeof q);
            navigate(b, q, true);
        }
        return;
    }
    formulaire_t *fo = &b->forms[form];
    /* la recherche de DuckDuckGo Lite envoie en « POST » mais accepte la même requête dans l'adresse */
    if (fo->post && !strstr(b->url, "duckduckgo.com/")) {   /* connexions, commentaires : pas encore */
        snprintf(b->status, sizeof b->status, "Ce formulaire (envoi « POST ») n'est pas encore pris en charge.");
        wm_dirty();
        return;
    }
    char url[URL_MAX];
    if (!fo->action[0] || !url_resolve(b->url, fo->action, url, sizeof url)) strncpy(url, b->url, sizeof url);
    for (char *c = url; *c; c++) if (*c == '?' || *c == '#') { *c = 0; break; }
    int n = strlen(url);
    char sep = '?';
    for (int i = 0; i < b->nchamps && n < (int)sizeof url - 8; i++) {
        champ_t *c = &b->champs[i];
        if (c->form != form || !c->nom[0]) continue;
        char nom[200], val[400];
        url_encode(c->nom, nom, sizeof nom);
        url_encode(c->val, val, sizeof val);
        if ((int)(strlen(nom) + strlen(val)) + n + 3 >= (int)sizeof url) continue;
        n += snprintf(url + n, sizeof url - n, "%c%s=%s", sep, nom, val);
        sep = '&';
    }
    navigate(b, url, true);
}

void page_clic(browser_t *b, rect_t plein, int x, int y) {
    window_t *w = b->w;
    rect_t pr = colonne(b, plein);
    if (b->yt && yt_click(w, b, pr, x, y)) return;
    b->champ_actif = -1;
    for (int i = 0; i < b->nruns; i++) {               /* clic dans une case de saisie */
        run_t *rn = &b->runs[i];
        if (rn->font != F_FIELD) continue;
        int rx = pr.x + rn->x, ry = pr.y + rn->y - b->scroll;
        if (x >= rx && x < rx + rn->w && y >= ry && y < ry + rn->h && y >= pr.y) { b->champ_actif = rn->off; wm_dirty(); return; }
    }
    for (int i = 0; i < b->nruns; i++) {               /* clic sur le lecteur vidéo */
        run_t *rn = &b->runs[i];
        if (rn->font != F_VIDEO) continue;
        int rx = pr.x + rn->x, ry = pr.y + rn->y - b->scroll;
        if (x >= rx && x < rx + rn->w && y >= ry && y < ry + rn->h && y >= pr.y) { video_click(b->vid, x - rx, y - ry, rn->w, rn->h); return; }
    }
    int l = link_at(b, pr, x, y);
    if (l >= 0 && l < b->nlinks) {
        const char *cible = b->links[l];
        char suite[URL_MAX + 40];
        if (starts(cible, "btclic:")) {
            int n = 0;
            const char *p = cible + 7;
            for (; *p >= '0' && *p <= '9'; p++) n = n * 10 + *p - '0';
            strncpy(suite, *p == ' ' ? p + 1 : "", sizeof suite - 1); suite[sizeof suite - 1] = 0;
            cible = suite;                        /* l'action habituelle, si la page ne la refuse pas */
            if (vivant && vivant_b == b && !b->loading && !vivant_occupe && !vivant_a_jeter) {
                dom_appel_t a = { vivant, 0, n, 0, false, 0, 0 };
                vivant_occupe = true;
                for (int i = 0; i < b->nchamps && !vivant_a_jeter; i++) {      /* les scripts voient ce qui a été tapé */
                    if (b->champs[i].js < 0 || b->champs[i].cache) continue;
                    dom_appel_t s = { vivant, b->champs[i].val, b->champs[i].js, 0, false, 0, 0 };
                    kjs_sur_pile(sp_saisie, &s);
                }
                kjs_sur_pile(sp_clic, &a);
                vivant_occupe = false;
                if (vivant_a_jeter) { vivant_liberer(); return; }      /* l'onglet a été fermé ou a changé de page */
                int quoi = a.n;
                const char *ailleurs = js_dom_adresse(vivant);
                char u[URL_MAX];
                if (ailleurs && url_resolve(b->url, ailleurs, u, sizeof u)) { navigate(b, u, true); return; }
                if (quoi & 2) page_actualiser(b);
                if (quoi & 1) { wm_dirty(); return; }
            }
        }
        if (starts(cible, "btos:envoyer:")) {
            int n = 0;
            for (const char *p = cible + 13; *p >= '0' && *p <= '9'; p++) n = n * 10 + *p - '0';
            envoyer(b, n);
            return;
        }
        if (!*cible || *cible == '#' || starts(cible, "javascript:")) { wm_dirty(); return; }
        char u[URL_MAX];
        if (url_resolve(b->url, cible, u, sizeof u)) navigate(b, u, true);
    }
}

bool page_survol(browser_t *b, rect_t pr, int x, int y) {
    int l = in_r(pr, x, y) ? link_at(b, colonne(b, pr), x, y) : -1;
    if (l == b->hover_link) return false;
    b->hover_link = l;
    return true;
}

bool page_touche(browser_t *b, int k) {
    window_t *w = b->w;
    if (b->champ_actif >= 0 && b->champ_actif < b->nchamps) {     /* on tape dans une case de la page */
        champ_t *c = &b->champs[b->champ_actif];
        int n = strlen(c->val);
        if (k == '\n') { envoyer(b, c->form); return true; }
        if (k == 27) { b->champ_actif = -1; return true; }
        if (k == '\b') { while (n > 0 && ((uint8_t)c->val[n - 1] & 0xC0) == 0x80) n--; if (n) n--; c->val[n] = 0; return true; }
        if (k >= 32 && k < 256) {
            if (n < (int)sizeof c->val - 3) {
                if (k < 0x80) c->val[n++] = k;
                else { c->val[n++] = 0xC0 | (k >> 6); c->val[n++] = 0x80 | (k & 0x3F); }
                c->val[n] = 0;
            }
            return true;
        }
    }
    if (b->yt && yt_key(w, b, k)) return true;         /* recherche YouTube tapée directement */
    if (k == KEY_DOWN) b->scroll += 40;
    else if (k == KEY_UP) b->scroll -= 40;
    else if (k == ' ') b->scroll += 300;
    else if (k == KEY_HOME) b->scroll = 0;
    else if (k == KEY_END) b->scroll = 1 << 30;
    else if (k == '\b') go_history(b, -1);
    else return false;
    return true;
}

browser_t *page_creer(window_t *w) {
    int i = 0;
    while (i < MAX_PAGES && pages[i]) i++;
    if (i == MAX_PAGES) return 0;
    browser_t *b = kcalloc(sizeof *b);
    if (!b) return 0;
    b->w = w; b->hover_link = -1; b->pos = -1; b->champ_actif = -1;
    pages[i] = b;
    return b;
}

void page_fermer(browser_t *b) {
    b->mort = true;
    b->pending[0] = 0;
    if (b->vid) { video_close(b->vid); b->vid = 0; }
    if (b != en_charge) liberer(b);
}

void page_naviguer(browser_t *b, const char *saisie, bool empiler) { navigate(b, saisie, empiler); }
void page_historique(browser_t *b, int sens) { go_history(b, sens); }
bool page_peut(const browser_t *b, int sens) { return b->pos + sens >= 0 && b->pos + sens < b->nhist; }
const char *page_url(const browser_t *b) { return b->pending[0] && !b->url[0] ? b->pending : b->url; }
const char *page_titre(const browser_t *b) { return b->title; }
bool page_occupee(const browser_t *b) { return b->loading || b->pending[0]; }
bool page_sure(const browser_t *b) { return b->secure && starts(b->url, "https://"); }
bool page_en_erreur(const browser_t *b) { return b->erreur; }
int *page_defilement(browser_t *b) { return &b->scroll; }
void page_hors_saisie(browser_t *b) { b->champ_actif = -1; }
void page_lecture(browser_t *b, bool oui) { if (b->lecture != oui) { b->lecture = oui; b->laid_w = 0; b->scroll = 0; } }
bool page_en_lecture(const browser_t *b) { return b->lecture; }

void page_hote(const char *url, char *out, int max) {
    char h[256] = ""; int port; char chemin[URL_MAX]; bool https;
    url_split(url, h, &port, chemin, &https);
    strncpy(out, h, max - 1); out[max - 1] = 0;
}

void page_statut(browser_t *b, char *out, int max) {
    char u[URL_MAX];
    const char *cible = b->hover_link >= 0 && b->hover_link < b->nlinks ? b->links[b->hover_link] : 0;
    if (cible && starts(cible, "btclic:")) {                 /* zone qui réagit par script : on montre où elle mène */
        while (*cible && *cible != ' ') cible++;
        cible = *cible && cible[1] && cible[1] != '#' && !starts(cible + 1, "javascript:") ? cible + 1 : 0;
        if (!cible) { snprintf(out, max, "%s", b->status); return; }
    }
    if (cible && url_resolve(b->url, cible, u, sizeof u))
        snprintf(out, max, "%s", starts(u, "btos:envoyer:") ? "Envoyer le formulaire" : u);
    else snprintf(out, max, "%s", b->status);
}
