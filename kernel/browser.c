/* BTOS — Navigateur web écrit de zéro.
 * Chargement HTTP via la pile réseau de BTOS, analyse HTML tolérante, mise en page
 * (titres, paragraphes, listes, liens, texte préformaté), historique, molette. */
#include "wm.h"
#include "net.h"
#include "tls.h"
#include "jpeg.h"
#include "js.h"
#include "jsrun.h"
#include "vfs.h"
#include "video.h"

static const uint32_t INK = RGB(20, 24, 40);
static const uint32_t LINK = RGB(60, 90, 230);
static const uint32_t ACC = RGB(80, 120, 255);
#define HOME "btos:accueil"

/* ================================================================ structures */
enum { F_UI, F_BOLD, F_H1, F_H2, F_MONO, F_VIDEO = 252, F_IMG = 253, F_BULLET = 254, F_HR = 255 };
typedef struct { int x, y; int off, len; uint8_t font; uint32_t color; int16_t link; int16_t w, h; } run_t;

/* image d'une page : chargée après le texte */
enum { IMG_WAIT, IMG_OK, IMG_FAIL };
typedef struct { char url[512]; int state; int nw, nh; uint32_t *px; } img_t;
#define MAX_IMGS 48

typedef struct ytpage ytpage_t;              /* vue YouTube (voir plus bas) */

typedef struct {
    char url[512], title[128];
    char *html; int html_len;
    /* mise en page */
    run_t *runs; int nruns, cap_runs;
    char *pool; int pool_len, pool_cap;
    char **links; int nlinks, cap_links;
    int doc_h, laid_w, scroll;
    /* interface */
    char addr[512]; int addr_len; bool addr_focus, addr_fresh;
    char hist[32][512]; int nhist, pos;
    int hover_link;
    bool loading, secure;
    img_t imgs[MAX_IMGS]; int nimgs;
    bool img_loading, pending_push; char pending[512]; int gen;
    char js_status[200];
    char status[160];
    video_t *vid; char vsrc[512];         /* lecteur de la balise <video> (un seul par page) */
    ytpage_t *yt;                          /* page YouTube dessinée par BTOS (sinon nul) */
} browser_t;

static const font_t *fnt(int f) {
    switch (f) { case F_BOLD: return font_bold; case F_H1: return font_big; case F_H2: return font_h2; case F_MONO: return font_mono; }
    return font_ui;
}

/* ================================================================ pages internes */
static const char *home_html =
    "<title>Accueil</title>"
    "<h1>Navigateur BTOS</h1>"
    "<p>Bienvenue ! Ce navigateur a été écrit de zéro pour BTOS : la pile réseau (TCP/IP), "
    "le chargement des pages et l'affichage sont faits maison.</p>"
    "<p>Tapez une adresse ou des mots-clés dans la barre en haut, puis appuyez sur Entrée.</p>"
    "<h2>Sites à essayer</h2>"
    "<ul>"
    "<li><a href=\"http://info.cern.ch/hypertext/WWW/TheProject.html\">info.cern.ch</a> : le tout premier site web de l'histoire (1991)</li>"
    "<li><a href=\"http://frogfind.com\">FrogFind</a> : moteur de recherche conçu pour les navigateurs légers</li>"
    "<li><a href=\"http://68k.news\">68k.news</a> : l'actualité du jour, en version légère</li>"
    "<li><a href=\"http://neverssl.com\">neverssl.com</a> : page de test sans chiffrement</li>"
    "<li><a href=\"btos:distant\">Le vrai YouTube</a> : ouvre l'Écran distant, qui affiche un vrai Chrome lancé sur ton PC</li>"
    "<li><a href=\"https://www.youtube.com/\">YouTube version BTOS</a> : affiché par le moteur JavaScript de BTOS (tapez « yt » suivi de mots-clés)</li>"
    "<li><a href=\"https://fr.wikipedia.org\">Wikipédia</a> : l'encyclopédie libre (https)</li>"
    "<li><a href=\"https://lite.duckduckgo.com/lite/\">DuckDuckGo Lite</a> : moteur de recherche, version légère (https)</li>"
    "<li><a href=\"https://text.npr.org\">text.npr.org</a> : actualités en version texte (https)</li>"
    "<li><a href=\"https://example.com\">example.com</a> : la page d'exemple officielle du web</li>"
    "<li><a href=\"http://textfiles.com\">textfiles.com</a> : archives de textes des années 80-90</li>"
    "</ul>"
    "<h2>Bon à savoir</h2>"
    "<ul>"
    "<li>Les sites sécurisés (https) fonctionnent grâce au chiffrement TLS 1.3 de BTOS. Le cadenas est orange : "
    "la connexion est chiffrée, mais l'identité du site n'est pas encore vérifiée. N'entrez pas de mot de passe.</li>"
    "<li>Le moteur JavaScript de BTOS exécute les scripts simples des pages. Les très gros sites (YouTube, réseaux "
    "sociaux) demandent encore bien plus : ils restent presque vides.</li>"
    "<li>Les images JPEG s'affichent ; les autres formats arrivent ensuite.</li>"
    "<li>Raccourcis : molette ou flèches pour défiler, Retour arrière pour revenir en arrière.</li>"
    "</ul>";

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
    if (*p == '/') strncpy(path, p, 400);
    else snprintf(path, 400, "/%s", p);
    for (char *c = path; *c; c++) if (*c == '#') { *c = 0; break; }
    return host[0] != 0;
}

static void normalize_path(char *url) {
    char *start = strstr(url, "://");
    if (!start) return;
    char *path = start + 3;
    while (*path && *path != '/') path++;
    if (!*path) return;
    char out[512]; int n = 0;
    char *q = path; char *query = 0;
    for (char *c = path; *c; c++) if (*c == '?') { query = c; break; }
    while (*q && q != query && n < 500) {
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
    char tail[512] = "";
    if (query) strncpy(tail, query, sizeof tail);
    snprintf(path, 512 - (path - url), "%s%s", out, tail);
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
    normalize_path(out);
    return true;
}

/* ================================================================ mise en page HTML */
typedef struct {
    browser_t *b;
    int left, right, x, y, indent;
    int line_first;          /* premier run de la ligne courante */
    int line_h;
    bool space, line_empty;
    int gap;                 /* espace vertical déjà ajouté (évite les doublons) */
    int heading, bold, mono, pre, link;
    int list_n[8]; int list_depth;
    char word[512]; int wlen;
    uint32_t color;
} lay_t;

static int cur_font(lay_t *L) {
    if (L->heading == 1) return F_H1;
    if (L->heading == 2) return F_H2;
    if (L->heading >= 3) return F_BOLD;
    if (L->mono || L->pre) return F_MONO;
    if (L->bold) return F_BOLD;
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
    return &b->runs[b->nruns++];
}

static void finish_line(lay_t *L) {
    browser_t *b = L->b;
    int asc = 0, h = 0;
    int desc = 0;
    for (int i = L->line_first; i < b->nruns; i++) {
        if (b->runs[i].font == F_IMG || b->runs[i].font == F_VIDEO) { if (b->runs[i].h > asc) asc = b->runs[i].h; continue; }
        if (b->runs[i].font >= F_BULLET) continue;
        const font_t *f = fnt(b->runs[i].font);
        if (f->ascent > asc) asc = f->ascent;
        if (f->height - f->ascent > desc) desc = f->height - f->ascent;
    }
    h = asc + desc;
    if (!h) h = fnt(cur_font(L))->height;
    for (int i = L->line_first; i < b->nruns; i++)
        if (b->runs[i].font == F_BULLET) b->runs[i].y = L->y + asc * 6 / 10;
        else if (b->runs[i].font == F_IMG || b->runs[i].font == F_VIDEO) b->runs[i].y = L->y + asc - b->runs[i].h;
        else if (b->runs[i].font != F_HR) b->runs[i].y = L->y + asc - fnt(b->runs[i].font)->ascent;
    L->y += h + 4;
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

static void emit(lay_t *L, const char *s, int n, uint32_t color) {
    if (!n) return;
    browser_t *b = L->b;
    int f = cur_font(L);
    char tmp[512]; memcpy(tmp, s, n); tmp[n] = 0;
    int w = text_width(fnt(f), tmp);
    int sp = L->space && !L->line_empty ? fnt(f)->glyphs[0].adv : 0;
    if (!L->pre && !L->line_empty && L->x + sp + w > L->right) { newline(L, false); sp = 0; }
    L->x += sp;
    run_t *r = run_add(b);
    r->x = L->x; r->y = L->y; r->off = pool_add(b, s, n); r->len = n; r->font = f;
    r->color = L->link >= 0 ? LINK : color; r->link = L->link;
    L->x += w;
    L->line_empty = false; L->space = false; L->gap = 0;
}

static void flush_word(lay_t *L) {
    if (L->wlen) { emit(L, L->word, L->wlen, L->color); L->wlen = 0; }
}

static void put_cp(lay_t *L, int cp) {
    if (L->wlen > 500) flush_word(L);
    if (cp > 255) {
        const char *rep = "?";
        if (cp == 0x2019 || cp == 0x2018) rep = "'";
        else if (cp == 0x201C || cp == 0x201D) rep = "\"";
        else if (cp == 0x2013 || cp == 0x2014) rep = "-";
        else if (cp == 0x2026) rep = "...";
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
            if (tag[j] == '&' && !strncmp(tag + j, "&amp;", 5)) { out[n++] = '&'; j += 5; continue; }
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
    char u[512];
    if (!url_resolve(b->url, src, u, sizeof u)) return -1;
    for (int i = 0; i < b->nimgs; i++) if (!strcmp(b->imgs[i].url, u)) return i;
    if (b->nimgs >= MAX_IMGS) return -1;
    img_t *im = &b->imgs[b->nimgs];
    strncpy(im->url, u, sizeof im->url);
    im->state = IMG_WAIT; im->px = 0; im->nw = im->nh = 0;
    return b->nimgs++;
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
    lay_t L; memset(&L, 0, sizeof L);
    L.b = b; L.left = 28; L.right = width - 28; L.x = L.left; L.y = 22;
    L.line_empty = true; L.link = -1; L.color = INK;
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
            while (s < end && (((*s | 32) >= 'a' && (*s | 32) <= 'z') || (*s >= '0' && *s <= '9') || *s == '!') && n < 15) name[n++] = *s++;
            name[n] = 0;
            const char *tag = s; const char *e = s;
            char q = 0;
            while (e < end && (q || *e != '>')) { if (*e == '"' || *e == '\'') q = q == *e ? 0 : (q ? q : *e); e++; }
            int tlen = e - tag;
            p = e < end ? e + 1 : end;

            /* balises dont le contenu est ignoré */
            if (!close && (is(name, "script") || is(name, "style") || is(name, "svg") || is(name, "template"))) {
                char endtag[24]; snprintf(endtag, sizeof endtag, "</%s", name);
                int el = strlen(endtag);
                while (p < end && strnicmp(p, endtag, el)) p++;
                while (p < end && *p != '>') p++;
                if (p < end) p++;
                continue;
            }
            if (is(name, "title")) { in_title = !close; continue; }
            if (is(name, "head")) { in_head = !close; continue; }
            if (is(name, "body")) { in_head = false; continue; }
            if (in_head) continue;

            bool block = is(name, "p") || is(name, "div") || is(name, "section") || is(name, "article") || is(name, "header")
                || is(name, "footer") || is(name, "nav") || is(name, "main") || is(name, "form") || is(name, "aside")
                || is(name, "table") || is(name, "center") || is(name, "address") || is(name, "figure") || is(name, "dl")
                || is(name, "dt") || is(name, "dd") || is(name, "tr") || is(name, "fieldset");
            flush_word(&L);
            if (block) { vgap(&L, is(name, "p") || is(name, "table") ? 10 : 2); if (is(name, "dd")) L.x += 24; continue; }
            if (name[0] == 'h' && name[1] >= '1' && name[1] <= '6' && !name[2]) {
                vgap(&L, close ? 8 : 16);
                L.heading = close ? 0 : name[1] - '0';
                continue;
            }
            if (is(name, "br")) { if (L.line_empty) L.y += fnt(cur_font(&L))->height + 4; newline(&L, false); continue; }
            if (is(name, "hr")) {
                vgap(&L, 8);
                run_t *r = run_add(b); r->x = L.left; r->y = L.y; r->len = L.right - L.left; r->font = F_HR; r->link = -1; r->off = 0; r->color = 0;
                L.y += 10; L.gap = 10;
                continue;
            }
            if (is(name, "ul") || is(name, "ol") || is(name, "blockquote")) {
                vgap(&L, L.list_depth ? 2 : 8);
                if (!close) { if (L.list_depth < 8) L.list_n[L.list_depth] = is(name, "ol") ? 1 : 0; L.list_depth++; L.indent += 26; }
                else { if (L.list_depth) L.list_depth--; L.indent -= 26; if (L.indent < 0) L.indent = 0; }
                L.x = L.left + L.indent;
                continue;
            }
            if (is(name, "li")) {
                if (close) { newline(&L, false); continue; }
                newline(&L, false);
                L.gap = 0; L.y += 3;
                int d = L.list_depth ? L.list_depth - 1 : 0;
                char bullet[12];
                run_t *r = run_add(b);
                if (d < 8 && L.list_n[d]) {
                    snprintf(bullet, sizeof bullet, "%d.", L.list_n[d]++);
                    int bw = text_width(fnt(cur_font(&L)), bullet);
                    r->x = L.left + L.indent - bw - 8; r->off = pool_add(b, bullet, strlen(bullet)); r->len = strlen(bullet);
                    r->font = cur_font(&L);
                } else { r->x = L.left + L.indent - 14; r->off = 0; r->len = 0; r->font = F_BULLET; }
                r->y = L.y; r->color = ACC; r->link = -1;
                L.x = L.left + L.indent;
                continue;
            }
            if (is(name, "td") || is(name, "th")) { if (!close && !L.line_empty) { L.x += 18; L.space = false; } if (is(name, "th")) L.bold += close ? -1 : 1; continue; }
            if (is(name, "b") || is(name, "strong")) { L.bold += close ? -1 : 1; if (L.bold < 0) L.bold = 0; continue; }
            if (is(name, "code") || is(name, "tt") || is(name, "kbd") || is(name, "samp")) { L.mono += close ? -1 : 1; if (L.mono < 0) L.mono = 0; continue; }
            if (is(name, "pre")) { vgap(&L, 8); L.pre += close ? -1 : 1; if (L.pre < 0) L.pre = 0; continue; }
            if (is(name, "a")) {
                if (close) { L.link = -1; continue; }
                /* deux liens qui se suivent : les sites les séparent avec du CSS, on met un espace */
                if (b->nruns && b->runs[b->nruns - 1].link >= 0 && !L.line_empty) L.space = true;
                char href[480];
                if (attr(tag, tlen, "href", href, sizeof href) && b->nlinks < 4000) {
                    if (b->nlinks == b->cap_links) {
                        int nc = b->cap_links ? b->cap_links * 2 : 128;
                        char **nl = kmalloc(nc * sizeof *nl);
                        if (b->links) { memcpy(nl, b->links, b->nlinks * sizeof *nl); kfree(b->links); }
                        b->links = nl; b->cap_links = nc;
                    }
                    b->links[b->nlinks] = kmalloc(strlen(href) + 1);
                    strcpy(b->links[b->nlinks], href);
                    L.link = b->nlinks++;
                }
                continue;
            }
            if (is(name, "img")) {
                char alt[120] = "", src[480] = "", ws[12] = "", hs[12] = "";
                attr(tag, tlen, "alt", alt, sizeof alt);
                attr(tag, tlen, "src", src, sizeof src);
                attr(tag, tlen, "width", ws, sizeof ws);
                attr(tag, tlen, "height", hs, sizeof hs);
                int dw = 0, dh = 0;
                for (char *c = ws; *c >= '0' && *c <= '9'; c++) dw = dw * 10 + *c - '0';
                for (char *c = hs; *c >= '0' && *c <= '9'; c++) dh = dh * 10 + *c - '0';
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
                    r->link = L.link; r->color = 0;
                    L.x += dw; L.line_empty = false; L.space = false; L.gap = 0;
                } else if (alt[0]) {
                    char t[130]; snprintf(t, sizeof t, "[%s]", alt);
                    emit(&L, t, strlen(t), RGBA(20, 24, 40, 130));
                    L.space = true;
                }
                continue;
            }
            if (is(name, "video") && !close) {           /* lecteur vidéo (flux BTV1 de la passerelle du PC) */
                char src[480] = "", ws[12] = "", hs[12] = "", ds[12] = "";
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
                char full[512];
                if (src[0] && url_resolve(b->url, src, full, sizeof full) && starts(full, "http://")) {
                    if (!b->vid || strcmp(b->vsrc, full)) {
                        if (b->vid) video_close(b->vid);
                        b->vid = video_open(full, dur);
                        strncpy(b->vsrc, full, sizeof b->vsrc);
                    }
                    if (!L.line_empty) newline(&L, false);
                    run_t *r = run_add(b);
                    r->x = L.x; r->y = L.y; r->w = dw; r->h = dh + 34; r->font = F_VIDEO; r->off = 0; r->len = 0;
                    r->link = -1; r->color = 0;
                    L.x += dw; L.line_empty = false; L.space = false; L.gap = 0;
                    newline(&L, false);
                }
                continue;
            }
            if (is(name, "input") && !close) {
                char v[80];
                if (attr(tag, tlen, "value", v, sizeof v) && v[0]) { char t[90]; snprintf(t, sizeof t, "[%s]", v); emit(&L, t, strlen(t), RGBA(20, 24, 40, 130)); L.space = true; }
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
        if (L.pre) {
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
    newline(&L, false);
    b->doc_h = L.y + 30;
    b->laid_w = width;
    /* titre : on retire les espaces superflus */
    while (b->title[0] == ' ') memmove(b->title, b->title + 1, strlen(b->title));
}

/* ================================================================ chargement */
/* ================================================================ pages qui exigent JavaScript */
/* longueur approximative du texte visible et nombre de scripts */
static void page_stats(const char *h, int len, int *text, int *scripts) {
    *text = 0; *scripts = 0;
    for (int i = 0; i < len; i++) {
        if (h[i] != '<') { if ((uint8_t)h[i] > ' ') (*text)++; continue; }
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

/* Cherche <meta http-equiv="refresh" content="N;url=..."> : renvoie l'URL cible (navigateur sans JavaScript) */
static bool meta_refresh(const char *h, int len, char *out, int max) {
    for (int i = 0; i + 10 < len && i < 200000; i++) {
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
        "<h2>Ce site a besoin d'un JavaScript plus complet</h2>"
        "<p>La connexion a réussi (%s). Ce site construit sa page avec beaucoup de JavaScript et d'interfaces du "
        "navigateur (DOM, CSS, vidéo) que le moteur de BTOS ne gère pas encore. Voici ce qui a pu être affiché :</p><ul>", host);
    if (strstr(host, "google."))
        n += snprintf(ban + n, sizeof ban - n,
            "<li>Pour chercher sur le web, tapez vos mots-clés dans la barre d'adresse : "
            "BTOS utilise <a href=\"https://lite.duckduckgo.com/lite/\">DuckDuckGo Lite</a>, qui fonctionne sans JavaScript.</li>");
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
static void set_html(browser_t *b, const char *html, int len) {
    yt_free(b);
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
            while (j < len && b->html[j] != '<' && n < 100) { char c = b->html[j++]; b->title[n++] = (c == '\n' || c == '\t') ? ' ' : c; }
            b->title[n] = 0;
            break;
        }
    b->scroll = 0;
    b->hover_link = -1;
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
}


/* ================================================================ JavaScript des pages */
typedef struct { char id[64]; char *html; bool text; } mutation_t;
typedef struct {
    const char *src; int len;          /* HTML d'origine */
    char *out; int olen, ocap;         /* sortie de document.write du script courant */
    mutation_t mut[32]; int nmut;
    char title[128]; bool title_set;
} page_ctx_t;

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

/* Exécute les scripts de la page dans l'ordre et renvoie le HTML transformé (ou NULL si aucun script). */
static char *run_page_scripts(window_t *w, browser_t *b, const char *html, int len, int *outlen) {
    page_ctx_t *pc = kcalloc(sizeof *pc);
    pc->src = html; pc->len = len;
    js_host_t h; memset(&h, 0, sizeof h);
    h.ud = pc; h.print = pg_print; h.write = pg_write; h.alert = pg_alert; h.get_html = pg_get; h.set_html = pg_set;
    h.title = b->title;
    js_t *js = 0;
    int ok = 0, bad = 0, scripts = 0, ext = 0;
    char first_err[160] = "";
    char *res = 0; int rlen = 0, rcap = 0;
    int copied = 0;
    #define RAPP(s, n) do { int _n = (n); if (rlen + _n + 1 > rcap) { int nc = (rcap + _n) * 2 + 1024; char *nb = kmalloc(nc); if (res) { memcpy(nb, res, rlen); kfree(res); } res = nb; rcap = nc; } memcpy(res + rlen, (s), _n); rlen += _n; res[rlen] = 0; } while (0)
    for (int i = 0; i + 8 < len; i++) {
        if (html[i] != '<' || strnicmp(html + i, "<script", 7) || ((html[i + 7] | 32) >= 'a' && (html[i + 7] | 32) <= 'z')) continue;
        int te = i; while (te < len && html[te] != '>') te++;
        if (te >= len) break;
        char type[48] = "", src[480] = "";
        attr(html + i + 7, te - i - 7, "type", type, sizeof type);
        attr(html + i + 7, te - i - 7, "src", src, sizeof src);
        int ce = te + 1;
        while (ce + 9 <= len && strnicmp(html + ce, "</script", 8)) ce++;
        int end = ce; while (end < len && html[end] != '>') end++;
        if (end < len) end++;
        bool runnable = !type[0] || strstr(type, "javascript") || strstr(type, "ecmascript");
        if (!runnable) { i = end - 1; continue; }
        scripts++;
        if (!js) { js = js_new(32u << 20, &h); if (!js) break; }
        const char *code = html + te + 1; int clen = ce - te - 1;
        uint8_t *dl = 0;
        if (src[0]) {                                     /* script externe : seulement s'il est raisonnable */
            char u[512], host[256], path[400]; int port; bool https;
            if (ext >= 4 || !url_resolve(b->url, src, u, sizeof u) || !url_split(u, host, &port, path, &https)) { i = end - 1; continue; }
            ext++;
            snprintf(b->status, sizeof b->status, "Chargement d'un script (%s)...", host);
            wm_dirty(); wm_pump();
            http_resp_t r;
            bool got = http_get(host, port, path, https, &r);
            if (!wm_alive(w)) { if (got) kfree(r.body); break; }
            if (!got || r.status != 200 || r.len > 200000) { if (got) kfree(r.body); i = end - 1; continue; }
            dl = r.body; code = (char *)r.body; clen = r.len;
        }
        snprintf(b->status, sizeof b->status, "Exécution de JavaScript (%d)...", scripts);
        wm_dirty();
        pc->olen = 0;
        char err[200];
        if (kjs_run(js, code, clen, 0, 0, err, sizeof err)) ok++;
        else { bad++; if (!first_err[0]) snprintf(first_err, sizeof first_err, "%s", err); }
        if (dl) kfree(dl);
        if (!wm_alive(w)) break;
        /* le script est remplacé par ce qu'il a écrit avec document.write */
        RAPP(html + copied, i - copied);
        if (pc->olen) RAPP(pc->out, pc->olen);
        copied = end;
        i = end - 1;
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
    h.ud = pc; h.write = pg_write; h.print = pg_print; h.alert = pg_alert;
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
};

static const uint32_t YT_TXT = RGB(15, 15, 15), YT_GRIS = RGB(96, 96, 96), YT_PUCE = RGB(242, 242, 242), YT_ROUGE = RGB(255, 0, 0);
static const char *yt_cats[] = { "Tout", "Musique", "Jeux vidéo", "Actualités", "Sport", "Science", "Humour", "Cuisine" };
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
                char u[128]; snprintf(u, sizeof u, "http://10.0.2.2:8090/thumb?v=%s", c->id);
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
        draw_text(s, font_ui, x + 12, y + (32 - font_ui->height) / 2, t, on ? RGB(255, 255, 255) : YT_TXT);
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

    if (!y->watch) {
        /* catégories */
        int x = 16;
        for (int i = 0; i < YT_NCATS; i++) {
            bool on = i == 0 ? !y->query[0] : !stricmp(y->query, yt_cats[i]);
            int cw = text_width(font_ui, yt_cats[i]) + 24;
            if (x + cw > w - 16) break;
            yt_chip(c, ox + x, oy + cy, yt_cats[i], on);
            yt_hit(y, x, cy, cw, 32, H_CHIP, i);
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
        int cols = (w - 32 + 16) / (250 + 16);
        if (cols < 1) cols = 1;
        if (cols > 4) cols = 4;
        int cw = (w - 32 - (cols - 1) * 16) / cols;
        for (int i = 0; i < y->ncards; i += cols) {
            int rowh = 0;
            for (int k = 0; k < cols && i + k < y->ncards; k++) {
                int x0 = 16 + k * (cw + 16);
                int h = yt_card_grid(b, c, &y->cards[i + k], ox + x0, oy + cy, cw);
                yt_hit(y, x0, cy, cw, h, H_CARD, i + k);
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
        if (c) video_draw(b->vid, c, ox + 16, oy + cy, mw, ph);
        yt_hit(y, 16, cy, mw, ph, H_PLAYER, 0);
        int my = cy + ph + 14;
        my += yt_wrap(c, font_h2, ox + 16, oy + my, mw, font_h2->height + 4, y->title, YT_TXT, 2) * (font_h2->height + 4) + 10;
        /* chaîne + qualités */
        if (c) {
            yt_avatar(c, ox + 16 + 20, oy + my + 20, 20, y->chan);
            yt_wrap(c, font_bold, ox + 16 + 50, oy + my + 10, mw / 2, 20, y->chan, YT_TXT, 1);
        }
        int qx = 16 + mw;
        for (int i = 2; i >= 0; i--) {
            int qw = text_width(font_ui, yt_quals[i]) + 24;
            qx -= qw;
            yt_chip(c, ox + qx, oy + my + 4, yt_quals[i], !stricmp(y->qual, yt_quals[i]));
            yt_hit(y, qx, my + 4, qw, 32, H_QUAL, i);
            qx -= 8;
        }
        if (c) draw_text(c, font_ui, ox + qx - text_width(font_ui, "Qualité") - 4, oy + my + 4 + (32 - font_ui->height) / 2, "Qualité", YT_GRIS);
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

    /* en-tête fixe : logo, barre de recherche */
    if (s) {
        surface_t hs = *s; set_clip(&hs, (rect_t){ pr.x, pr.y, pr.w, YT_HDR });
        fill_round(&hs, pr.x, pr.y, pr.w, YT_HDR + 12, 12, RGB(255, 255, 255));
        fill_rect(&hs, pr.x, pr.y + YT_HDR - 1, pr.w, 1, RGBA(0, 0, 0, 25));
        int lx = pr.x + 18, ly = pr.y + 18;
        fill_round(&hs, lx, ly, 30, 21, 6, YT_ROUGE);
        for (int k = 0; k < 9; k++) fill_rect(&hs, lx + 12 + k, ly + 5 + k / 2, 1, 11 - (k / 2) * 2, RGB(255, 255, 255));
        draw_text(&hs, font_bold, lx + 36, ly + (21 - font_bold->height) / 2, "YouTube", YT_TXT);
        int sw2 = pr.w - 260; if (sw2 > 540) sw2 = 540; if (sw2 < 160) sw2 = 160;
        int sx = pr.x + (pr.w - sw2) / 2 + 40; if (sx < pr.x + 150) sx = pr.x + 150;
        int sy = pr.y + 11;
        fill_round(&hs, sx, sy, sw2, 36, 18, y->sfocus ? RGB(28, 98, 185) : RGB(204, 204, 204));
        fill_round(&hs, sx + 1, sy + 1, sw2 - 2, 34, 17, RGB(255, 255, 255));
        fill_round(&hs, sx + sw2 - 64, sy + 1, 63, 34, 17, RGB(248, 248, 248));
        fill_rect(&hs, sx + sw2 - 64, sy + 1, 1, 34, RGB(220, 220, 220));
        int mx = sx + sw2 - 36, my2 = sy + 16;              /* loupe */
        stroke_round(&hs, mx - 7, my2 - 7, 13, 13, 6, YT_TXT); stroke_round(&hs, mx - 6, my2 - 6, 11, 11, 5, YT_TXT);
        draw_line(&hs, mx + 4, my2 + 4, mx + 9, my2 + 9, YT_TXT); draw_line(&hs, mx + 5, my2 + 4, mx + 10, my2 + 9, YT_TXT);
        const char *q = y->sql || y->sfocus ? y->sq : "Rechercher";
        surface_t ts = hs; set_clip(&ts, (rect_t){ sx + 16, sy, sw2 - 90, 36 });
        int tw = text_width(font_ui, q), tx0 = sx + 18;
        if (tw > sw2 - 96) tx0 -= tw - (sw2 - 96);          /* texte long : on voit la fin */
        draw_text(&ts, font_ui, tx0, sy + (36 - font_ui->height) / 2, q, y->sql || y->sfocus ? YT_TXT : RGB(130, 130, 130));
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

static void navigate(window_t *w, const char *input, bool push);

static void yt_search(window_t *w, browser_t *b) {
    ytpage_t *y = b->yt;
    if (!y->sql) return;
    char enc[400], u[512];
    url_encode(y->sq, enc, sizeof enc);
    snprintf(u, sizeof u, "https://www.youtube.com/results?search_query=%s", enc);
    y->sfocus = false;
    navigate(w, u, true);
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
    for (int i = 0; i < yp->nhits; i++) {
        ythit_t *h = &yp->hits[i];
        if ((h->r.y < 0) != in_hdr) continue;
        if (rx < h->r.x || rx >= h->r.x + h->r.w || ry < h->r.y || ry >= h->r.y + h->r.h) continue;
        char u[512];
        switch (h->kind) {
        case H_PLAYER: video_click(b->vid, rx - h->r.x, ry - h->r.y, h->r.w, h->r.h); return true;
        case H_CARD: snprintf(u, sizeof u, "https://www.youtube.com/watch?v=%s", yp->cards[h->arg].id); navigate(w, u, true); return true;
        case H_LOGO: navigate(w, "https://www.youtube.com/", true); return true;
        case H_QUAL: snprintf(u, sizeof u, "https://www.youtube.com/watch?v=%s&q=%s", yp->vid, yt_quals[h->arg]); navigate(w, u, false); return true;
        case H_CHIP:
            if (!h->arg) navigate(w, "https://www.youtube.com/", true);
            else {
                char q[64]; url_encode(yt_cats[h->arg], q, sizeof q);
                snprintf(u, sizeof u, "https://www.youtube.com/results?search_query=%s", q);
                navigate(w, u, true);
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

static void navigate(window_t *w, const char *input, bool push);

static void load(window_t *w, const char *url_in) {
    browser_t *b = w->data;
    char url[512]; strncpy(url, url_in, sizeof url);
    strncpy(b->url, url, sizeof b->url);
    strncpy(b->addr, url, sizeof b->addr); b->addr_len = strlen(b->addr);
    if (starts(url, "btos:")) {
        if (!stricmp(url, HOME)) set_html(b, home_html, strlen(home_html));
        else if (!stricmp(url, "btos:distant")) { app_remote(0); set_html(b, home_html, strlen(home_html)); }
        else error_page(b, "Page inconnue", "Cette page interne de BTOS n'existe pas.", 0);
        strcpy(b->status, "Page interne");
        return;
    }
    if (!net.configured) {
        error_page(b, "Pas de connexion", "Aucune connexion réseau n'est active. Vérifiez que la machine a une carte réseau "
                   "compatible (Realtek RTL8139) et un accès DHCP.", 0);
        strcpy(b->status, "Hors ligne");
        return;
    }
    b->loading = true;
    bool via_gw = false, yt_no_gw = false;
    for (int hop = 0; hop < 6; hop++) {
        char host[256], path[400]; int port; bool https;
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
        if (r.status >= 300 && r.status < 400 && r.location[0]) {
            char next[512];
            kfree(r.body);
            if (!url_resolve(url, r.location, next, sizeof next)) break;
            strncpy(url, next, sizeof url);
            strncpy(b->url, url, sizeof b->url);
            continue;
        }
        uint32_t ms = (ticks - t0) * 10;
        if (via_gw && r.status == 200 && r.len >= 6 && !memcmp(r.body, "BTYT1\n", 6)) {   /* vue YouTube */
            set_html(b, "", 0);
            yt_parse(b, (char *)r.body, r.len);
            kfree(r.body);
            snprintf(b->status, sizeof b->status, "YouTube via la passerelle du PC (yt-dlp) - %u ms", ms);
            strncpy(b->addr, url, sizeof b->addr); b->addr_len = strlen(b->addr);
            via_gw = false; yt_no_gw = false;
            break;
        }
        if (starts(r.ctype, "text/plain")) {
            char *h = kmalloc(r.len + 32);
            int n = snprintf(h, 32, "<pre>");
            memcpy(h + n, r.body, r.len); n += r.len; memcpy(h + n, "</pre>", 6); n += 6;
            set_html(b, h, n); kfree(h);
        } else if (r.ctype[0] && !starts(r.ctype, "text/html") && !starts(r.ctype, "application/xhtml")) {
            char m[300]; snprintf(m, sizeof m, "Ce fichier (%s, %d Ko) ne peut pas encore être affiché.", r.ctype, r.len / 1024);
            error_page(b, "Type de fichier non pris en charge", m, 0);
        } else if (r.status >= 400) {
            set_html(b, (char *)r.body, r.len);
        } else {
            /* redirection <meta refresh> (souvent dans <noscript>) */
            char mr[512], next[512];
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
            if ((scripts >= 3 && text2 < 400) || (scripts >= 15 && text2 < 3000)) {
                int nl; char *h = js_banner(host, ph, plen, &nl);
                set_html(b, h, nl); kfree(h);
            } else set_html(b, ph, plen);
            if (jh) kfree(jh);
        }
        kfree(r.body);
        if (https) snprintf(b->status, sizeof b->status, "Terminé (%d) - %d,%d Ko en %u ms - %s - certificat non vérifié",
                            r.status, r.len / 1024, (r.len % 1024) * 10 / 1024, ms, tls_info.cipher);
        else snprintf(b->status, sizeof b->status, "Terminé (%d) - %d,%d Ko en %u ms - connexion non chiffrée", r.status, r.len / 1024, (r.len % 1024) * 10 / 1024, ms);
        if (b->js_status[0]) snprintf(b->status, sizeof b->status, "%s", b->js_status);
        if (via_gw) snprintf(b->status, sizeof b->status, "YouTube via la passerelle du PC (yt-dlp) - %d Ko en %u ms", r.len / 1024, ms);
        strncpy(b->addr, url, sizeof b->addr); b->addr_len = strlen(b->addr);
        break;
    }
    if (yt_no_gw && !via_gw)
        snprintf(b->status, sizeof b->status, "Pour regarder les vidéos : lancez tools/passerelle-youtube.sh sur le PC");
    b->loading = false;
}

static void load_images(window_t *w) {
    browser_t *b = w->data;
    int gen = b->gen;
    layout(b, wm_client(w).w);            /* la mise en page repère les balises <img> */
    b->img_loading = true;
    b->pending[0] = 0;
    int done = 0, good = 0;
    for (int i = 0; i < b->nimgs && b->gen == gen && !b->pending[0]; i++) {
        img_t *im = &b->imgs[i];
        if (im->state != IMG_WAIT) continue;
        char host[256], path[400]; int port; bool https;
        if (!url_split(im->url, host, &port, path, &https)) { im->state = IMG_FAIL; continue; }
        snprintf(b->status, sizeof b->status, "Chargement des images (%d/%d)...", done + 1, b->nimgs);
        wm_dirty(); wm_pump();
        if (!wm_alive(w)) return;
        http_resp_t r;
        bool ok = http_get(host, port, path, https, &r);
        if (!wm_alive(w)) { if (ok) kfree(r.body); return; }
        im->state = IMG_FAIL;
        if (ok && r.status == 200 && r.len > 4 && r.body[0] == 0xFF && r.body[1] == 0xD8) {
            int iw, ih;
            uint32_t *px = jpeg_decode(r.body, r.len, &iw, &ih);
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
    if (b->pending[0]) {
        char u[512]; strncpy(u, b->pending, sizeof u);
        b->pending[0] = 0;
        navigate(w, u, b->pending_push);
    }
}

static void navigate(window_t *w, const char *input, bool push);

static void navigate(window_t *w, const char *input, bool push) {
    browser_t *b = w->data;
    if (b->loading) return;
    if (b->img_loading) {                 /* on finit proprement le téléchargement d'image en cours */
        strncpy(b->pending, input, sizeof b->pending);
        b->pending_push = push;
        return;
    }
    char url[512];
    while (*input == ' ') input++;
    if (!*input) return;
    bool has_space = false, has_dot = false;
    for (const char *c = input; *c; c++) { if (*c == ' ') has_space = true; if (*c == '.') has_dot = true; }
    char cur_host[256] = ""; int cur_port; char cur_path[400]; bool cur_https;
    url_split(b->url, cur_host, &cur_port, cur_path, &cur_https);
    bool yt_prefix = !strnicmp(input, "yt ", 3) || !strnicmp(input, "youtube ", 8);
    if (starts(input, "http://") || starts(input, "https://") || starts(input, "btos:")) strncpy(url, input, sizeof url);
    else if (yt_prefix || ((has_space || !has_dot) && is_youtube(cur_host) && stricmp(input, "youtube"))) {   /* recherche YouTube */
        const char *q = input;
        if (yt_prefix) { while (*q && *q != ' ') q++; while (*q == ' ') q++; }
        char enc[400]; url_encode(q, enc, sizeof enc);
        snprintf(url, sizeof url, "https://www.youtube.com/results?search_query=%s", enc);
    }
    else if (!stricmp(input, "youtube")) strcpy(url, "https://www.youtube.com/");
    else if (has_space || !has_dot) {                       /* recherche */
        char enc[400]; url_encode(input, enc, sizeof enc);
        snprintf(url, sizeof url, "https://lite.duckduckgo.com/lite/?q=%s", enc);
    } else snprintf(url, sizeof url, "https://%s", input);
    if (push) {
        if (b->pos < b->nhist - 1) b->nhist = b->pos + 1;
        if (b->nhist == 32) { memmove(b->hist[0], b->hist[1], 31 * 512); b->nhist--; }
        strncpy(b->hist[b->nhist], url, 512);
        b->pos = b->nhist++;
    }
    b->addr_focus = false;
    b->gen++;
    load(w, url);
    if (wm_alive(w)) snprintf(w->title, sizeof w->title, "%s - Navigateur", b->title[0] ? b->title : b->url);
    if (wm_alive(w)) { wm_dirty(); load_images(w); }
    if (wm_alive(w) && push && b->pos >= 0) strncpy(b->hist[b->pos], b->url, 512);
    wm_dirty();
}

/* ================================================================ interface */
#define TB_H 48
static rect_t btn_back(void) { return (rect_t){ 8, 8, 32, 32 }; }
static rect_t btn_fwd(void)  { return (rect_t){ 44, 8, 32, 32 }; }
static rect_t btn_reload(void) { return (rect_t){ 80, 8, 32, 32 }; }
static rect_t btn_home(void) { return (rect_t){ 116, 8, 32, 32 }; }
static rect_t addr_rect(rect_t c) { return (rect_t){ 156, 8, c.w - 164, 32 }; }
static rect_t page_rect(rect_t c) { return (rect_t){ 0, TB_H + 6, c.w, c.h - TB_H - 6 - 26 }; }
static bool in_r(rect_t r, int x, int y) { return x >= r.x && y >= r.y && x < r.x + r.w && y < r.y + r.h; }

static void chevron(surface_t *s, int cx, int cy, int dir, uint32_t c) {
    for (int t = 0; t < 2; t++) {
        draw_line(s, cx + dir * 3 + t, cy - 5, cx - dir * 3 + t, cy, c);
        draw_line(s, cx - dir * 3 + t, cy, cx + dir * 3 + t, cy + 5, c);
    }
}

static void tool_btn(surface_t *s, rect_t c, rect_t r, bool enabled) {
    fill_circle(s, c.x + r.x + r.w / 2, c.y + r.y + r.h / 2, 15, enabled ? RGBA(255, 255, 255, 170) : RGBA(255, 255, 255, 70));
}

/* dessine une image mise à l'échelle (plus proche voisin), coins arrondis */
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
            uint32_t c = srow[i * im->nw / w];
            s->px[ty * s->w + tx] = hover ? blend(c, RGB(255, 255, 255), 30) : c;
        }
    }
}

static void browser_paint(window_t *w, surface_t *s, rect_t c) {
    browser_t *b = w->data;
    /* barre d'outils en verre */
    fill_round(s, c.x, c.y, c.w, TB_H, 12, RGBA(255, 255, 255, 110));
    uint32_t ic = INK, dim = RGBA(20, 24, 40, 80);
    rect_t r;
    r = btn_back(); tool_btn(s, c, r, b->pos > 0); chevron(s, c.x + r.x + 16, c.y + r.y + 16, 1, b->pos > 0 ? ic : dim);
    r = btn_fwd(); tool_btn(s, c, r, b->pos < b->nhist - 1); chevron(s, c.x + r.x + 15, c.y + r.y + 16, -1, b->pos < b->nhist - 1 ? ic : dim);
    r = btn_reload(); tool_btn(s, c, r, true);
    {   int cx = c.x + r.x + 16, cy = c.y + r.y + 16;
        stroke_round(s, cx - 6, cy - 6, 13, 13, 6, ic); stroke_round(s, cx - 5, cy - 5, 11, 11, 5, ic);
        fill_rect(s, cx + 2, cy - 8, 6, 5, RGBA(255, 255, 255, 230));
        fill_rect(s, cx + 3, cy - 7, 4, 2, ic); fill_rect(s, cx + 5, cy - 7, 2, 4, ic); }
    r = btn_home(); tool_btn(s, c, r, true);
    {   int cx = c.x + r.x + 16, cy = c.y + r.y + 17;
        for (int k = 0; k < 6; k++) fill_rect(s, cx - k, cy - 7 + k, 2 * k + 1, 1, ic);
        fill_rect(s, cx - 5, cy - 1, 11, 7, ic); fill_rect(s, cx - 1, cy + 2, 3, 4, RGBA(255, 255, 255, 230)); }
    /* barre d'adresse */
    rect_t a = addr_rect(c); a.x += c.x; a.y += c.y;
    fill_round(s, a.x, a.y, a.w, a.h, 16, b->addr_focus ? RGBA(255, 255, 255, 245) : RGBA(255, 255, 255, 190));
    if (b->addr_focus) stroke_round(s, a.x, a.y, a.w, a.h, 16, ACC);
    if (starts(b->url, "https://") && b->secure && !b->addr_focus) {
        /* cadenas orange : chiffré, mais certificat pas encore vérifié */
        uint32_t lc = RGB(220, 140, 30);
        stroke_round(s, a.x + 13, a.y + 7, 10, 11, 5, lc); stroke_round(s, a.x + 14, a.y + 8, 8, 10, 4, lc);
        fill_round(s, a.x + 11, a.y + 13, 14, 11, 3, lc);
    } else fill_circle(s, a.x + 18, a.y + 16, 5, starts(b->addr, "btos:") ? ACC : RGBA(20, 24, 40, 90));
    surface_t clip = *s; set_clip(&clip, (rect_t){ a.x + 30, a.y, a.w - 44, a.h });
    if (b->addr_focus && b->addr_fresh) {
        int tw = text_width(font_ui, b->addr);
        fill_rect(&clip, a.x + 32, a.y + 7, tw + 2, 18, RGBA(80, 120, 255, 70));
    }
    draw_text(&clip, font_ui, a.x + 33, a.y + (a.h - font_ui->height) / 2, b->addr, INK);
    if (b->addr_focus) fill_rect(&clip, a.x + 33 + text_width(font_ui, b->addr) + 1, a.y + 8, 2, 16, ACC);
    if (b->loading) {
        int k = (ticks / 4) % 3;
        for (int i = 0; i < 3; i++) fill_circle(s, a.x + a.w - 40 + i * 12, a.y + 16, 3, i == k ? ACC : RGBA(80, 120, 255, 90));
    }

    /* page */
    rect_t pr = page_rect(c); pr.x += c.x; pr.y += c.y;
    fill_round(s, pr.x, pr.y, pr.w, pr.h, 12, RGBA(255, 255, 255, 228));
    if (b->laid_w != pr.w) layout(b, pr.w);
    if (b->yt) yt_render(b, 0, pr);
    int max_scroll = b->doc_h - pr.h; if (max_scroll < 0) max_scroll = 0;
    if (b->scroll > max_scroll) b->scroll = max_scroll;
    if (b->scroll < 0) b->scroll = 0;
    surface_t pc = *s; set_clip(&pc, (rect_t){ pr.x, pr.y + 2, pr.w, pr.h - 4 });
    if (b->yt) yt_render(b, s, pr);
    for (int i = 0; i < (b->yt ? 0 : b->nruns); i++) {
        run_t *rn = &b->runs[i];
        int y = pr.y + rn->y - b->scroll;
        if (y > pr.y + pr.h || y + ((rn->font == F_IMG || rn->font == F_VIDEO) ? rn->h : 40) < pr.y) continue;
        if (rn->font == F_VIDEO) { video_draw(b->vid, &pc, pr.x + rn->x, y, rn->w, rn->h); continue; }
        if (rn->font == F_HR) { fill_rect(&pc, pr.x + rn->x, y, rn->len, 1, RGBA(20, 24, 40, 50)); continue; }
        if (rn->font == F_BULLET) { fill_circle(&pc, pr.x + rn->x + 3, y, 3, ACC); continue; }
        if (rn->font == F_IMG) { draw_img(&pc, &b->imgs[rn->off], pr.x + rn->x, y, rn->w, rn->h, rn->link >= 0 && rn->link == b->hover_link); continue; }
        const font_t *f = fnt(rn->font);
        bool hov = rn->link >= 0 && rn->link == b->hover_link;
        uint32_t col = hov ? RGB(30, 50, 180) : rn->color;
        draw_text(&pc, f, pr.x + rn->x, y, b->pool + rn->off, col);
        if (rn->link >= 0) {
            int ux = pr.x + rn->x;
            run_t *pv = i ? &b->runs[i - 1] : 0;
            if (pv && pv->link == rn->link && pv->y == rn->y && pv->font < F_BULLET) ux = pr.x + pv->x + text_width(fnt(pv->font), b->pool + pv->off);
            fill_rect(&pc, ux, y + f->ascent + 2, pr.x + rn->x + text_width(f, b->pool + rn->off) - ux, 1, hov ? col : RGBA(60, 90, 230, 110));
        }
    }
    /* barre de défilement */
    if (max_scroll > 0) {
        int th = pr.h * pr.h / b->doc_h; if (th < 30) th = 30;
        int ty = pr.y + 4 + (pr.h - 8 - th) * b->scroll / max_scroll;
        fill_round(s, pr.x + pr.w - 10, ty, 6, th, 3, RGBA(20, 24, 40, 70));
    }
    /* barre d'état */
    const char *st = b->status;
    char tmp[200];
    if (b->hover_link >= 0 && b->hover_link < b->nlinks) { char u[512]; if (url_resolve(b->url, b->links[b->hover_link], u, sizeof u)) { snprintf(tmp, sizeof tmp, "%s", u); st = tmp; } }
    draw_text(s, font_ui, c.x + 10, c.y + c.h - 21, st, RGBA(20, 24, 40, 170));

    /* titre de la fenêtre */
    char t[64];
    snprintf(t, sizeof t, "%s - Navigateur", b->title[0] ? b->title : (b->url[0] ? b->url : "Nouvel onglet"));
    if (strcmp(t, w->title)) strncpy(w->title, t, sizeof w->title);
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

static void go_history(window_t *w, int delta) {
    browser_t *b = w->data;
    int np = b->pos + delta;
    if (np < 0 || np >= b->nhist || b->loading) return;
    b->pos = np;
    char u[512]; strncpy(u, b->hist[np], sizeof u);
    navigate(w, u, false);
}

static void browser_mouse(window_t *w, int ev, int x, int y) {
    browser_t *b = w->data;
    if (ev != EV_DOWN && ev != EV_DBLCLICK) return;
    rect_t c = wm_client(w); c.x = c.y = 0;
    if (in_r(btn_back(), x, y)) { go_history(w, -1); return; }
    if (in_r(btn_fwd(), x, y)) { go_history(w, 1); return; }
    if (in_r(btn_reload(), x, y)) { char u[512]; strncpy(u, b->url, sizeof u); navigate(w, u, false); return; }
    if (in_r(btn_home(), x, y)) { navigate(w, HOME, true); return; }
    if (in_r(addr_rect(c), x, y)) { b->addr_focus = true; b->addr_fresh = true; return; }
    b->addr_focus = false;
    rect_t pr = page_rect(c);
    if (b->yt && yt_click(w, b, pr, x, y)) return;
    for (int i = 0; i < b->nruns; i++) {               /* clic sur le lecteur vidéo */
        run_t *rn = &b->runs[i];
        if (rn->font != F_VIDEO) continue;
        int rx = pr.x + rn->x, ry = pr.y + rn->y - b->scroll;
        if (x >= rx && x < rx + rn->w && y >= ry && y < ry + rn->h && y >= pr.y) { video_click(b->vid, x - rx, y - ry, rn->w, rn->h); return; }
    }
    int l = link_at(b, pr, x, y);
    if (l >= 0 && l < b->nlinks) {
        char u[512];
        if (url_resolve(b->url, b->links[l], u, sizeof u)) navigate(w, u, true);
    }
}

static bool browser_hover(window_t *w, int x, int y) {
    browser_t *b = w->data;
    rect_t c = wm_client(w); c.x = c.y = 0;
    int l = link_at(b, page_rect(c), x, y);
    if (l == b->hover_link) return false;
    b->hover_link = l;
    return true;
}

static void browser_scroll(window_t *w, int dz) {
    browser_t *b = w->data;
    b->scroll += dz * 80;
}

static void browser_key(window_t *w, int k) {
    browser_t *b = w->data;
    if (b->addr_focus) {
        if (k == '\n') { char u[512]; strncpy(u, b->addr, sizeof u); navigate(w, u, true); return; }
        if (k == 27) { b->addr_focus = false; strncpy(b->addr, b->url, sizeof b->addr); b->addr_len = strlen(b->addr); return; }
        if (b->addr_fresh && (k == '\b' || (k >= 32 && k < 256))) { b->addr_len = 0; b->addr[0] = 0; }
        b->addr_fresh = false;
        if (k == '\b') { while (b->addr_len > 0 && ((uint8_t)b->addr[b->addr_len - 1] & 0xC0) == 0x80) b->addr_len--; if (b->addr_len) b->addr_len--; b->addr[b->addr_len] = 0; return; }
        if (k >= 32 && k < 256 && b->addr_len < 500) {
            if (k < 0x80) b->addr[b->addr_len++] = k;
            else { b->addr[b->addr_len++] = 0xC0 | (k >> 6); b->addr[b->addr_len++] = 0x80 | (k & 0x3F); }
            b->addr[b->addr_len] = 0;
        }
        return;
    }
    if (b->yt && yt_key(w, b, k)) return;             /* recherche YouTube tapée directement */
    if (k == KEY_DOWN) b->scroll += 40;
    else if (k == KEY_UP) b->scroll -= 40;
    else if (k == ' ') b->scroll += 300;
    else if (k == KEY_HOME) b->scroll = 0;
    else if (k == KEY_END) b->scroll = 1 << 30;
    else if (k == '\b') go_history(w, -1);
    else if (k > 32 && k < 256) {                       /* taper ailleurs commence une nouvelle adresse */
        b->addr_focus = true; b->addr_fresh = true;
        browser_key(w, k);
    }
}

static void browser_close(window_t *w) {
    browser_t *b = w->data;
    if (b && b->vid) { video_close(b->vid); b->vid = 0; }
    if (b) yt_free(b);
}

window_t *app_youtube(void) {
    window_t *w = app_browser("https://www.youtube.com/");
    if (wm_alive(w)) w->icon = ICON_YOUTUBE;
    return w;
}

window_t *app_browser(const char *url) {
    window_t *w = wm_open("Navigateur", ICON_BROWSER, 820, 560);
    browser_t *b = kcalloc(sizeof *b);
    b->hover_link = -1; b->pos = -1;
    w->data = b;
    w->paint = browser_paint; w->mouse = browser_mouse; w->key = browser_key;
    w->scroll = browser_scroll; w->hover = browser_hover; w->on_close = browser_close;
    navigate(w, url ? url : HOME, true);
    return w;
}
