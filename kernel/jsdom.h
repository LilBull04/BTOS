/* BTOS — lecture et écriture du HTML pour le DOM des scripts (kernel/dom.js). Inclus à la fin de js.c. */
#pragma once
#include "js_dom_js.h"

#define DOM_NOEUDS 90000

static bool memchr_dom(const char *s, char c, int n) { for (int i = 0; i < n; i++) if (s[i] == c) return true; return false; }
static bool dom_espace(char c) { return c == ' ' || c == '\n' || c == '\t' || c == '\r' || c == '\f'; }
static bool dom_lettre(char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'); }
static bool dom_est(const char *nom, const char *liste) {          /* liste « |a|b|c| » */
    int l = strlen(nom);
    for (const char *p = liste; p[0] && p[1]; p++)
        if (p[0] == '|' && !strncmp(p + 1, nom, l) && p[1 + l] == '|') return true;
    return false;
}
#define DOM_VIDES "|area|base|br|col|embed|hr|img|input|link|meta|param|source|track|wbr|keygen|"
#define DOM_BRUTES "|script|style|textarea|title|"

static jobj *dom_proto(js_t *j, const char *nom) {
    var_t *d = lookup(j->global, cstr(j, "__DOM"));
    if (!d) return j->obj_proto;
    val p = get(j, d->v, cstr(j, nom));
    return p.t == T_OBJ ? p.o : j->obj_proto;
}
static val dom_champ(js_t *j, jobj *o, const char *k) { prop_t *p = own(o, cstr(j, k)); return p ? p->v : UNDEF; }

static void dom_adopter(js_t *j, jobj *parent, jobj *enfant) {
    val l = dom_champ(j, parent, "childNodes");
    if (l.t != T_OBJ || l.o->kind != O_ARR) return;
    setc(j, enfant, "parentNode", objv(parent));
    arr_push(j, l.o, objv(enfant));
}
static void dom_texte(js_t *j, jobj *proto, jobj *parent, const char *s, int n) {
    if (n <= 0 || ++j->dom_noeuds > DOM_NOEUDS) return;
    jobj *t = mkobj(j, proto);
    setc(j, t, "nodeType", num(3));
    setc(j, t, "parentNode", NUL);
    setc(j, t, "__brut", strv(mkstr(j, s, n)));
    dom_adopter(j, parent, t);
}
/* les entités courantes, traduites en lettres ; les autres sont gardées telles quelles */
static jstr *dom_attribut(js_t *j, const char *s, int n) {
    if (!memchr_dom(s, '&', n)) return mkstr(j, s, n);
    char *b = alloc(j, n + 1);
    int k = 0;
    for (int i = 0; i < n; ) {
        if (s[i] == '&') {
            static const struct { const char *e; const char *c; } t[] = {
                { "amp", "&" }, { "lt", "<" }, { "gt", ">" }, { "quot", "\"" }, { "apos", "'" }, { "nbsp", "\302\240" },
                { "eacute", "é" }, { "egrave", "è" }, { "ecirc", "ê" }, { "euml", "ë" }, { "agrave", "à" }, { "acirc", "â" }, { "ccedil", "ç" },
                { "ugrave", "ù" }, { "ucirc", "û" }, { "ocirc", "ô" }, { "icirc", "î" }, { "iuml", "ï" }, { "Eacute", "É" }, { "Agrave", "À" },
                { "copy", "©" }, { "reg", "®" }, { "laquo", "«" }, { "raquo", "»" }, { "rsquo", "’" }, { "lsquo", "‘" }, { "ldquo", "“" }, { "rdquo", "”" },
                { "hellip", "…" }, { "mdash", "—" }, { "ndash", "–" }, { "euro", "€" }, { "deg", "°" }, { "times", "×" }, { "middot", "·" }, { "bull", "•" }, { "oelig", "œ" } };
            int f = i + 1;
            while (f < n && f < i + 12 && s[f] != ';') f++;
            if (f < n && s[f] == ';') {
                if (s[i + 1] == '#') {                       /* &#233; ou &#xE9; */
                    uint32_t v = 0;
                    bool hex = (s[i + 2] | 32) == 'x', bon = f > i + 2 + hex;
                    for (int q = i + 2 + hex; q < f && bon; q++) {
                        int c = hexv(s[q]);
                        if (c < 0 || (!hex && c > 9) || v > 0x10FFFF) bon = false; else v = v * (hex ? 16 : 10) + c;
                    }
                    if (bon && v > 0 && v <= 0x10FFFF) { put_utf8(b, &k, v); i = f + 1; continue; }
                } else {
                    bool vu = false;
                    for (int q = 0; q < (int)(sizeof t / sizeof *t) && !vu; q++)
                        if ((int)strlen(t[q].e) == f - i - 1 && !memcmp(s + i + 1, t[q].e, f - i - 1)) {
                            for (const char *c = t[q].c; *c; c++) b[k++] = *c;
                            vu = true;
                        }
                    if (vu) { i = f + 1; continue; }
                }
            }
        }
        b[k++] = s[i++];
    }
    return mkstr(j, b, k);
}
static jobj *dom_element(js_t *j, jobj *proto, const char *nom) {
    jobj *e = mkobj(j, proto);
    char maj[48];
    int l = 0;
    for (; nom[l] && l < 47; l++) maj[l] = nom[l] >= 'a' && nom[l] <= 'z' ? nom[l] - 32 : nom[l];
    jstr *m = nom_partage(j, maj, l);
    setc(j, e, "nodeType", num(1));
    setc(j, e, "tagName", strv(m));
    setc(j, e, "nodeName", strv(m));
    setc(j, e, "localName", strv(nom_partage(j, nom, l)));
    setc(j, e, "__a", objv(mkobj(j, j->obj_proto)));
    setc(j, e, "childNodes", objv(mkarr(j)));
    setc(j, e, "parentNode", NUL);
    return e;
}

/* lit du HTML et ajoute les noeuds à « racine » */
static void dom_analyser(js_t *j, const char *h, int len, jobj *racine, jobj *scripts) {
    jobj *pe = dom_proto(j, "Element"), *pt = dom_proto(j, "Text");
    enum { PILE_MAX = 200 };
    jobj *pile[PILE_MAX];
    char noms[PILE_MAX][16];
    int haut = 0;
    pile[0] = racine; noms[0][0] = 0;
    int i = 0;
    while (i < len && j->dom_noeuds < DOM_NOEUDS) {
        if (h[i] != '<' || i + 1 >= len || !(dom_lettre(h[i + 1]) || h[i + 1] == '/' || h[i + 1] == '!' || h[i + 1] == '?')) {
            int d = i++;
            while (i < len && h[i] != '<') i++;
            dom_texte(j, pt, pile[haut], h + d, i - d);
            continue;
        }
        if (h[i + 1] == '!' || h[i + 1] == '?') {
            if (i + 3 < len && h[i + 2] == '-' && h[i + 3] == '-') {
                i += 4;
                while (i + 2 < len && !(h[i] == '-' && h[i + 1] == '-' && h[i + 2] == '>')) i++;
                i += 3;
            } else { while (i < len && h[i] != '>') i++; i++; }
            continue;
        }
        bool fin = h[i + 1] == '/';
        i += fin ? 2 : 1;
        char nom[48];
        int l = 0;
        while (i < len && !dom_espace(h[i]) && h[i] != '>' && h[i] != '/') { if (l < 47) nom[l++] = h[i] >= 'A' && h[i] <= 'Z' ? h[i] + 32 : h[i]; i++; }
        nom[l] = 0;
        if (fin) {
            while (i < len && h[i] != '>') i++;
            i++;
            char court[16];
            strncpy(court, nom, sizeof court); court[sizeof court - 1] = 0;
            if (!strcmp(court, "body") || !strcmp(court, "html")) continue;    /* comme un navigateur : la suite reste dans <body> */
            for (int k = haut; k > 0; k--) if (!strcmp(noms[k], court)) { haut = k - 1; break; }
            continue;
        }
        if (!l) continue;
        /* les fermetures sous-entendues : un <li> ferme le précédent, un bloc ferme le paragraphe */
        if (haut) {
            const char *o = noms[haut];
            if ((!strcmp(o, "p") && dom_est(nom, "|p|div|ul|ol|li|table|h1|h2|h3|h4|h5|h6|form|section|article|nav|header|footer|blockquote|pre|")) ||
                (!strcmp(o, "li") && !strcmp(nom, "li")) || (!strcmp(o, "option") && !strcmp(nom, "option")) ||
                ((!strcmp(o, "td") || !strcmp(o, "th")) && (!strcmp(nom, "td") || !strcmp(nom, "th") || !strcmp(nom, "tr"))) ||
                (!strcmp(o, "tr") && !strcmp(nom, "tr"))) haut--;
            if (haut && !strcmp(noms[haut], "tr") && !strcmp(nom, "tr")) haut--;
        }
        jobj *e = dom_element(j, pe, nom);
        jobj *attrs = dom_champ(j, e, "__a").o;
        bool seule = false;
        for (int nb = 0; i < len && h[i] != '>'; ) {
            if (dom_espace(h[i])) { i++; continue; }
            if (h[i] == '/') { seule = i + 1 < len && h[i + 1] == '>'; i++; continue; }
            int d = i++;
            while (i < len && !dom_espace(h[i]) && h[i] != '=' && h[i] != '>' && h[i] != '/') i++;
            char an[64];
            int al = i - d > 63 ? 63 : i - d;
            for (int q = 0; q < al; q++) an[q] = h[d + q] >= 'A' && h[d + q] <= 'Z' ? h[d + q] + 32 : h[d + q];
            while (i < len && dom_espace(h[i])) i++;
            int vd = 0, vn = 0;
            if (i < len && h[i] == '=') {
                i++;
                while (i < len && dom_espace(h[i])) i++;
                if (i < len && (h[i] == '"' || h[i] == '\'')) {
                    char q = h[i++];
                    vd = i;
                    while (i < len && h[i] != q) i++;
                    vn = i - vd;
                    if (i < len) i++;
                } else {
                    vd = i;
                    while (i < len && !dom_espace(h[i]) && h[i] != '>') i++;
                    vn = i - vd;
                }
            }
            if (++nb <= 60) setprop(j, attrs, nom_partage(j, an, al), strv(dom_attribut(j, h + vd, vn)));
        }
        i++;
        if (++j->dom_noeuds > DOM_NOEUDS) break;
        dom_adopter(j, pile[haut], e);
        if (scripts && !strcmp(nom, "script")) arr_push(j, scripts, objv(e));
        if (dom_est(nom, DOM_VIDES) || seule) continue;
        if (dom_est(nom, DOM_BRUTES)) {                          /* contenu pris tel quel jusqu'à la fermeture */
            int d = i;
            while (i + 2 + l <= len && !(h[i] == '<' && h[i + 1] == '/' && !strnicmp(h + i + 2, nom, l))) i++;
            if (i + 2 + l > len) i = len;
            dom_texte(j, pt, e, h + d, i - d);
            while (i < len && h[i] != '>') i++;
            i++;
            continue;
        }
        if (haut < PILE_MAX - 1) { pile[++haut] = e; strncpy(noms[haut], nom, sizeof noms[0]); noms[haut][sizeof noms[0] - 1] = 0; }
    }
}

typedef struct { js_t *j; char *b; int len, cap; bool clics; } dom_texte_t;
static bool dom_ecoute_clic(js_t *j, jobj *n) {
    val e = dom_champ(j, n, "__ev");
    return e.t == T_OBJ && (own(e.o, cstr(j, "click")) || own(e.o, cstr(j, "mousedown")) || own(e.o, cstr(j, "pointerdown")));
}
static void dom_ajoute(dom_texte_t *t, const char *s, int n) { if (t->len < 3000000) app(&t->b, &t->len, &t->cap, s, n); }
static void dom_echappe(dom_texte_t *t, jstr *s, bool attribut) {
    int d = 0;
    for (int i = 0; i < s->len; i++) {
        const char *r = s->d[i] == '<' ? "&lt;" : s->d[i] == '>' ? "&gt;" : s->d[i] == '&' ? "&amp;" : attribut && s->d[i] == '"' ? "&quot;" : 0;
        if (!r) continue;
        dom_ajoute(t, s->d + d, i - d);
        dom_ajoute(t, r, strlen(r));
        d = i + 1;
    }
    dom_ajoute(t, s->d + d, s->len - d);
}
/* réécrit un noeud en HTML ; « dedans » : seulement ses enfants ; « affichage » : sans les scripts */
static void dom_ecrire(dom_texte_t *t, jobj *n, bool dedans, bool affichage, bool brut, int prof) {
    js_t *j = t->j;
    if (prof > 180) return;
    val type = dom_champ(j, n, "nodeType");
    if (type.t != T_NUM) return;
    if (type.n == 3) {
        val b = dom_champ(j, n, "__brut");
        if (b.t == T_STR) { dom_ajoute(t, b.s->d, b.s->len); return; }
        val d = dom_champ(j, n, "__data");
        if (d.t != T_STR) return;
        if (brut) dom_ajoute(t, d.s->d, d.s->len); else dom_echappe(t, d.s, false);
        return;
    }
    if (type.n == 8) return;
    val tag = dom_champ(j, n, "localName");
    const char *nom = tag.t == T_STR && tag.s->len < 48 ? tag.s->d : "";
    if (affichage && (!strcmp(nom, "script") || !strcmp(nom, "noscript"))) return;
    if (type.n == 1 && !dedans && *nom) {
        dom_ajoute(t, "<", 1);
        dom_ajoute(t, nom, strlen(nom));
        val a = dom_champ(j, n, "__a");
        if (a.t == T_OBJ) for (int i = 0; i < a.o->np; i++) {
            jstr *k = a.o->props[i].k;
            if (k->d[0] == 1 || a.o->props[i].v.t != T_STR) continue;
            dom_ajoute(t, " ", 1);
            dom_ajoute(t, k->d, k->len);
            dom_ajoute(t, "=\"", 2);
            dom_echappe(t, a.o->props[i].v.s, true);
            dom_ajoute(t, "\"", 1);
        }
        if (t->clics && j->dom_cases->len < 200 && (!strcmp(nom, "input") || !strcmp(nom, "textarea"))) {
            char x[32];
            int l = snprintf(x, sizeof x, " data-btchamp=\"%d\"", j->dom_cases->len);
            dom_ajoute(t, x, l);
            arr_push(j, j->dom_cases, objv(n));
        }
        /* un élément qui réagit au clic est numéroté : le navigateur en fera une zone cliquable */
        if (t->clics && j->dom_clics->len < 1500) {
            bool cliquable = dom_ecoute_clic(j, n) || (a.t == T_OBJ && own(a.o, cstr(j, "onclick"))) || dom_champ(j, n, "onclick").t == T_OBJ ||
                             (j->dom_delegue && (!strcmp(nom, "a") || !strcmp(nom, "button")));
            if (cliquable && strcmp(nom, "body") && strcmp(nom, "html")) {
                char x[32];
                int l = snprintf(x, sizeof x, " data-btclic=\"%d\"", j->dom_clics->len);
                dom_ajoute(t, x, l);
                arr_push(j, j->dom_clics, objv(n));
            }
        }
        dom_ajoute(t, ">", 1);
        if (dom_est(nom, DOM_VIDES)) return;
    }
    val l = dom_champ(j, n, "childNodes");
    bool interieur_brut = !strcmp(nom, "style") || !strcmp(nom, "script");
    if (l.t == T_OBJ && l.o->kind == O_ARR)
        for (int i = 0; i < l.o->len; i++) if (l.o->items[i].t == T_OBJ) dom_ecrire(t, l.o->items[i].o, false, affichage, interieur_brut, prof + 1);
    if (type.n == 1 && !dedans && *nom) { dom_ajoute(t, "</", 2); dom_ajoute(t, nom, strlen(nom)); dom_ajoute(t, ">", 1); }
}

static void dom_recolter(dom_texte_t *t, jobj *n, int prof) {
    js_t *j = t->j;
    val type = dom_champ(j, n, "nodeType");
    if (type.t != T_NUM || prof > 180) return;
    if (type.n == 3) {
        val b = dom_champ(j, n, "__brut"), d = dom_champ(j, n, "__data");
        if (b.t == T_STR) { jstr *s = dom_attribut(j, b.s->d, b.s->len); dom_ajoute(t, s->d, s->len); }
        else if (d.t == T_STR) dom_ajoute(t, d.s->d, d.s->len);
        return;
    }
    if (type.n == 8) return;
    val l = dom_champ(j, n, "childNodes");
    if (l.t == T_OBJ && l.o->kind == O_ARR)
        for (int i = 0; i < l.o->len; i++) if (l.o->items[i].t == T_OBJ) dom_recolter(t, l.o->items[i].o, prof + 1);
}

/* ---- natives appelées par dom.js ---- */
static val n_texte(js_t *j, val self, val *a, int n, jobj *fn) {
    (void)self; (void)fn;
    if (ARG(0).t != T_OBJ) return strv(cstr(j, ""));
    dom_texte_t t = { j, kmalloc(256), 0, 256, false };
    t.b[0] = 0;
    dom_recolter(&t, a[0].o, 0);
    val r = strv(mkstr(j, t.b, t.len));
    kfree(t.b);
    return r;
}
static val n_analyser(js_t *j, val self, val *a, int n, jobj *fn) {
    (void)self; (void)fn;
    if (n < 2 || a[1].t != T_OBJ) return UNDEF;
    jstr *s = to_str(j, a[0]);
    dom_analyser(j, s->d, s->len, a[1].o, 0);
    return UNDEF;
}
static val n_serialiser(js_t *j, val self, val *a, int n, jobj *fn) {
    (void)self; (void)fn;
    if (ARG(0).t != T_OBJ) return strv(cstr(j, ""));
    dom_texte_t t = { j, kmalloc(1024), 0, 1024, false };
    t.b[0] = 0;
    dom_ecrire(&t, a[0].o, truthy(ARG(1)), false, false, 0);
    val r = strv(mkstr(j, t.b, t.len));
    kfree(t.b);
    return r;
}
/* __chercher(racine, mode, nom) : 0 identifiant, 1 balise (« * » : toutes), 2 classe */
static void dom_chercher(js_t *j, jobj *n, int mode, jstr *nom, jobj *liste, int prof) {
    val l = dom_champ(j, n, "childNodes");
    if (l.t != T_OBJ || l.o->kind != O_ARR || prof > 180) return;
    for (int i = 0; i < l.o->len && liste->len < 20000; i++) {
        if (l.o->items[i].t != T_OBJ) continue;
        jobj *e = l.o->items[i].o;
        val type = dom_champ(j, e, "nodeType");
        if (type.t != T_NUM || type.n != 1) continue;
        bool oui = false;
        if (mode == 1) {
            val t = dom_champ(j, e, "tagName");
            oui = streq(nom, "*") || (t.t == T_STR && !stricmp(t.s->d, nom->d));
        } else {
            val a = dom_champ(j, e, "__a");
            prop_t *p = a.t == T_OBJ ? own(a.o, cstr(j, mode == 0 ? "id" : "class")) : 0;
            if (p && p->v.t == T_STR) {
                if (mode == 0) oui = jeq(p->v.s, nom);
                else for (const char *s = p->v.s->d; *s && !oui; ) {
                    while (dom_espace(*s)) s++;
                    const char *d = s;
                    while (*s && !dom_espace(*s)) s++;
                    oui = s - d == nom->len && nom->len && !memcmp(d, nom->d, nom->len);
                }
            }
        }
        if (oui) arr_push(j, liste, objv(e));
        dom_chercher(j, e, mode, nom, liste, prof + 1);
    }
}
static val n_chercher(js_t *j, val self, val *a, int n, jobj *fn) {
    (void)self; (void)fn;
    jobj *liste = mkarr(j);
    if (n >= 3 && a[0].t == T_OBJ) dom_chercher(j, a[0].o, (int)to_num(j, a[1]), to_str(j, a[2]), liste, 0);
    if (++j->steps > j->max_steps) { snprintf(j->err, sizeof j->err, "Script arrêté : trop long (boucle infinie ?)"); fatal(j, 0); }
    j->steps += liste->len;
    return objv(liste);
}

/* __requete(adresse) : [code, texte, type] ou null */
static val n_requete(js_t *j, val self, val *a, int n, jobj *fn) {
    (void)self; (void)fn;
    if (!j->host.requete || !n) return NUL;
    jstr *u = to_str(j, a[0]);
    int len = 0, status = 0;
    char type[80] = "";
    char *corps = j->host.requete(j->host.ud, u->d, &len, &status, type, sizeof type);
    if (!corps) return NUL;
    jobj *r = mkarr(j);
    arr_push(j, r, num(status));
    arr_push(j, r, strv(mkstr(j, corps, len)));
    arr_push(j, r, strv(cstr(j, type)));
    kfree(corps);
    return objv(r);
}

/* ---- interface avec le navigateur ---- */
size_t js_memoire(js_t *j) { return j->used; }

static val dom_global(js_t *j, const char *nom) { var_t *v = lookup(j->global, cstr(j, nom)); return v ? v->v : UNDEF; }

bool js_dom_charger(js_t *j, const char *html, int len, const char *url) {
    if (len > 1600000) return false;
    defg(j, "__analyser", n_analyser);
    defg(j, "__serialiser", n_serialiser);
    defg(j, "__chercher", n_chercher);
    defg(j, "__texte", n_texte);
    defg(j, "__requete", n_requete);
    char err[160];
    if (!js_run(j, DOM_JS, sizeof DOM_JS - 1, 0, 0, err, sizeof err)) {
#ifdef JS_TEST
        fprintf(stderr, "dom.js : %s\n", err);
#endif
        return false;
    }
    j->jmp_ok = true;
    if (__builtin_setjmp(j->jmp)) { j->jmp_ok = false; j->catch_jmp = 0; return false; }
    j->catch_jmp = 0;
    strncpy(j->dom_url, url ? url : "", sizeof j->dom_url - 1);
    j->dom_clics = mkarr(j);
    j->dom_cases = mkarr(j);
    jobj *fragment = dom_element(j, dom_proto(j, "Element"), "fragment");
    j->dom_scripts = mkarr(j);
    j->dom_noeuds = 0;
    dom_analyser(j, html, len, fragment, j->dom_scripts);
    val args[2] = { objv(fragment), strv(cstr(j, url ? url : "")) };
    j->steps = 0;
    int max = j->max_steps;
    j->max_steps = 40000000;
    call(j, dom_global(j, "__installer"), UNDEF, args, 2);
    j->max_steps = max;
    j->steps = 0;
    j->jmp_ok = false;
    j->differer = true;                       /* les minuteries attendront que tous les scripts soient passés */
    return true;
}
/* annonce le n-ième <script> de la page (document.currentScript, et place de document.write) */
void js_dom_script(js_t *j, int n) {
    val d = dom_global(j, "document");
    if (d.t != T_OBJ || !j->dom_scripts) return;
    setprop(j, d.o, cstr(j, "currentScript"), n >= 0 && n < j->dom_scripts->len ? j->dom_scripts->items[n] : NUL);
}
/* ce que le script a écrit avec document.write va juste après lui */
void js_dom_ecrit(js_t *j, const char *html, int len) {
    val d = dom_global(j, "document");
    if (d.t != T_OBJ || len <= 0) return;
    static const char code[] = "(function(t){var f=document.createDocumentFragment();__analyser(t,f);var s=document.currentScript;"
                               "if(s&&s.parentNode&&s.parentNode!==document.head){s.after(f);}else{document.body.append(f);}__sale=true;})";
    j->jmp_ok = true;
    if (__builtin_setjmp(j->jmp)) { j->jmp_ok = false; j->catch_jmp = 0; return; }
    j->catch_jmp = 0; j->steps = 0; j->depth = 0;
    val f = evaluer_texte(j, cstr(j, code), j->global);
    val a = strv(mkstr(j, html, len));
    appel_protege_args(j, f, &a, 1);
    j->jmp_ok = false;
}
static void dom_preparer_clics(js_t *j) {
    val d = dom_global(j, "document"), w = dom_global(j, "window");
    j->dom_clics->len = 0;
    j->dom_cases->len = 0;
    j->dom_delegue = w.t == T_OBJ && dom_ecoute_clic(j, w.o);
    if (d.t != T_OBJ) return;
    jobj *cibles[3] = { d.o, 0, 0 };
    val b = get(j, d, cstr(j, "body")), r = get(j, d, cstr(j, "documentElement"));
    if (b.t == T_OBJ) cibles[1] = b.o;
    if (r.t == T_OBJ) cibles[2] = r.o;
    for (int i = 0; i < 3; i++) if (cibles[i] && dom_ecoute_clic(j, cibles[i])) j->dom_delegue = true;
}
char *js_dom_html(js_t *j, int *len) {
    val d = dom_global(j, "document");
    if (d.t != T_OBJ) return 0;
    j->jmp_ok = true;
    if (__builtin_setjmp(j->jmp)) { j->jmp_ok = false; return 0; }
    j->catch_jmp = 0;
    dom_preparer_clics(j);
    dom_texte_t t = { j, kmalloc(4096), 0, 4096, true };
    t.b[0] = 0;
    val racine = get(j, d, cstr(j, "documentElement"));
    if (racine.t == T_OBJ) dom_ecrire(&t, racine.o, false, true, false, 0);
    j->jmp_ok = false;
    *len = t.len;
    return t.b;
}
/* fin du chargement : événements, minuteries, puis le HTML si la page a changé ou réagit au clic (sinon NULL) */
char *js_dom_fin(js_t *j, int *len) {
    char err[200];
    j->differer = false;
    js_run(j, "__fin();", 8, 0, 0, err, sizeof err);
    int n = 0;
    char *h = js_dom_html(j, &n);
    if (!h) return 0;
    if (!truthy(dom_global(j, "__sale")) && !j->dom_clics->len) { kfree(h); return 0; }
    *len = n;
    return h;
}
void js_dom_saisie(js_t *j, int n, const char *texte) {
    if (!j->dom_cases || n < 0 || n >= j->dom_cases->len) return;
    j->jmp_ok = true;
    if (__builtin_setjmp(j->jmp)) { j->jmp_ok = false; j->catch_jmp = 0; return; }
    j->catch_jmp = 0; j->steps = 0; j->depth = 0; j->coro = 0;
    val a[2] = { j->dom_cases->items[n], strv(mkstr(j, texte, strlen(texte))) };
    appel_protege_args(j, dom_global(j, "__saisir"), a, 2);
    boucle_evenements(j);
    j->jmp_ok = false;
}
int js_dom_cliquables(js_t *j) { return j->dom_clics ? j->dom_clics->len : 0; }
int js_dom_clic(js_t *j, int n) {
    if (!j->dom_clics || n < 0 || n >= j->dom_clics->len) return 0;
    val f = dom_global(j, "__cliquer"), el = j->dom_clics->items[n];
    j->jmp_ok = true;
    if (__builtin_setjmp(j->jmp)) { j->jmp_ok = false; j->catch_jmp = 0; return 0; }
    j->catch_jmp = 0; j->steps = 0; j->depth = 0; j->coro = 0;
    var_t *sale = lookup(j->global, cstr(j, "__sale"));
    if (sale) sale->v = boolv(0);
    bool refuse = false;
    if (appelable(f)) {
        void *jb[5], **avant = j->catch_jmp;
        j->catch_jmp = jb;
        if (__builtin_setjmp(jb) == 0) refuse = !truthy(call(j, f, UNDEF, &el, 1));
        j->catch_jmp = avant;
    }
    j->horloge = 0;
    boucle_evenements(j);
    j->jmp_ok = false;
    return (refuse ? 1 : 0) | (truthy(dom_global(j, "__sale")) ? 2 : 0);
}
const char *js_dom_adresse(js_t *j) {
    val l = dom_global(j, "location");
    if (l.t != T_OBJ) return 0;
    prop_t *p = own(l.o, cstr(j, "href"));
    if (!p || p->v.t != T_STR || !p->v.s->len || !strncmp(p->v.s->d, j->dom_url, sizeof j->dom_url - 1)) return 0;
    return p->v.s->d;
}
