/* BTOS — moteur JavaScript écrit de zéro.
 * 1. valeurs et mémoire   2. analyse lexicale   3. analyse syntaxique (arbre)
 * 4. interpréteur         5. bibliothèque standard (Math, String, Array, JSON, console, document…) */
#include "js.h"
#include "regex.h"
#include "coro.h"

#ifdef JS_TEST
#include <string.h>
#include <stdlib.h>
#include <stdio.h>
#define kmalloc malloc
#define kfree free
#include <strings.h>
#define strnicmp strncasecmp
#define stricmp strcasecmp
static int ticks;
#else
#include "kernel.h"
#endif

typedef struct jstr jstr;
typedef struct jobj jobj;
typedef struct node node;
typedef struct env env;

enum { T_UNDEF, T_NULL, T_BOOL, T_NUM, T_STR, T_OBJ };
typedef struct { uint8_t t; union { int b; double n; jstr *s; jobj *o; }; } val;

struct jstr { int len; char d[]; };
typedef struct { jstr *k; val v; } prop_t;
enum { O_OBJ, O_ARR, O_FUNC, O_NATIVE, O_ACC, O_PROXY };     /* O_ACC : couple getter / setter */
typedef val (*native_fn)(js_t *, val self, val *a, int n, jobj *fn);
struct jobj {
    uint8_t kind;
    prop_t *props; int np, cp;
    jobj *proto;
    val *items; int len, cap;              /* tableaux */
    node *fn; env *clo; val bound_this;    /* fonctions */
    native_fn native; val data[2];         /* fonctions natives */
    jobj *home;                            /* classe parente (super) */
};
typedef struct { jstr *k; val v; bool konst; } var_t;
struct env { env *up; var_t *v; int n, c; bool func; val self; bool has_self; jobj *fnobj; };

struct js {
    uint8_t *arena; size_t size, used;
    js_host_t host;
    void *jmp[5]; bool jmp_ok;              /* sortie d'urgence (mémoire, erreur interne) */
    void **catch_jmp; val thrown;
    env *global;
    jobj *window;                           /* ses propriétés sont les variables globales */
    jobj *re_proto;                         /* prototype des expressions régulières */
    jobj *gen_proto;                        /* prototype des générateurs */
    const regex_t *re_courant;              /* dernière expression compilée (pour les noms de groupes) */
    struct coro *coro;                      /* fonction suspendable en cours d'exécution */
    void *piles;                            /* piles de fonctions terminées, à réutiliser */
    jstr *label;                            /* étiquette visée par « break nom » ou « continue nom » */
    jobj *micro; int micro_tete;            /* suites de promesses à exécuter */
    double horloge; int no_minuterie, no_symbole;
    bool differer;                          /* page web : les minuteries attendent la fin des scripts */
    jobj *dom_scripts; int dom_noeuds;
    jobj *dom_clics; bool dom_delegue;      /* éléments cliquables ; un écouteur général est posé */
    jobj *dom_cases;                        /* cases de saisie, numérotées comme dans le HTML rendu */
    char dom_url[512];
    jstr *noms[2048];                       /* noms déjà rencontrés : un seul exemplaire de chacun */
    jobj *obj_proto, *arr_proto, *fun_proto, *str_proto, *num_proto;
    int steps, depth, max_steps;
    char err[200];
    jobj *timers;
};

static val UNDEF = { T_UNDEF, { 0 } };
static val NUL = { T_NULL, { 0 } };
static val num(double n) { val v; v.t = T_NUM; v.n = n; return v; }
static val boolv(int b) { val v; v.t = T_BOOL; v.b = !!b; return v; }
static val strv(jstr *s) { val v; v.t = T_STR; v.s = s; return v; }
static val objv(jobj *o) { val v; v.t = T_OBJ; v.o = o; return v; }

/* ================================================================ 1. mémoire */
static void fatal(js_t *j, const char *msg);
static void *alloc(js_t *j, size_t n) {
    n = (n + 7) & ~7u;
    if (j->used + n > j->size) fatal(j, "mémoire du script épuisée");
    void *p = j->arena + j->used;
    j->used += n;
    memset(p, 0, n);
    return p;
}

static jstr *mkstr(js_t *j, const char *s, int len) {
    jstr *r = alloc(j, sizeof(jstr) + len + 1);
    r->len = len; memcpy(r->d, s, len); r->d[len] = 0;
    return r;
}
static jstr *cstr(js_t *j, const char *s);
/* les scripts compressés répètent sans cesse « a », « b », « this » : les textes ne changeant jamais, on les partage */
static jstr *nom_partage(js_t *j, const char *s, int len) {
    uint32_t h = 2166136261u;
    for (int i = 0; i < len; i++) h = (h ^ (uint8_t)s[i]) * 16777619u;
    jstr **c = &j->noms[h & 2047];
    if (!*c || (*c)->len != len || memcmp((*c)->d, s, len)) *c = mkstr(j, s, len);
    return *c;
}
static jstr *cstr(js_t *j, const char *s) {
    int l = strlen(s);
    return l < 40 ? nom_partage(j, s, l) : mkstr(j, s, l);
}
static bool streq(jstr *a, const char *b) { return (int)strlen(b) == a->len && !memcmp(a->d, b, a->len); }
static bool jeq(jstr *a, jstr *b) { return a == b || (a->len == b->len && !memcmp(a->d, b->d, a->len)); }

static jobj *mkobj(js_t *j, jobj *proto) { jobj *o = alloc(j, sizeof *o); o->proto = proto; return o; }
static jobj *mkarr(js_t *j) { jobj *o = mkobj(j, j->arr_proto); o->kind = O_ARR; return o; }

static void arr_push(js_t *j, jobj *a, val v) {
    if (a->len == a->cap) {
        int nc = a->cap ? a->cap * 2 : 8;
        val *ni = alloc(j, nc * sizeof(val));
        if (a->items) memcpy(ni, a->items, a->len * sizeof(val));
        a->items = ni; a->cap = nc;
    }
    a->items[a->len++] = v;
}

static prop_t *own(jobj *o, jstr *k) {
    for (int i = 0; i < o->np; i++) if (jeq(o->props[i].k, k)) return &o->props[i];
    return 0;
}
static void setprop(js_t *j, jobj *o, jstr *k, val v) {
    prop_t *p = own(o, k);
    if (p) { p->v = v; return; }
    if (o->np == o->cp) {
        int nc = o->cp ? o->cp * 2 : 4;
        prop_t *np = alloc(j, nc * sizeof(prop_t));
        if (o->props) memcpy(np, o->props, o->np * sizeof(prop_t));
        o->props = np; o->cp = nc;
    }
    o->props[o->np].k = k; o->props[o->np].v = v; o->np++;
}
static void setc(js_t *j, jobj *o, const char *k, val v) { setprop(j, o, cstr(j, k), v); }
/* ajoute un getter ou un setter (l'autre moitié, déjà là, est gardée) */
static void definir_acces(js_t *j, jobj *o, jstr *k, val getter, val setter) {
    prop_t *p = own(o, k);
    jobj *a = p && p->v.t == T_OBJ && p->v.o->kind == O_ACC ? p->v.o : 0;
    if (!a) {
        a = alloc(j, sizeof *a); a->kind = O_ACC; a->data[0] = UNDEF; a->data[1] = UNDEF;
        setprop(j, o, k, objv(a));
    }
    if (getter.t != T_UNDEF) a->data[0] = getter;
    if (setter.t != T_UNDEF) a->data[1] = setter;
}

static jobj *mknative(js_t *j, native_fn f) { jobj *o = mkobj(j, j->fun_proto); o->kind = O_NATIVE; o->native = f; return o; }
static void defn(js_t *j, jobj *o, const char *name, native_fn f) { setc(j, o, name, objv(mknative(j, f))); }

/* ---------------- nombres <-> texte ---------------- */
static bool strchr_c(const char *set, char c) { for (; *set; set++) if (*set == c) return true; return false; }

static double floor_d(double x) {
    if (x != x || x > 4.5e15 || x < -4.5e15) return x;
    double t = (double)(long long)x;
    return t > x ? t - 1 : t;
}

static double str_to_num(const char *s, int len, bool strict);
static int num_to_str(double n, char *o) {
    if (n != n) return strlen(strcpy(o, "NaN"));
    if (n == 1.0 / 0.0) return strlen(strcpy(o, "Infinity"));
    if (n == -1.0 / 0.0) return strlen(strcpy(o, "-Infinity"));
    if (n == 0) return strlen(strcpy(o, "0"));
    int k = 0;
    if (n < 0) { o[k++] = '-'; n = -n; }
    if (n == floor_d(n) && n < 1e18) {
        char t[24]; int m = 0; unsigned long long v = (unsigned long long)n;
        while (v) { t[m++] = '0' + v % 10; v /= 10; }
        while (m) o[k++] = t[--m];
        o[k] = 0; return k;
    }
    /* le plus court nombre de chiffres (15 à 17) qui redonne exactement la même valeur */
    char dg[20]; int nd = 0, e = 0;
    for (int prec = 15; prec <= 17; prec++) {
        long double x = n; e = 0;
        while (x >= 10) { x /= 10; e++; }
        while (x < 1) { x *= 10; e--; }
        long double sc = 1; for (int i = 1; i < prec; i++) sc *= 10;
        unsigned long long m = (unsigned long long)(x * sc + 0.5L);
        if (m >= (unsigned long long)(sc * 10)) { m /= 10; e++; }
        for (int i = prec - 1; i >= 0; i--) { dg[i] = '0' + m % 10; m /= 10; }
        nd = prec; while (nd > 1 && dg[nd - 1] == '0') nd--;
        char t[40]; int q = 0;
        for (int i = 0; i < nd; i++) t[q++] = dg[i];
        t[q++] = 'e'; q += snprintf(t + q, 8, "%d", e - nd + 1);
        if (str_to_num(t, q, true) == n) break;
    }
    if (e >= -7 + 1 && e < 21) {
        if (e < 0) { o[k++] = '0'; o[k++] = '.'; for (int i = -1; i > e; i--) o[k++] = '0'; for (int i = 0; i < nd; i++) o[k++] = dg[i]; }
        else { for (int i = 0; i <= e || i < nd; i++) { if (i == e + 1) o[k++] = '.'; o[k++] = i < nd ? dg[i] : '0'; } }
    } else {
        o[k++] = dg[0];
        if (nd > 1) { o[k++] = '.'; for (int i = 1; i < nd; i++) o[k++] = dg[i]; }
        o[k++] = 'e'; o[k++] = e < 0 ? '-' : '+';
        int ae = e < 0 ? -e : e; char t[6]; int m2 = 0;
        do { t[m2++] = '0' + ae % 10; ae /= 10; } while (ae);
        while (m2) o[k++] = t[--m2];
    }
    o[k] = 0;
    return k;
}

static double str_to_num(const char *s, int len, bool strict) {
    int i = 0;
    while (i < len && (s[i] == ' ' || s[i] == '\t' || s[i] == '\n' || s[i] == '\r')) i++;
    int e = len; while (e > i && (s[e - 1] == ' ' || s[e - 1] == '\t' || s[e - 1] == '\n' || s[e - 1] == '\r')) e--;
    if (i == e) return strict ? 0 : 0.0 / 0.0;
    double sign = 1;
    if (s[i] == '-' || s[i] == '+') { if (s[i] == '-') sign = -1; i++; }
    if (e - i >= 8 && !memcmp(s + i, "Infinity", 8)) return sign / 0.0;
    if (e - i > 2 && s[i] == '0' && (s[i + 1] | 32) == 'x') {
        double v = 0; i += 2;
        int st = i;
        for (; i < e; i++) { int c = s[i] | 32, d = c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1; if (d < 0) break; v = v * 16 + d; }
        if (i == st || (strict && i != e)) return 0.0 / 0.0;
        return sign * v;
    }
    unsigned long long mant = 0; int digits = 0, ex = 0;
    while (i < e && s[i] >= '0' && s[i] <= '9') { if (mant < 1000000000000000000ULL) mant = mant * 10 + (s[i] - '0'); else ex++; i++; digits++; }
    if (i < e && s[i] == '.') { i++; while (i < e && s[i] >= '0' && s[i] <= '9') { if (mant < 1000000000000000000ULL) { mant = mant * 10 + (s[i] - '0'); ex--; } i++; digits++; } }
    if (!digits) return 0.0 / 0.0;
    if (i < e && (s[i] | 32) == 'e') {
        int j2 = i + 1, es = 1, ev = 0;
        if (j2 < e && (s[j2] == '-' || s[j2] == '+')) { if (s[j2] == '-') es = -1; j2++; }
        if (j2 < e && s[j2] >= '0' && s[j2] <= '9') { while (j2 < e && s[j2] >= '0' && s[j2] <= '9') ev = ev * 10 + (s[j2++] - '0'); ex += es * ev; i = j2; }
    }
    if (strict && i != e) return 0.0 / 0.0;
    long double v = mant, p10 = 1, b = 10;
    int ae = ex < 0 ? -ex : ex;
    if (ae > 4950) return ex < 0 ? sign * 0.0 : sign / 0.0;
    while (ae) { if (ae & 1) p10 *= b; b *= b; ae >>= 1; }
    v = ex < 0 ? v / p10 : v * p10;
    return sign * (double)v;
}

/* ================================================================ 2. analyse lexicale */
enum { K_EOF, K_NUM, K_STR, K_TPL, K_ID, K_PUN };
typedef struct {
    const char *src; int len, pos;
    int kind; int start, end; double num; jstr *str; bool nl;   /* jeton courant */
    char pun[5];
    int line;
    bool muet;                              /* lecture en avance : on ne garde aucun texte */
} lex_t;

static bool is_id0(int c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_' || c == '$' || c >= 0x80; }
static bool is_id(int c) { return is_id0(c) || (c >= '0' && c <= '9'); }

static void syntax(js_t *j, lex_t *L, const char *msg);

static void put_utf8(char *b, int *n, int cp) {
    if (cp < 0x80) b[(*n)++] = cp;
    else if (cp < 0x800) { b[(*n)++] = 0xC0 | (cp >> 6); b[(*n)++] = 0x80 | (cp & 63); }
    else if (cp < 0x10000) { b[(*n)++] = 0xE0 | (cp >> 12); b[(*n)++] = 0x80 | ((cp >> 6) & 63); b[(*n)++] = 0x80 | (cp & 63); }
    else { b[(*n)++] = 0xF0 | (cp >> 18); b[(*n)++] = 0x80 | ((cp >> 12) & 63); b[(*n)++] = 0x80 | ((cp >> 6) & 63); b[(*n)++] = 0x80 | (cp & 63); }
}

static int hexv(int c) { c |= 32; return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1; }

/* un octet du script, ou 0 au-delà de sa fin : un script coupé ne fait jamais lire à côté */
static char oct_a(lex_t *L, int p) { return p < L->len ? L->src[p] : 0; }

/* lit une chaîne entre quotes (ou un morceau de gabarit) en décodant les échappements */
static jstr *read_str(js_t *j, lex_t *L, char q, bool tpl, bool *dollar) {
    int cap = 64, n = 0; char *b = kmalloc(cap);
    for (;;) {
        if (L->pos >= L->len) { kfree(b); syntax(j, L, "chaîne non terminée"); }
        char c = L->src[L->pos];
        if (tpl && c == '$' && L->pos + 1 < L->len && L->src[L->pos + 1] == '{') { L->pos += 2; *dollar = true; break; }
        if (c == q) { L->pos++; if (dollar) *dollar = false; break; }
        if (!tpl && c == '\n') { kfree(b); syntax(j, L, "chaîne non terminée"); }
        if (n + 8 > cap) { cap *= 2; char *nb = kmalloc(cap); memcpy(nb, b, n); kfree(b); b = nb; }
        L->pos++;
        if (c == '\n') L->line++;
        if (c != '\\') { b[n++] = c; continue; }
        if (L->pos >= L->len) { kfree(b); syntax(j, L, "chaîne non terminée"); }
        c = L->src[L->pos++];
        switch (c) {
        case 'n': b[n++] = '\n'; break; case 't': b[n++] = '\t'; break; case 'r': b[n++] = '\r'; break;
        case 'b': b[n++] = '\b'; break; case 'f': b[n++] = '\f'; break; case 'v': b[n++] = '\v'; break;
        case '0': b[n++] = 0; break;
        case '\n': L->line++; break;
        case 'x': { int v = hexv(oct_a(L, L->pos)) * 16 + hexv(oct_a(L, L->pos + 1)); L->pos += 2; put_utf8(b, &n, v < 0 ? '?' : v); break; }
        case 'u': {
            int v = 0;
            if (oct_a(L, L->pos) == '{') { L->pos++; while (L->pos < L->len && L->src[L->pos] != '}') { v = v * 16 + hexv(L->src[L->pos++]); if (v < 0 || v > 0x10FFFF) v = '?'; } L->pos++; }
            else { for (int i = 0; i < 4; i++) v = v * 16 + hexv(oct_a(L, L->pos++)); }
            if (v < 0) v = '?';
            if (v >= 0xD800 && v < 0xDC00 && oct_a(L, L->pos) == '\\' && oct_a(L, L->pos + 1) == 'u') {
                int lo = 0; for (int i = 0; i < 4; i++) lo = lo * 16 + hexv(oct_a(L, L->pos + 2 + i));
                if (lo >= 0xDC00 && lo < 0xE000) { v = 0x10000 + ((v - 0xD800) << 10) + (lo - 0xDC00); L->pos += 6; }
            }
            put_utf8(b, &n, v);
            break;
        }
        default: b[n++] = c;
        }
    }
    jstr *s = mkstr(j, b, n);
    kfree(b);
    return s;
}

static const char *puncts[] = {
    ">>>=", "...", "===", "!==", "**=", "<<=", ">>=", ">>>", "&&=", "||=", "?" "?=",
    "=>", "==", "!=", "<=", ">=", "&&", "||", "??", "?.", "++", "--", "+=", "-=", "*=", "/=", "%=", "&=", "|=", "^=",
    "<<", ">>", "**", 0 };

static jstr *nom_decode(js_t *j, const char *s, int len) {
    int k = 0;
    while (k < len && s[k] != '\\') k++;
    if (k == len) return nom_partage(j, s, len);
    char t[256]; int n = 0;
    for (int i = 0; i < len && n < 248; ) {
        if (s[i] != '\\') { t[n++] = s[i++]; continue; }
        i += 2;
        int v = 0, max = 4;
        if (i < len && s[i] == '{') { i++; max = 6; }
        for (int q = 0; q < max && i < len && hexv(s[i]) >= 0; q++) v = v * 16 + hexv(s[i++]);
        if (i < len && s[i] == '}') i++;
        put_utf8(t, &n, v > 0 && v <= 0x10FFFF ? v : '?');
    }
    return nom_partage(j, t, n);
}

static void next(js_t *j, lex_t *L) {
    L->nl = false;
    for (;;) {                                               /* espaces et commentaires */
        if (L->pos >= L->len) break;
        char c = L->src[L->pos];
        if (c == '\n') { L->nl = true; L->line++; L->pos++; continue; }
        if (c == ' ' || c == '\t' || c == '\r' || c == '\f' || c == '\v') { L->pos++; continue; }
        if ((uint8_t)c == 0xC2 && L->pos + 1 < L->len && (uint8_t)L->src[L->pos + 1] == 0xA0) { L->pos += 2; continue; }
        if (c == '/' && L->pos + 1 < L->len && L->src[L->pos + 1] == '/') { while (L->pos < L->len && L->src[L->pos] != '\n') L->pos++; continue; }
        if (c == '/' && L->pos + 1 < L->len && L->src[L->pos + 1] == '*') {
            L->pos += 2;
            while (L->pos + 1 < L->len && !(L->src[L->pos] == '*' && L->src[L->pos + 1] == '/')) { if (L->src[L->pos] == '\n') { L->nl = true; L->line++; } L->pos++; }
            L->pos += 2; continue;
        }
        if (c == '<' && L->pos + 3 < L->len && !memcmp(L->src + L->pos, "<!--", 4)) { while (L->pos < L->len && L->src[L->pos] != '\n') L->pos++; continue; }
        break;
    }
    L->start = L->pos;
    if (L->pos >= L->len) { L->kind = K_EOF; L->end = L->pos; return; }
    uint8_t c = L->src[L->pos];
    if ((c >= '0' && c <= '9') || (c == '.' && L->pos + 1 < L->len && L->src[L->pos + 1] >= '0' && L->src[L->pos + 1] <= '9')) {
        int p = L->pos;
        if (c == '0' && p + 1 < L->len && ((L->src[p + 1] | 32) == 'x' || (L->src[p + 1] | 32) == 'b' || (L->src[p + 1] | 32) == 'o')) {
            int base = (L->src[p + 1] | 32) == 'x' ? 16 : (L->src[p + 1] | 32) == 'b' ? 2 : 8;
            p += 2; double v = 0;
            while (p < L->len && (hexv(L->src[p]) >= 0 || L->src[p] == '_') ) { if (L->src[p] != '_') { int d = hexv(L->src[p]); if (d >= base) break; v = v * base + d; } p++; }
            L->num = v; L->pos = p;
        } else {
            char t[64]; int n = 0;
            bool point = false, expo = false;              /* « 1..toString() » : un seul point par nombre */
            while (p < L->len && n < 63) {
                char x = L->src[p];
                if (x == '.') { if (point || expo) break; point = true; }
                else if ((x | 32) == 'e') { if (expo) break; expo = true; }
                else if (x == '-' || x == '+') { if ((L->src[p - 1] | 32) != 'e') break; }
                else if (!((x >= '0' && x <= '9') || x == '_')) break;
                if (x != '_') t[n++] = x;
                p++;
            }
            L->num = str_to_num(t, n, false); L->pos = p;
        }
        if (L->pos < L->len && L->src[L->pos] == 'n') L->pos++;      /* BigInt : traité comme un nombre */
        L->kind = K_NUM; L->end = L->pos; return;
    }
    if (c == '"' || c == '\'') {
        L->pos++;
        if (L->muet) {
            while (L->pos < L->len && L->src[L->pos] != (char)c && L->src[L->pos] != '\n') L->pos += L->src[L->pos] == '\\' ? 2 : 1;
            if (L->pos < L->len) L->pos++; else L->pos = L->len;
        } else L->str = read_str(j, L, c, false, 0);
        L->kind = K_STR; L->end = L->pos; return;
    }
    if (c == '`') { L->pos++; L->kind = K_TPL; L->end = L->pos; return; }   /* le gabarit est lu par l'analyseur */
    if (is_id0(c) || (c == '\\' && L->pos + 1 < L->len && L->src[L->pos + 1] == 'u')) {
        int p = L->pos;
        while (p < L->len) {
            if (L->src[p] == '\\' && p + 1 < L->len && L->src[p + 1] == 'u') {          /* \uXXXX dans un nom */
                p += 2;
                if (p < L->len && L->src[p] == '{') { while (p < L->len && L->src[p] != '}') p++; if (p < L->len) p++; }
                else for (int i = 0; i < 4 && p < L->len && hexv(L->src[p]) >= 0; i++) p++;
            } else if (is_id((uint8_t)L->src[p])) p++;
            else break;
        }
        L->pos = p; L->kind = K_ID; L->end = p;
        L->str = L->muet ? 0 : nom_decode(j, L->src + L->start, p - L->start);
        return;
    }
    if (c == '#' && L->pos + 1 < L->len && is_id0((uint8_t)L->src[L->pos + 1])) {   /* champ privé #x : nom ordinaire */
        int p = L->pos + 1;
        while (p < L->len && is_id((uint8_t)L->src[p])) p++;
        L->pos = p; L->kind = K_ID; L->end = p;
        L->str = L->muet ? 0 : nom_partage(j, L->src + L->start, p - L->start);
        return;
    }
    for (int i = 0; puncts[i]; i++) {
        int n = strlen(puncts[i]);
        if (L->pos + n <= L->len && !memcmp(L->src + L->pos, puncts[i], n)) {
            if (!strcmp(puncts[i], "?.") && L->pos + 2 < L->len && L->src[L->pos + 2] >= '0' && L->src[L->pos + 2] <= '9') continue;
            memcpy(L->pun, puncts[i], n + 1); L->pos += n; L->kind = K_PUN; L->end = L->pos; return;
        }
    }
    L->pun[0] = c; L->pun[1] = 0; L->pos++; L->kind = K_PUN; L->end = L->pos;
}

static bool is_p(lex_t *L, const char *p) { return L->kind == K_PUN && !strcmp(L->pun, p); }
static bool is_k(lex_t *L, const char *k) { return L->kind == K_ID && (int)strlen(k) == L->end - L->start && !memcmp(L->src + L->start, k, L->end - L->start); }

/* ================================================================ 3. analyse syntaxique */
enum {
    N_NUM, N_STR, N_TPL, N_ID, N_THIS, N_ARR, N_OBJ, N_FUNC, N_CALL, N_NEW, N_MEMBER, N_UNARY, N_BIN, N_LOGIC,
    N_ASSIGN, N_UPDATE, N_COND, N_SEQ, N_SPREAD, N_SUPER, N_YIELD, N_TAG, N_REGEX,
    S_VAR, S_EXPR, S_BLOCK, S_IF, S_WHILE, S_DO, S_FOR, S_FORIN, S_FOROF, S_RETURN, S_BREAK, S_CONTINUE, S_THROW,
    S_TRY, S_FUNC, S_EMPTY, S_SWITCH, S_CLASS, N_CLASS, S_LABEL,
};
struct node {
    uint8_t type; uint16_t flags; int line;
    char op[5];
    double num; jstr *str;
    node *a, *b, *c, *d;
    node **list; int n;
#ifdef JS_TEST
    const char *ou;                                /* place dans le texte, pour la mise au point */
#endif
};
/* drapeaux */
#define F_ARROW 1
#define F_VAR 1                                 /* sur S_VAR : « var », visible dans toute la fonction */
#define F_EXPRBODY 2
#define F_OPTIONAL 4
#define F_COMPUTED 8
#define F_PREFIX 16
#define F_CONST 32
#define F_STATIC 64
#define F_GETTER 128
#define F_SETTER 256
#define F_ASYNC 512
#define F_GEN 1024
#define F_VU 4096                                 /* le corps a déjà été examiné (voir contient) */
#define F_OUI 8192
#define F_NOMMEE 2048                             /* expression « function nom(){} » : le nom n'existe qu'à l'intérieur */

typedef struct { js_t *j; lex_t L; int depth; } parser_t;

static void syntax(js_t *j, lex_t *L, const char *msg) {
#ifdef JS_TEST
    if (getenv("JSDEBUG")) fprintf(stderr, "SYNTAXE %s : [%.*s >>> %.*s]\n", msg, L->start > 160 ? 160 : L->start, L->src + (L->start > 160 ? L->start - 160 : 0), L->len - L->start > 80 ? 80 : L->len - L->start, L->src + L->start);
#endif
    snprintf(j->err, sizeof j->err, "Erreur de syntaxe ligne %d : %s", L->line, msg);
    fatal(j, 0);
}

static node *mk(parser_t *P, int type) {
    node *n = alloc(P->j, sizeof *n); n->type = type; n->line = P->L.line;
#ifdef JS_TEST
    n->ou = P->L.src + P->L.start;
#endif
    return n;
}
#ifdef JS_TEST
static node *dernier_noeud;
static void montrer_ou(const char *quoi) {
    static int combien;
    if (getenv("JSDEBUG") && dernier_noeud && dernier_noeud->ou && combien++ < 12)
        fprintf(stderr, "OU %s : [%.90s >>> %.110s]\n", quoi, dernier_noeud->ou - 90, dernier_noeud->ou);
}
#endif
static void push(parser_t *P, node *parent, node *child) {
    if (!(parent->n & 7)) {                                 /* capacité par paquets de 8 */
        node **nl = alloc(P->j, (parent->n + 8) * sizeof(node *));
        if (parent->list) memcpy(nl, parent->list, parent->n * sizeof(node *));
        parent->list = nl;
    }
    parent->list[parent->n++] = child;
}

static void adv(parser_t *P) { next(P->j, &P->L); }
static void expect(parser_t *P, const char *p) {
    if (!is_p(&P->L, p)) { char m[64]; snprintf(m, sizeof m, "« %s » attendu", p); syntax(P->j, &P->L, m); }
    adv(P);
}
static bool accept(parser_t *P, const char *p) { if (is_p(&P->L, p)) { adv(P); return true; } return false; }
static void semi(parser_t *P) {
    if (accept(P, ";")) return;
    if (is_p(&P->L, "}") || P->L.kind == K_EOF || P->L.nl) return;
    syntax(P->j, &P->L, "« ; » attendu");
}

static node *expr(parser_t *P);
static node *assign(parser_t *P);
static node *statement(parser_t *P);
static bool no_in_flag;
static node *class_def(parser_t *P);
static node *pattern(parser_t *P);
static node *to_pattern(parser_t *P, node *e);

static jstr *ident(parser_t *P) {
    if (P->L.kind != K_ID) syntax(P->j, &P->L, "nom attendu");
    jstr *s = P->L.str; adv(P); return s;
}

static node *template_lit(parser_t *P) {
    node *t = mk(P, N_TPL);
    P->L.pos = P->L.end;
    for (;;) {
        bool dollar;
        node *s = mk(P, N_STR);
        s->str = read_str(P->j, &P->L, '`', true, &dollar);
        push(P, t, s);
        if (!dollar) break;
        adv(P);
        push(P, t, expr(P));
        if (!is_p(&P->L, "}")) syntax(P->j, &P->L, "« } » attendu dans le gabarit");
        P->L.pos = P->L.end;
    }
    adv(P);
    return t;
}

/* la barre oblique fermante d'une expression régulière commençant ici, ou -1 */
static int fin_regex(lex_t *L) {
    bool cls = false;
    for (int p = L->start + 1; p < L->len; p++) {
        char c = L->src[p];
        if (c == '\\') p++;
        else if (c == '[') cls = true;
        else if (c == ']') cls = false;
        else if (c == '/' && !cls) return p;
        else if (c == '\n') break;
    }
    return -1;
}

/* regarde si « ( ... ) => » commence ici (fonction fléchée) */
static bool arrow_ahead(parser_t *P) {
    lex_t save = P->L; int depth = 0;
    P->L.muet = true;
    /* presque toutes les parenthèses ne sont pas des paramètres : les deux premiers mots le disent */
    adv(P);
    bool possible = P->L.kind == K_ID || is_p(&P->L, ")") || is_p(&P->L, "{") || is_p(&P->L, "[") || is_p(&P->L, "...");
    if (possible && P->L.kind == K_ID) { adv(P); possible = is_p(&P->L, ",") || is_p(&P->L, ")") || is_p(&P->L, "="); }
    P->L = save;
    if (!possible) return false;
    P->L.muet = true;
    bool valeur = false;                      /* le mot précédent termine une valeur : « / » est alors une division */
    for (;;) {
        if (P->L.kind == K_EOF) break;
        if (!valeur && (is_p(&P->L, "/") || is_p(&P->L, "/="))) {
            int f = fin_regex(&P->L);
            if (f > 0) { P->L.pos = f + 1; adv(P); valeur = true; continue; }
        }
        valeur = P->L.kind == K_NUM || P->L.kind == K_STR || is_p(&P->L, ")") || is_p(&P->L, "]") || is_p(&P->L, "}") ||
                 (P->L.kind == K_ID && !is_k(&P->L, "return") && !is_k(&P->L, "typeof") && !is_k(&P->L, "case"));
        if (is_p(&P->L, "(") || is_p(&P->L, "[") || is_p(&P->L, "{")) depth++;
        if (is_p(&P->L, ")") || is_p(&P->L, "]") || is_p(&P->L, "}")) { depth--; if (!depth) { adv(P); break; } }
        if (P->L.kind == K_TPL) { P->L = save; return false; }
        adv(P);
    }
    bool r = is_p(&P->L, "=>") && !P->L.nl;
    P->L = save;
    return r;
}

/* paramètres : nom, nom = défaut, ...reste */
static void params(parser_t *P, node *f) {
    expect(P, "(");
    while (!is_p(&P->L, ")")) {
        node *p = mk(P, N_ID);
        if (accept(P, "...")) p->flags |= F_PREFIX;
        if (is_p(&P->L, "{") || is_p(&P->L, "[")) { p->b = pattern(P); if (p->b->c) { p->a = p->b->c; p->b->c = 0; } }
        else { p->str = ident(P); if (accept(P, "=")) p->a = assign(P); }
        push(P, f, p);
        if (!accept(P, ",")) break;
    }
    expect(P, ")");
}

static node *block_body(parser_t *P) {
    node *b = mk(P, S_BLOCK);
    expect(P, "{");
    while (!is_p(&P->L, "}")) { if (P->L.kind == K_EOF) syntax(P->j, &P->L, "« } » manquant"); push(P, b, statement(P)); }
    adv(P);
    return b;
}

static node *arrow(parser_t *P, node *f) {
    f->flags |= F_ARROW;
    expect(P, "=>");
    if (is_p(&P->L, "{")) f->a = block_body(P);
    else { f->a = assign(P); f->flags |= F_EXPRBODY; }
    return f;
}

static node *obj_literal(parser_t *P) {
    node *o = mk(P, N_OBJ);
    expect(P, "{");
    while (!is_p(&P->L, "}")) {
        node *pr = mk(P, N_ASSIGN);                          /* a = clé, b = valeur */
        if (accept(P, "...")) { pr->type = N_SPREAD; pr->a = assign(P); push(P, o, pr); if (!accept(P, ",")) break; continue; }
        int acces = 0, genre = 0;
        if (is_k(&P->L, "get") || is_k(&P->L, "set") || is_k(&P->L, "async")) {
            lex_t save = P->L; adv(P);
            if (P->L.kind == K_ID || P->L.kind == K_STR || P->L.kind == K_NUM || is_p(&P->L, "[") || is_p(&P->L, "*")) {
                if (is_k(&save, "get")) acces = F_GETTER; else if (is_k(&save, "set")) acces = F_SETTER; else genre |= F_ASYNC;
            } else P->L = save;
        }
        if (accept(P, "*")) genre |= F_GEN;
        node *key = mk(P, N_STR);
        if (accept(P, "[")) { key = expr(P); expect(P, "]"); pr->flags |= F_COMPUTED; }
        else if (P->L.kind == K_STR || P->L.kind == K_ID) { key->str = P->L.str; adv(P); }
        else if (P->L.kind == K_NUM) { char t[32]; num_to_str(P->L.num, t); key->str = cstr(P->j, t); adv(P); }
        else syntax(P->j, &P->L, "clé d'objet attendue");
        pr->a = key;
        if (accept(P, ":")) pr->b = assign(P);
        else if (is_p(&P->L, "(")) { node *f = mk(P, N_FUNC); f->str = key->str; f->flags |= genre; params(P, f); f->a = block_body(P); pr->b = f; pr->flags |= acces; }
        else { node *id = mk(P, N_ID); id->str = key->str; pr->b = id; if (accept(P, "=")) assign(P); }
        push(P, o, pr);
        if (!accept(P, ",")) break;
    }
    expect(P, "}");
    return o;
}

static node *primary(parser_t *P) {
    lex_t *L = &P->L;
    node *n;
    if (L->kind == K_NUM) { n = mk(P, N_NUM); n->num = L->num; adv(P); return n; }
    if (L->kind == K_STR) { n = mk(P, N_STR); n->str = L->str; adv(P); return n; }
    if (L->kind == K_TPL) return template_lit(P);
    if (is_p(L, "(")) {
        if (arrow_ahead(P)) { n = mk(P, N_FUNC); params(P, n); return arrow(P, n); }
        adv(P); n = expr(P); expect(P, ")"); return n;
    }
    if (is_p(L, "[")) {
        n = mk(P, N_ARR); adv(P);
        while (!is_p(L, "]")) {
            if (is_p(L, ",")) { adv(P); push(P, n, mk(P, S_EMPTY)); continue; }
            if (accept(P, "...")) { node *s = mk(P, N_SPREAD); s->a = assign(P); push(P, n, s); }
            else push(P, n, assign(P));
            if (!accept(P, ",")) break;
        }
        expect(P, "]");
        return n;
    }
    if (is_p(L, "{")) return obj_literal(P);
    if (is_p(L, "/") || is_p(L, "/=")) {                      /* expression régulière : on la reconnaît, sans l'exécuter */
        int p = L->start + 1; bool cls = false;
        while (p < L->len && (cls || L->src[p] != '/')) {
            if (L->src[p] == '\\') p++;
            else if (L->src[p] == '[') cls = true;
            else if (L->src[p] == ']') cls = false;
            else if (L->src[p] == '\n') syntax(P->j, L, "expression régulière non terminée");
            p++;
        }
        n = mk(P, N_REGEX);
        {
            int fin = p;
            p++;
            while (p < L->len && is_id((uint8_t)L->src[p])) p++;
            int no = p - fin - 1, nm = fin - L->start - 1;
            if (no > 8) no = 8;
            char *t = alloc(P->j, no + 1 + nm + 1);
            memcpy(t, L->src + fin + 1, no);
            t[no] = '/';
            memcpy(t + no + 1, L->src + L->start + 1, nm);
            n->str = mkstr(P->j, t, no + 1 + nm);
        }
        L->pos = p; adv(P);
        return n;
    }
    if (L->kind == K_ID) {
        if (is_k(L, "function") || (is_k(L, "async") && 0)) {
            adv(P);
            bool gen = accept(P, "*");
            n = mk(P, N_FUNC);
            if (gen) n->flags |= F_GEN;
            if (L->kind == K_ID) { n->str = ident(P); n->flags |= F_NOMMEE; }
            params(P, n); n->a = block_body(P);
            return n;
        }
        if (is_k(L, "async")) {
            lex_t save = *L; adv(P);
            if (is_k(L, "function") && !L->nl) { n = primary(P); n->flags |= F_ASYNC; return n; }
            if (L->kind == K_ID && !L->nl) { n = mk(P, N_FUNC); n->flags |= F_ASYNC; node *p = mk(P, N_ID); p->str = ident(P); push(P, n, p); return arrow(P, n); }
            if (is_p(L, "(") && arrow_ahead(P)) { n = mk(P, N_FUNC); n->flags |= F_ASYNC; params(P, n); return arrow(P, n); }
            *L = save;
        }
        if (is_k(L, "class")) return class_def(P);
        if (is_k(L, "this")) { adv(P); return mk(P, N_THIS); }
        if (is_k(L, "super")) { adv(P); return mk(P, N_SUPER); }
        if (is_k(L, "new")) {
            adv(P);
            if (accept(P, ".")) { ident(P); return mk(P, N_THIS); }    /* new.target */
            n = mk(P, N_NEW);
            node *callee = primary(P);
            while (is_p(L, ".") || is_p(L, "[")) {
                node *m = mk(P, N_MEMBER); m->a = callee;
                if (accept(P, ".")) { m->b = mk(P, N_STR); m->b->str = ident(P); }
                else { adv(P); m->b = expr(P); m->flags |= F_COMPUTED; expect(P, "]"); }
                callee = m;
            }
            n->a = callee;
            if (accept(P, "(")) {
                while (!is_p(L, ")")) {
                    if (accept(P, "...")) { node *s = mk(P, N_SPREAD); s->a = assign(P); push(P, n, s); } else push(P, n, assign(P));
                    if (!accept(P, ",")) break;
                }
                expect(P, ")");
            }
            return n;
        }
        n = mk(P, N_ID); n->str = L->str; adv(P);
        if (is_p(L, "=>") && !L->nl) { node *f = mk(P, N_FUNC); push(P, f, n); return arrow(P, f); }
        return n;
    }
    syntax(P->j, L, "expression attendue");
    return 0;
}

static node *postfix_chain(parser_t *P, node *n) {
    lex_t *L = &P->L;
    for (;;) {
        bool opt = false;
        if (is_p(L, "?.")) { adv(P); opt = true; }
        if (is_p(L, ".") || (opt && L->kind == K_ID)) {
            if (!opt) adv(P);
            node *m = mk(P, N_MEMBER); m->a = n;
            m->b = mk(P, N_STR); m->b->str = ident(P);
            if (opt) m->flags |= F_OPTIONAL;
            n = m;
        } else if (is_p(L, "[")) {
            adv(P);
            node *m = mk(P, N_MEMBER); m->a = n; m->b = expr(P); m->flags |= F_COMPUTED | (opt ? F_OPTIONAL : 0);
            expect(P, "]"); n = m;
        } else if (is_p(L, "(")) {
            adv(P);
            node *c = mk(P, N_CALL); c->a = n; if (opt) c->flags |= F_OPTIONAL;
            while (!is_p(L, ")")) {
                if (accept(P, "...")) { node *s = mk(P, N_SPREAD); s->a = assign(P); push(P, c, s); } else push(P, c, assign(P));
                if (!accept(P, ",")) break;
            }
            expect(P, ")"); n = c;
        } else if (L->kind == K_TPL) {                           /* gabarit étiqueté : appel simplifié */
            node *c = mk(P, N_TAG); c->a = n; c->b = template_lit(P); n = c;
        } else break;
    }
    if ((is_p(L, "++") || is_p(L, "--")) && !L->nl) {
        node *u = mk(P, N_UPDATE); strcpy(u->op, L->pun); u->a = n; adv(P); n = u;
    }
    return n;
}

static node *unary(parser_t *P) {
    lex_t *L = &P->L;
    bool sans_in = no_in_flag;
    no_in_flag = false;
    if (++P->depth > 150) syntax(P->j, L, "expression trop imbriquée");
    node *n;
    if (is_p(L, "!") || is_p(L, "-") || is_p(L, "+") || is_p(L, "~") || is_k(L, "typeof") || is_k(L, "void") || is_k(L, "delete") || is_k(L, "await")) {
        n = mk(P, N_UNARY);
        if (L->kind == K_ID) { memcpy(n->op, L->src + L->start, 1); n->op[0] = L->src[L->start] == 't' ? 'T' : L->src[L->start] == 'v' ? 'V' : L->src[L->start] == 'd' ? 'D' : 'A'; }
        else strcpy(n->op, L->pun);
        adv(P);
        n->a = unary(P);
    } else if (is_p(L, "++") || is_p(L, "--")) {
        n = mk(P, N_UPDATE); strcpy(n->op, L->pun); n->flags |= F_PREFIX; adv(P); n->a = unary(P);
    } else n = postfix_chain(P, primary(P));
    P->depth--;
    no_in_flag = sans_in;
    return n;
}

static int prec(lex_t *L, bool no_in) {
    if (L->kind == K_ID) { if (is_k(L, "instanceof")) return 7; if (is_k(L, "in") && !no_in) return 7; return -1; }
    if (L->kind != K_PUN) return -1;
    static const struct { const char *p; int pr; } t[] = {
        {"??",1},{"||",1},{"&&",2},{"|",3},{"^",4},{"&",5},{"==",6},{"!=",6},{"===",6},{"!==",6},
        {"<",7},{">",7},{"<=",7},{">=",7},{"<<",8},{">>",8},{">>>",8},{"+",9},{"-",9},{"*",10},{"/",10},{"%",10},{"**",11},{0,0} };
    for (int i = 0; t[i].p; i++) if (!strcmp(L->pun, t[i].p)) return t[i].pr;
    return -1;
}

static node *binary(parser_t *P, int minp) {
    node *l = unary(P);
    for (;;) {
        int p = prec(&P->L, no_in_flag);
        if (p < 0 || p < minp) break;
        node *n = mk(P, N_BIN);
        if (P->L.kind == K_ID) strcpy(n->op, is_k(&P->L, "in") ? "in" : "io");
        else strcpy(n->op, P->L.pun);
        if (!strcmp(n->op, "&&") || !strcmp(n->op, "||") || !strcmp(n->op, "??")) n->type = N_LOGIC;
        adv(P);
        n->a = l;
        n->b = binary(P, !strcmp(n->op, "**") ? p : p + 1);
        l = n;
    }
    return l;
}

static node *assign(parser_t *P) {
    lex_t *L = &P->L;
    if (is_k(L, "yield")) {
        adv(P);
        node *y = mk(P, N_YIELD);
        if (!L->nl && accept(P, "*")) y->flags |= F_PREFIX;
        if (!(is_p(L, ")") || is_p(L, "]") || is_p(L, "}") || is_p(L, ",") || is_p(L, ";") || is_p(L, ":") || L->kind == K_EOF || (L->nl && !(y->flags & F_PREFIX)))) y->a = assign(P);
        return y;
    }
    node *l = binary(P, 0);
    if (is_p(L, "?")) {
        adv(P);
        node *c = mk(P, N_COND); c->a = l;
        bool save = no_in_flag; no_in_flag = false;
        c->b = assign(P); expect(P, ":"); c->c = assign(P);
        no_in_flag = save;
        return c;
    }
    if (L->kind == K_PUN && L->pun[strlen(L->pun) - 1] == '=' && strcmp(L->pun, "==") && strcmp(L->pun, "===") &&
        strcmp(L->pun, "!=") && strcmp(L->pun, "!==") && strcmp(L->pun, "<=") && strcmp(L->pun, ">=")) {
        if ((l->type == N_ARR || l->type == N_OBJ) && is_p(L, "=")) l = to_pattern(P, l);
        else if (l->type != N_ID && l->type != N_MEMBER) syntax(P->j, L, "affectation invalide");
        node *n = mk(P, N_ASSIGN); strcpy(n->op, L->pun); adv(P);
        n->a = l; n->b = assign(P);
        return n;
    }
    return l;
}

static node *expr(parser_t *P) {
    node *e = assign(P);
    if (is_p(&P->L, ",")) {
        node *s = mk(P, N_SEQ); push(P, s, e);
        while (accept(P, ",")) push(P, s, assign(P));
        return s;
    }
    return e;
}

/* motif de déstructuration : nom, { a, b: c, d = 1, ...r } ou [x, , y = 2, ...r] */
static node *pattern(parser_t *P) {
    lex_t *L = &P->L;
    node *n;
    if (accept(P, "{")) {
        n = mk(P, N_OBJ);
        while (!is_p(L, "}")) {
            node *pr = mk(P, N_ASSIGN);
            if (accept(P, "...")) { pr->type = N_SPREAD; pr->a = pattern(P); push(P, n, pr); break; }
            node *key = mk(P, N_STR);
            if (accept(P, "[")) { key = expr(P); expect(P, "]"); pr->flags |= F_COMPUTED; }
            else if (L->kind == K_ID || L->kind == K_STR) { key->str = L->str; adv(P); }
            else if (L->kind == K_NUM) { char t[32]; num_to_str(L->num, t); key->str = cstr(P->j, t); adv(P); }
            else syntax(P->j, L, "nom attendu dans la déstructuration");
            pr->a = key;
            if (accept(P, ":")) pr->b = pattern(P);
            else { pr->b = mk(P, N_ID); pr->b->str = key->str; if (accept(P, "=")) pr->b->a = assign(P); }
            push(P, n, pr);
            if (!accept(P, ",")) break;
        }
        expect(P, "}");
    } else if (accept(P, "[")) {
        n = mk(P, N_ARR);
        while (!is_p(L, "]")) {
            if (is_p(L, ",")) { adv(P); push(P, n, mk(P, S_EMPTY)); continue; }
            if (accept(P, "...")) { node *sp = mk(P, N_SPREAD); sp->a = pattern(P); push(P, n, sp); break; }
            push(P, n, pattern(P));
            if (!accept(P, ",")) break;
        }
        expect(P, "]");
    } else { n = mk(P, N_ID); n->str = ident(P); }
    if (n->type != N_ID && is_p(L, "=")) { adv(P); n->c = assign(P); }     /* valeur par défaut d'un motif */
    else if (n->type == N_ID && !n->a && is_p(L, "=")) { adv(P); n->a = assign(P); }
    return n;
}

/* transforme une expression ([a, b] ou {x, y}) en motif, pour « [a, b] = [b, a] » */
static node *to_pattern(parser_t *P, node *e) {
    if (e->type == N_ARR) {
        for (int i = 0; i < e->n; i++) {
            node *x = e->list[i];
            if (x->type == N_SPREAD) x->a = to_pattern(P, x->a);
            else if (x->type != S_EMPTY) e->list[i] = to_pattern(P, x);
        }
        return e;
    }
    if (e->type == N_OBJ) {
        for (int i = 0; i < e->n; i++) {
            node *pr = e->list[i];
            if (pr->type == N_SPREAD) { pr->a = to_pattern(P, pr->a); continue; }
            pr->b = to_pattern(P, pr->b);
        }
        return e;
    }
    if (e->type == N_ASSIGN && !strcmp(e->op, "=")) {          /* cible = défaut */
        node *t = to_pattern(P, e->a);
        if (t->type == N_ID) t->a = e->b; else if (t->type == N_MEMBER) { node *w = mk(P, N_SEQ); (void)w; t->c = e->b; } else t->c = e->b;
        return t;
    }
    if (e->type == N_ID || e->type == N_MEMBER) return e;
    syntax(P->j, &P->L, "cible de déstructuration invalide");
    return e;
}

static node *var_decl(parser_t *P, bool konst) {
    node *v = mk(P, S_VAR); if (konst) v->flags |= F_CONST;
    do {
        node *d;
        if (is_p(&P->L, "{") || is_p(&P->L, "[")) {
            d = mk(P, N_ID);
            d->b = pattern(P);
            if (d->b->c) { d->a = d->b->c; d->b->c = 0; }
        } else {
            d = mk(P, N_ID); d->str = ident(P);
            if (accept(P, "=")) d->a = assign(P);
        }
        push(P, v, d);
    } while (accept(P, ","));
    return v;
}

static node *class_def(parser_t *P) {
    adv(P);                                                  /* class */
    node *c = mk(P, N_CLASS);
    if (P->L.kind == K_ID && !is_k(&P->L, "extends")) c->str = ident(P);
    if (is_k(&P->L, "extends")) { adv(P); c->a = postfix_chain(P, primary(P)); }
    expect(P, "{");
    while (!is_p(&P->L, "}")) {
        if (accept(P, ";")) continue;
        node *m = mk(P, N_ASSIGN);
        if (is_k(&P->L, "static")) { lex_t s = P->L; adv(P); if (is_p(&P->L, "(") || is_p(&P->L, "=")) P->L = s; else m->flags |= F_STATIC; }
        int genre = 0;
        if (is_k(&P->L, "get") || is_k(&P->L, "set") || is_k(&P->L, "async")) {
            lex_t s = P->L; bool g = is_k(&P->L, "get"), a = is_k(&P->L, "async"); adv(P);
            if (is_p(&P->L, "(") || is_p(&P->L, "=")) P->L = s; else if (a) genre |= F_ASYNC; else m->flags |= g ? F_GETTER : F_SETTER;
        }
        if (accept(P, "*")) genre |= F_GEN;
        node *key = mk(P, N_STR);
        if (accept(P, "[")) { key = expr(P); expect(P, "]"); m->flags |= F_COMPUTED; }
        else if (P->L.kind == K_ID || P->L.kind == K_STR) { key->str = P->L.str; adv(P); }
        else if (P->L.kind == K_NUM) { char t[32]; num_to_str(P->L.num, t); key->str = cstr(P->j, t); adv(P); }
        else syntax(P->j, &P->L, "membre de classe attendu");
        m->a = key;
        if (is_p(&P->L, "(")) { node *f = mk(P, N_FUNC); f->str = key->str; f->flags |= genre; params(P, f); f->a = block_body(P); m->b = f; }
        else { m->type = S_VAR; if (accept(P, "=")) m->b = assign(P); semi(P); }   /* champ */
        push(P, c, m);
    }
    expect(P, "}");
    return c;
}

static node *statement(parser_t *P) {
    lex_t *L = &P->L;
    node *n;
    if (is_p(L, "{")) return block_body(P);
    if (accept(P, ";")) return mk(P, S_EMPTY);
    if (L->kind == K_ID) {
        if (is_k(L, "var") || is_k(L, "let") || is_k(L, "const")) {
            bool k = is_k(L, "const");
            lex_t save = *L; adv(P);
            if (L->kind == K_ID || is_p(L, "{") || is_p(L, "[")) { bool v = is_k(&save, "var"); n = var_decl(P, k); if (v) n->flags |= F_VAR; semi(P); return n; }
            *L = save;
        }
        if (is_k(L, "function") || is_k(L, "async")) {
            lex_t save = *L;
            bool as = false;
            if (is_k(L, "async")) { adv(P); if (!is_k(L, "function") || L->nl) { *L = save; goto exprstmt; } as = true; }
            adv(P);
            bool gen = accept(P, "*");
            n = mk(P, S_FUNC);
            node *f = mk(P, N_FUNC); f->str = ident(P); f->flags |= (as ? F_ASYNC : 0) | (gen ? F_GEN : 0); params(P, f); f->a = block_body(P);
            n->a = f; n->str = f->str;
            return n;
        }
        if (is_k(L, "class")) { n = mk(P, S_CLASS); n->a = class_def(P); n->str = n->a->str; return n; }
        if (is_k(L, "if")) {
            adv(P); n = mk(P, S_IF); expect(P, "("); n->a = expr(P); expect(P, ")");
            n->b = statement(P);
            if (is_k(L, "else")) { adv(P); n->c = statement(P); }
            return n;
        }
        if (is_k(L, "while")) { adv(P); n = mk(P, S_WHILE); expect(P, "("); n->a = expr(P); expect(P, ")"); n->b = statement(P); return n; }
        if (is_k(L, "do")) {
            adv(P); n = mk(P, S_DO); n->b = statement(P);
            if (!is_k(L, "while")) syntax(P->j, L, "« while » attendu");
            adv(P);
            expect(P, "("); n->a = expr(P); expect(P, ")"); accept(P, ";"); return n;
        }
        if (is_k(L, "for")) {
            adv(P); if (is_k(L, "await")) adv(P);
            expect(P, "(");
            node *init = 0;
            if (!is_p(L, ";")) {
                no_in_flag = true;
                if (is_k(L, "var") || is_k(L, "let") || is_k(L, "const")) { bool k = is_k(L, "const"), v = is_k(L, "var"); adv(P); init = var_decl(P, k); if (v) init->flags |= F_VAR; }
                else init = expr(P);
                no_in_flag = false;
                if (is_k(L, "of") || is_k(L, "in")) {
                    n = mk(P, is_k(L, "of") ? S_FOROF : S_FORIN); adv(P);
                    n->a = init; n->b = expr(P); expect(P, ")"); n->c = statement(P);
                    return n;
                }
            }
            n = mk(P, S_FOR); n->a = init;
            expect(P, ";"); if (!is_p(L, ";")) n->b = expr(P);
            expect(P, ";"); if (!is_p(L, ")")) n->c = expr(P);
            expect(P, ")"); n->d = statement(P);
            return n;
        }
        if (is_k(L, "return")) {
            adv(P); n = mk(P, S_RETURN);
            if (!is_p(L, ";") && !is_p(L, "}") && L->kind != K_EOF && !L->nl) n->a = expr(P);
            semi(P); return n;
        }
        if (is_k(L, "break") || is_k(L, "continue")) {
            n = mk(P, is_k(L, "break") ? S_BREAK : S_CONTINUE); adv(P);
            if (L->kind == K_ID && !L->nl) n->str = ident(P);
            semi(P); return n;
        }
        if (is_k(L, "throw")) { adv(P); n = mk(P, S_THROW); n->a = expr(P); semi(P); return n; }
        if (is_k(L, "try")) {
            adv(P); n = mk(P, S_TRY); n->a = block_body(P);
            if (is_k(L, "catch")) {
                adv(P);
                if (accept(P, "(")) { n->str = ident(P); expect(P, ")"); }
                n->b = block_body(P);
            }
            if (is_k(L, "finally")) { adv(P); n->c = block_body(P); }
            return n;
        }
        if (is_k(L, "switch")) {
            adv(P); n = mk(P, S_SWITCH); expect(P, "("); n->a = expr(P); expect(P, ")"); expect(P, "{");
            while (!is_p(L, "}")) {
                node *c = mk(P, S_BLOCK);
                if (is_k(L, "case")) { adv(P); c->a = expr(P); } else if (is_k(L, "default")) { adv(P); c->flags |= F_PREFIX; }
                else syntax(P->j, L, "« case » attendu");
                expect(P, ":");
                while (!is_p(L, "}") && !is_k(L, "case") && !is_k(L, "default")) push(P, c, statement(P));
                push(P, n, c);
            }
            adv(P); return n;
        }
        /* étiquette « nom: » */
        {
            lex_t save = *L;
            jstr *etiquette = L->str;
            adv(P);
            if (is_p(L, ":")) {
                adv(P);
                n = mk(P, S_LABEL); n->str = etiquette; n->a = statement(P);
                int t = n->a->type;
                if (t == S_FOR || t == S_FORIN || t == S_FOROF || t == S_WHILE || t == S_DO) n->a->str = etiquette;
                return n;
            }
            *L = save;
        }
    }
exprstmt:
    n = mk(P, S_EXPR); n->a = expr(P); semi(P);
    return n;
}

/* ================================================================ 4. interpréteur */
static void fatal(js_t *j, const char *msg) {
    if (msg) snprintf(j->err, sizeof j->err, "%s", msg);
    if (j->jmp_ok) __builtin_longjmp(j->jmp, 1);
}

static val eval(js_t *j, node *n, env *e);
static val call(js_t *j, val f, val self, val *args, int argc);
static jstr *to_str(js_t *j, val v);
static val get(js_t *j, val o, jstr *k);
static void throw_val(js_t *j, val v);
#ifndef PILE_CORO
#define PILE_CORO (160 * 1024)
#endif
typedef struct coro coro_t;
struct coro {
    void *sp, *retour; uint8_t *pile;
    void **catch_jmp; int depth;
    int etat;                                   /* 0 pas commencée, 1 suspendue, 2 en marche, 3 finie */
    bool asynchrone, envoi_erreur, sortie_erreur;
    val envoi, sortie, ok, ko;
    node *corps; env *env;
};
static bool est_fonction(jobj *o) { return o->kind == O_FUNC || o->kind == O_NATIVE; }
static bool appelable(val v) { return v.t == T_OBJ && est_fonction(v.o); }
static val call(js_t *j, val f, val self, val *args, int argc);
static val get(js_t *j, val o, jstr *k);
static bool est_symbole(jstr *s) { return s->len >= 2 && s->d[0] == 1 && s->d[1] == '@'; }
static jobj *keys_arr(js_t *j, val o, int mode);
static var_t *lookup(env *e, jstr *k);
static void declare(js_t *j, env *e, jstr *k, val v, bool konst);
static val new_regex(js_t *j, jstr *source, jstr *options);
static val evaluer_texte(js_t *j, jstr *src, env *e);
static val g_eval(js_t *j, val self, val *a, int n, jobj *fn);
static val g_Function(js_t *j, val self, val *a, int n, jobj *fn);
static void bind_pattern(js_t *j, node *pt, env *e, val v, bool decl, bool konst);
static void assign_to(js_t *j, node *t, env *e, val v);

static void throw_err(js_t *j, const char *type, const char *msg) {
    jobj *proto = j->obj_proto;
    var_t *ctor = j->global ? lookup(j->global, cstr(j, type)) : 0;
    if (ctor && ctor->v.t == T_OBJ) { prop_t *pp = own(ctor->v.o, cstr(j, "prototype")); if (pp && pp->v.t == T_OBJ) proto = pp->v.o; }
#ifdef JS_TEST
    montrer_ou(msg);
#endif
    jobj *o = mkobj(j, proto);
    setc(j, o, "message", strv(cstr(j, msg)));
    if (proto == j->obj_proto) setc(j, o, "name", strv(cstr(j, type)));
    char pile[260];
    snprintf(pile, sizeof pile, "%s: %s", type, msg);
    setc(j, o, "stack", strv(cstr(j, pile)));
    throw_val(j, objv(o));
}

static void throw_val(js_t *j, val v) {
    j->thrown = v;
    if (j->catch_jmp) __builtin_longjmp(j->catch_jmp, 1);
    /* exception non rattrapée */
    if (v.t == T_OBJ) {
        val n = get(j, v, cstr(j, "name")), m = get(j, v, cstr(j, "message"));
        if (m.t != T_UNDEF) { snprintf(j->err, sizeof j->err, "%s : %s", n.t == T_STR ? n.s->d : "Erreur", to_str(j, m)->d); fatal(j, 0); }
    }
    snprintf(j->err, sizeof j->err, "Exception : %s", to_str(j, v)->d);
    fatal(j, 0);
}

static bool truthy(val v) {
    switch (v.t) {
    case T_UNDEF: case T_NULL: return false;
    case T_BOOL: return v.b;
    case T_NUM: return v.n == v.n && v.n != 0;
    case T_STR: return v.s->len > 0;
    }
    return true;
}

static double to_num(js_t *j, val v) {
    switch (v.t) {
    case T_UNDEF: return 0.0 / 0.0;
    case T_NULL: return 0;
    case T_BOOL: return v.b;
    case T_NUM: return v.n;
    case T_STR: return str_to_num(v.s->d, v.s->len, true);
    }
    if (v.o->kind == O_ARR) { if (!v.o->len) return 0; if (v.o->len == 1) return to_num(j, v.o->items[0]); return 0.0 / 0.0; }
    if (v.o->kind == O_OBJ) {
        val vo = get(j, v, cstr(j, "valueOf"));
        if (appelable(vo) && vo.o->kind == O_FUNC) { val r = call(j, vo, v, 0, 0); if (r.t != T_OBJ) return to_num(j, r); }
    }
    return 0.0 / 0.0;
}

static int32_t to_i32(double d) {
    if (d != d || d == 1.0 / 0.0 || d == -1.0 / 0.0) return 0;
    long double m = d < 0 ? -floor_d(-d) : floor_d(d);
    long double t = 4294967296.0L;
    long double r = m - t * (long double)(long long)(m / t);
    if (r < 0) r += t;
    return (int32_t)(uint32_t)(unsigned long long)r;
}

static jstr *arr_join(js_t *j, jobj *a, jstr *sep);

static jstr *to_str(js_t *j, val v) {
    char t[40];
    switch (v.t) {
    case T_UNDEF: return cstr(j, "undefined");
    case T_NULL: return cstr(j, "null");
    case T_BOOL: return cstr(j, v.b ? "true" : "false");
    case T_NUM: num_to_str(v.n, t); return cstr(j, t);
    case T_STR: return v.s;
    }
    if (v.o->kind == O_ARR) return arr_join(j, v.o, cstr(j, ","));
    if (est_fonction(v.o)) return cstr(j, "function () { [code] }");
    val ts = get(j, v, cstr(j, "toString"));
    if (ts.t == T_OBJ && ts.o->kind != O_NATIVE) { val r = call(j, ts, v, 0, 0); if (r.t != T_OBJ) return to_str(j, r); }
    val m = get(j, v, cstr(j, "message"));
    if (m.t == T_STR) { val n = get(j, v, cstr(j, "name")); char b[300]; snprintf(b, sizeof b, "%s: %s", n.t == T_STR ? n.s->d : "Error", m.s->d); return cstr(j, b); }
    return cstr(j, "[object Object]");
}

static jstr *concat(js_t *j, jstr *a, jstr *b) {
    jstr *r = alloc(j, sizeof(jstr) + a->len + b->len + 1);
    r->len = a->len + b->len;
    memcpy(r->d, a->d, a->len); memcpy(r->d + a->len, b->d, b->len); r->d[r->len] = 0;
    return r;
}

/* longueur et indexation en points de code (UTF-8) */
static int ulen(jstr *s) { int n = 0; for (int i = 0; i < s->len; i++) if (((uint8_t)s->d[i] & 0xC0) != 0x80) n++; return n; }
static int uoff(jstr *s, int idx) {
    int n = 0;
    for (int i = 0; i < s->len; i++) if (((uint8_t)s->d[i] & 0xC0) != 0x80) { if (n == idx) return i; n++; }
    return s->len;
}
static jstr *usub(js_t *j, jstr *s, int a, int b) { int x = uoff(s, a), y = uoff(s, b); return mkstr(j, s->d + x, y > x ? y - x : 0); }

static bool index_of(jstr *k, int *idx) {
    if (!k->len || k->len > 9) return false;
    int v = 0;
    for (int i = 0; i < k->len; i++) { if (k->d[i] < '0' || k->d[i] > '9') return false; v = v * 10 + k->d[i] - '0'; }
    if (k->len > 1 && k->d[0] == '0') return false;
    *idx = v; return true;
}

static jobj *fn_proto_obj(js_t *j, jobj *f);
static bool el_get(js_t *j, val o, jstr *k, val *out);
static bool el_put(js_t *j, val o, jstr *k, val v);

static val get(js_t *j, val o, jstr *k) {
    jobj *p;
    if (o.t == T_OBJ && o.o == j->window && j->window) {
        var_t *g = lookup(j->global, k);
        if (g) return g->v;
    }
    if (o.t == T_STR) {
        int idx;
        if (est_symbole(o.s) && streq(k, "description")) {
            int f = 2; while (f < o.s->len && o.s->d[f] != 1) f++;
            return strv(mkstr(j, o.s->d + 2, f - 2));
        }
        if (streq(k, "length")) return num(ulen(o.s));
        if (index_of(k, &idx)) return idx < ulen(o.s) ? strv(usub(j, o.s, idx, idx + 1)) : UNDEF;
        p = j->str_proto;
    } else if (o.t == T_NUM || o.t == T_BOOL) p = j->num_proto;
    else if (o.t != T_OBJ) {
        char m[160]; snprintf(m, sizeof m, "impossible de lire « %s » de %s", k->d, o.t == T_NULL ? "null" : "undefined");
        throw_err(j, "TypeError", m);
        return UNDEF;
    } else {
        p = o.o;
        if (p->kind == O_PROXY) {
            val cible = p->data[0], piege = get(j, p->data[1], cstr(j, "get"));
            if (appelable(piege)) { val a[3] = { cible, strv(k), o }; return call(j, piege, p->data[1], a, 3); }
            return get(j, cible, k);
        }
        val ev; if (p->np && p->props[0].k->d[0] == 1 && el_get(j, o, k, &ev)) return ev;
        if (p->kind == O_ARR) {
            int idx;
            if (streq(k, "length")) return num(p->len);
            if (index_of(k, &idx)) return idx < p->len ? p->items[idx] : UNDEF;
        }
        if ((p->kind == O_FUNC) && streq(k, "prototype")) return objv(fn_proto_obj(j, p));
        if (p->kind == O_FUNC && streq(k, "length") && !own(p, k)) {
            node *f = p->fn; int n = 0;
            while (n < f->n && !(f->list[n]->flags & F_PREFIX) && !f->list[n]->a) n++;
            return num(n);
        }
    }
    for (int guard = 0; p && guard < 64; p = p->proto, guard++) {
        prop_t *pr = own(p, k);
        if (pr) {
            if (pr->v.t == T_OBJ && pr->v.o->kind == O_ACC) return appelable(pr->v.o->data[0]) ? call(j, pr->v.o->data[0], o, 0, 0) : UNDEF;
            return pr->v;
        }
    }
    return UNDEF;
}

static void put(js_t *j, val o, jstr *k, val v) {
    if (o.t != T_OBJ) {
        if (o.t == T_UNDEF || o.t == T_NULL) { char m[160]; snprintf(m, sizeof m, "impossible d'écrire « %s » dans %s", k->d, o.t == T_NULL ? "null" : "undefined"); throw_err(j, "TypeError", m); }
        return;
    }
    jobj *a = o.o;
    int idx;
    if (a == j->window && j->window) {
        var_t *g = lookup(j->global, k);
        if (g) { if (!g->konst) g->v = v; }
        else declare(j, j->global, k, v, false);
        return;
    }
    if (a->np && a->props[0].k->d[0] == 1 && el_put(j, o, k, v)) return;
    if (a->kind == O_PROXY) {
        val cible = a->data[0], piege = get(j, a->data[1], cstr(j, "set"));
        if (appelable(piege)) { val x[4] = { cible, strv(k), v, o }; call(j, piege, a->data[1], x, 4); }
        else put(j, cible, k, v);
        return;
    }
    if (a->kind != O_ARR) {                                  /* un setter, ici ou plus haut dans les prototypes ? */
        prop_t *p = own(a, k);
        int garde = 0;
        for (jobj *q = a->proto; !p && q && garde < 64; q = q->proto, garde++) p = own(q, k);
        if (p && p->v.t == T_OBJ && p->v.o->kind == O_ACC) {
            val s = p->v.o->data[1];
            if (appelable(s)) call(j, s, o, &v, 1);
            return;
        }
    }
    if (a->kind == O_ARR) {
        if (streq(k, "length")) { int n = (int)to_num(j, v); if (n < 0) n = 0; while (a->len < n) arr_push(j, a, UNDEF); a->len = n; return; }
        if (index_of(k, &idx)) {
            if (idx > 10000000) throw_err(j, "RangeError", "indice de tableau trop grand");
            while (a->len <= idx) arr_push(j, a, UNDEF);
            a->items[idx] = v; return;
        }
    }
    setprop(j, a, k, v);
}

static jobj *fn_proto_obj(js_t *j, jobj *f) {
    prop_t *p = own(f, cstr(j, "prototype"));
    if (p && p->v.t == T_OBJ) return p->v.o;
    jobj *pr = mkobj(j, j->obj_proto);
    setc(j, pr, "constructor", objv(f));
    setc(j, f, "prototype", objv(pr));
    return pr;
}

/* ---------------- variables ---------------- */
static env *mkenv(js_t *j, env *up, bool func) { env *e = alloc(j, sizeof *e); e->up = up; e->func = func; return e; }
static var_t *lookup(env *e, jstr *k) {
    for (; e; e = e->up) for (int i = 0; i < e->n; i++) if (jeq(e->v[i].k, k)) return &e->v[i];
    return 0;
}
static void declare(js_t *j, env *e, jstr *k, val v, bool konst) {
    for (int i = 0; i < e->n; i++) if (jeq(e->v[i].k, k)) { e->v[i].v = v; e->v[i].konst = konst; return; }
    if (e->n == e->c) {
        int nc = e->c ? e->c * 2 : 4;
        var_t *nv = alloc(j, nc * sizeof(var_t));
        if (e->v) memcpy(nv, e->v, e->n * sizeof(var_t));
        e->v = nv; e->c = nc;
    }
    e->v[e->n].k = k; e->v[e->n].v = v; e->v[e->n].konst = konst; e->n++;
}
static env *func_env(env *e) { while (e->up && !e->func) e = e->up; return e; }

static val this_of(env *e) { for (; e; e = e->up) if (e->has_self) return e->self; return UNDEF; }

/* ---------------- fonctions ---------------- */
static val make_func(js_t *j, node *f, env *e) {
    jobj *o = mkobj(j, j->fun_proto);
    o->kind = O_FUNC; o->fn = f; o->clo = e;
    if (f->flags & F_NOMMEE) { o->clo = mkenv(j, e, false); declare(j, o->clo, f->str, objv(o), false); }
    if (f->str) setc(j, o, "name", strv(f->str));
    return objv(o);
}

enum { C_NORMAL, C_RETURN, C_BREAK, C_CONTINUE };
static int exec(js_t *j, node *n, env *e, val *ret);
static void hoist(js_t *j, node *b, env *e);

/* Une fonction « suspendable » a sa propre pile : yield et await la quittent au milieu, on y revient ensuite. */
static js_t *coro_js;                           /* le moteur qui lance une fonction neuve */

static val executer_corps(js_t *j, node *f, env *e) {
    val r = UNDEF;
    if (f->flags & F_EXPRBODY) return eval(j, f->a, e);
    hoist(j, f->a, e);
    return exec(j, f->a, e, &r) == C_RETURN ? r : UNDEF;
}
static void __attribute__((used)) coro_entree(void) {
    js_t *volatile vj = coro_js;                 /* relus en mémoire : un saut ne garde pas les registres */
    coro_t *volatile vc = vj->coro;
    js_t *j = vj;
    coro_t *c = vc;
    void *jb[5];
    j->catch_jmp = jb;
    if (__builtin_setjmp(jb) == 0) { val r = executer_corps(j, c->corps, c->env); c->sortie = r; c->sortie_erreur = false; }
    else { j = vj; c = vc; c->sortie = j->thrown; c->sortie_erreur = true; }
    c = vc; c->etat = 3;
    for (;;) js_bascule(&c->sp, c->retour);
}
static coro_t *coro_creer(js_t *j, node *f, env *e) {
    coro_t *c = alloc(j, sizeof *c);
    c->corps = f; c->env = e; c->depth = 1;
    return c;
}
/* fait avancer la fonction jusqu'à son prochain arrêt (ou sa fin) */
static void coro_reprendre(js_t *j, coro_t *c, val envoi, bool erreur) {
    if (c->etat == 3) return;
    if (c->etat == 2) throw_err(j, "TypeError", "ce générateur est déjà en cours d'exécution");
    c->envoi = envoi; c->envoi_erreur = erreur;
    coro_t *avant = j->coro;
    void **cj = j->catch_jmp;
    int d = j->depth;
    if (c->etat == 0) {
        if (j->piles) { c->pile = j->piles; j->piles = *(void **)c->pile; }
        else c->pile = alloc(j, PILE_CORO);
        c->sp = js_pile_neuve(c->pile, PILE_CORO, coro_entree);
        coro_js = j;
    } else j->catch_jmp = c->catch_jmp;
    j->coro = c; c->etat = 2; j->depth = c->depth;
    js_bascule(&c->retour, c->sp);
    j->coro = avant; j->catch_jmp = cj; j->depth = d;
    if (c->etat == 3 && c->pile) { *(void **)c->pile = j->piles; j->piles = c->pile; c->pile = 0; }
}
/* depuis l'intérieur : rend la main avec une valeur, et reçoit celle de la reprise */
static val coro_ceder(js_t *j, val v) {
    coro_t *c = j->coro;
    c->sortie = v; c->sortie_erreur = false; c->etat = 1;
    c->catch_jmp = j->catch_jmp; c->depth = j->depth;
    js_bascule(&c->sp, c->retour);
    if (c->envoi_erreur) throw_val(j, c->envoi);
    return c->envoi;
}

static val resultat_iter(js_t *j, val v, bool fini) {
    jobj *r = mkobj(j, j->obj_proto);
    setc(j, r, "value", v); setc(j, r, "done", boolv(fini));
    return objv(r);
}
static val gen_methode(js_t *j, val self, val *a, int n, jobj *fn) {
    int op = (int)fn->data[0].n;
    if (self.t != T_OBJ || self.o->proto != j->gen_proto) throw_err(j, "TypeError", "ce n'est pas un générateur");
    coro_t *c = (coro_t *)self.o->clo;
    val x = n ? a[0] : UNDEF;
    if (op == 1) { c->etat = 3; return resultat_iter(j, x, true); }                       /* return */
    if (op == 2 && (c->etat == 0 || c->etat == 3)) { c->etat = 3; throw_val(j, x); }        /* throw */
    if (c->etat == 3) return resultat_iter(j, UNDEF, true);
    coro_reprendre(j, c, x, op == 2);
    if (c->etat != 3) return resultat_iter(j, c->sortie, false);
    if (c->sortie_erreur) throw_val(j, c->sortie);
    return resultat_iter(j, c->sortie, true);
}

static void async_avancer(js_t *j, coro_t *c, val envoi, bool erreur);
static val async_reprise(js_t *j, val self, val *a, int n, jobj *fn) {
    (void)self;
    async_avancer(j, (coro_t *)fn->clo, n ? a[0] : UNDEF, fn->data[0].n != 0);
    return UNDEF;
}
/* reprend une fonction async ; à l'arrêt suivant, attend la promesse visée ; à la fin, tient la sienne */
static void async_avancer(js_t *j, coro_t *c, val envoi, bool erreur) {
    coro_reprendre(j, c, envoi, erreur);
    if (c->etat == 3) {
        val f = c->sortie_erreur ? c->ko : c->ok;
        if (appelable(f)) call(j, f, UNDEF, &c->sortie, 1);
        return;
    }
    val suite[2];
    for (int i = 0; i < 2; i++) {
        jobj *fo = mknative(j, async_reprise);
        fo->clo = (env *)c; fo->data[0] = num(i);
        suite[i] = objv(fo);
    }
    val alors = get(j, c->sortie, cstr(j, "then"));
    if (appelable(alors)) call(j, alors, c->sortie, suite, 2);
}

/* « await v » */
static val attendre(js_t *j, val v) {
    if (v.t != T_OBJ) return v;
    val alors = get(j, v, cstr(j, "then"));
    if (!appelable(alors)) return v;
    if (j->coro && j->coro->asynchrone) return coro_ceder(j, v);
    prop_t *etat = own(v.o, cstr(j, "_e"));                  /* hors d'une fonction async : seulement si déjà tenue */
    if (etat && etat->v.t == T_NUM && etat->v.n != 0) {
        val r = get(j, v, cstr(j, "_v"));
        if (etat->v.n == 2) throw_val(j, r);
        return r;
    }
    return v;
}

/* cherche dans un corps : « arguments » (des_args) ou la création d'une fonction (fermetures) */
static bool chercher_noeud(node *n, bool des_args, int prof) {
    if (!n) return false;
    if (prof > 200) return true;
    if (des_args) {
        if (n->type == N_ID && n->str && streq(n->str, "arguments")) return true;
        if (n->type == N_ID && n->str && streq(n->str, "eval")) return true;
        if (n->type == N_FUNC && !(n->flags & F_ARROW)) return false;       /* elle a les siens */
    } else if (n->type == N_FUNC || n->type == S_FUNC || n->type == N_CLASS || n->type == S_CLASS || n->type == N_YIELD ||
               (n->type == N_ID && n->str && streq(n->str, "eval"))) return true;
    if (chercher_noeud(n->a, des_args, prof + 1) || chercher_noeud(n->b, des_args, prof + 1) ||
        chercher_noeud(n->c, des_args, prof + 1) || chercher_noeud(n->d, des_args, prof + 1)) return true;
    for (int i = 0; i < n->n; i++) if (chercher_noeud(n->list[i], des_args, prof + 1)) return true;
    return false;
}
static bool contient(node *n, bool des_args) {             /* réponse gardée sur le noeud */
    if (!(n->flags & F_VU)) {
        bool r = des_args ? chercher_noeud(n->a, true, 0) : chercher_noeud(n, false, 1);
        if (des_args) for (int i = 0; i < n->n && !r; i++) r = chercher_noeud(n->list[i], true, 1);
        n->flags |= F_VU | (r ? F_OUI : 0);
    }
    return n->flags & F_OUI;
}

static val call_func(js_t *j, jobj *fo, val self, val *args, int argc, jobj *newtarget) {
    node *f = fo->fn;
    if (++j->depth > 70) { j->depth = 0; throw_err(j, "RangeError", "trop d'appels imbriqués (récursion)"); }
    char repere;
    if (j->coro && (uintptr_t)&repere - (uintptr_t)j->coro->pile < 24 * 1024) throw_err(j, "RangeError", "trop d'appels imbriqués (pile)");
    env *e = mkenv(j, fo->clo, true);
    e->fnobj = fo;
    if (!(f->flags & F_ARROW)) { e->has_self = true; e->self = self; }
    for (int i = 0; i < f->n; i++) {
        node *p = f->list[i];
        val v;
        if (p->flags & F_PREFIX) {
            jobj *rest = mkarr(j);
            for (int k = i; k < argc; k++) arr_push(j, rest, args[k]);
            v = objv(rest);
        } else {
            v = i < argc ? args[i] : UNDEF;
            if (v.t == T_UNDEF && p->a) v = eval(j, p->a, e);
        }
        if (p->b) bind_pattern(j, p->b, e, v, true, false);
        else declare(j, e, p->str, v, false);
    }
    if (!(f->flags & F_ARROW) && contient(f, true)) {         /* la liste n'est faite que si elle sert */
        jobj *argo = mkarr(j);
        for (int i = 0; i < argc; i++) arr_push(j, argo, args[i]);
        declare(j, e, cstr(j, "arguments"), objv(argo), false);
    }
    (void)newtarget;
    val r = UNDEF;
    if (f->flags & F_ASYNC) {                                 /* rend tout de suite une promesse */
        coro_t *c = coro_creer(j, f, e);
        c->asynchrone = true;
        var_t *d = lookup(j->global, cstr(j, "__differee"));
        if (d) {
            val t = call(j, d->v, UNDEF, 0, 0);
            if (t.t == T_OBJ && t.o->len == 3) { r = t.o->items[0]; c->ok = t.o->items[1]; c->ko = t.o->items[2]; }
        }
        async_avancer(j, c, UNDEF, false);
    } else if (f->flags & F_GEN) {
        jobj *g = mkobj(j, j->gen_proto);
        g->clo = (env *)coro_creer(j, f, e);
        r = objv(g);
    } else r = executer_corps(j, f, e);
    j->depth--;
    return r;
}

static val call(js_t *j, val f, val self, val *args, int argc) {
    if (f.t != T_OBJ || (f.o->kind != O_FUNC && f.o->kind != O_NATIVE)) throw_err(j, "TypeError", "ce n'est pas une fonction");
    if (f.o->kind == O_NATIVE) return f.o->native(j, self, args, argc, f.o);
    return call_func(j, f.o, self, args, argc, 0);
}

static val construct(js_t *j, val f, val *args, int argc) {
    if (f.t != T_OBJ || (f.o->kind != O_FUNC && f.o->kind != O_NATIVE)) throw_err(j, "TypeError", "ce n'est pas un constructeur");
    if (f.o->kind == O_NATIVE) {
        val r = f.o->native(j, UNDEF, args, argc, f.o);
        if (r.t == T_OBJ) return r;
        jobj *o = mkobj(j, j->obj_proto); setc(j, o, "value", r); return objv(o);
    }
    jobj *o = mkobj(j, fn_proto_obj(j, f.o));
    /* champs de classe */
    for (jobj *c = f.o; c; c = c->home) {
        prop_t *fp = own(c, cstr(j, "\001" "fields"));
        if (fp && fp->v.t == T_OBJ) {
            node *cls = (node *)fp->v.o->fn;
            for (int i = 0; i < cls->n; i++) {
                node *m = cls->list[i];
                if (m->type == S_VAR && !(m->flags & F_STATIC)) {
                    env *fe = mkenv(j, c->clo, true); fe->has_self = true; fe->self = objv(o);
                    put(j, objv(o), m->a->str ? m->a->str : to_str(j, eval(j, m->a, c->clo)), m->b ? eval(j, m->b, fe) : UNDEF);
                }
            }
        }
    }
    val r = call_func(j, f.o, objv(o), args, argc, f.o);
    return r.t == T_OBJ ? r : objv(o);
}

/* ---------------- opérateurs ---------------- */
static val to_prim(js_t *j, val v) {
    if (v.t != T_OBJ) return v;
    if (v.o->kind == O_OBJ && !own(v.o, cstr(j, "_t"))) {           /* valueOf d'abord, sauf pour les dates */
        val vo = get(j, v, cstr(j, "valueOf"));
        if (appelable(vo) && vo.o->kind == O_FUNC) { val r = call(j, vo, v, 0, 0); if (r.t != T_OBJ) return r; }
    }
    return strv(to_str(j, v));
}

static bool strict_eq(val a, val b) {
    if (a.t != b.t) return false;
    switch (a.t) {
    case T_UNDEF: case T_NULL: return true;
    case T_BOOL: return a.b == b.b;
    case T_NUM: return a.n == b.n;
    case T_STR: return jeq(a.s, b.s);
    }
    return a.o == b.o;
}

static bool loose_eq(js_t *j, val a, val b) {
    if (a.t == b.t) return strict_eq(a, b);
    if ((a.t == T_UNDEF || a.t == T_NULL) && (b.t == T_UNDEF || b.t == T_NULL)) return true;
    if (a.t == T_UNDEF || a.t == T_NULL || b.t == T_UNDEF || b.t == T_NULL) return false;
    if (a.t == T_OBJ) a = to_prim(j, a);
    if (b.t == T_OBJ) b = to_prim(j, b);
    if (a.t == T_STR && b.t == T_STR) return jeq(a.s, b.s);
    return to_num(j, a) == to_num(j, b);
}

static int cmp_str(jstr *a, jstr *b) { int n = a->len < b->len ? a->len : b->len; int c = memcmp(a->d, b->d, n); return c ? c : a->len - b->len; }

static double fmod_d(double a, double b) {
    if (b == 0 || a != a || b != b) return 0.0 / 0.0;
    long double q = (long double)a / b;
    long double t = q < 0 ? -(long double)floor_d(-(double)q) : (long double)floor_d((double)q);
    return (double)(a - t * b);
}

static double pow_d(double x, double y);

static val binop(js_t *j, const char *op, val a, val b) {
    if (op[0] == '+' && !op[1]) {
        a = to_prim(j, a); b = to_prim(j, b);
        if (a.t == T_STR || b.t == T_STR) return strv(concat(j, to_str(j, a), to_str(j, b)));
        return num(to_num(j, a) + to_num(j, b));
    }
    if (!strcmp(op, "===")) return boolv(strict_eq(a, b));
    if (!strcmp(op, "!==")) return boolv(!strict_eq(a, b));
    if (!strcmp(op, "==")) return boolv(loose_eq(j, a, b));
    if (!strcmp(op, "!=")) return boolv(!loose_eq(j, a, b));
    if (op[0] == '<' || op[0] == '>') {
        if (op[1] != '<' && op[1] != '>') {
            val pa = to_prim(j, a), pb = to_prim(j, b);
            int c; bool nan = false;
            if (pa.t == T_STR && pb.t == T_STR) c = cmp_str(pa.s, pb.s);
            else { double x = to_num(j, pa), y = to_num(j, pb); if (x != x || y != y) nan = true; c = x < y ? -1 : x > y ? 1 : 0; }
            if (nan) return boolv(false);
            if (!strcmp(op, "<")) return boolv(c < 0);
            if (!strcmp(op, ">")) return boolv(c > 0);
            if (!strcmp(op, "<=")) return boolv(c <= 0);
            return boolv(c >= 0);
        }
    }
    if (!strcmp(op, "in")) {
        if (b.t != T_OBJ) throw_err(j, "TypeError", "« in » demande un objet");
        jstr *k = to_str(j, a);
        if (b.o->kind == O_PROXY) {
            val piege = get(j, b.o->data[1], cstr(j, "has"));
            if (appelable(piege)) { val x[2] = { b.o->data[0], strv(k) }; return boolv(truthy(call(j, piege, b.o->data[1], x, 2))); }
            return binop(j, op, a, b.o->data[0]);
        }
        if (b.o->kind == O_ARR) { int idx; if (index_of(k, &idx)) return boolv(idx < b.o->len); if (streq(k, "length")) return boolv(true); }
        for (jobj *p = b.o; p; p = p->proto) if (own(p, k)) return boolv(true);
        return boolv(false);
    }
    if (!strcmp(op, "io")) {                                 /* instanceof */
        if (a.t != T_OBJ || b.t != T_OBJ) return boolv(false);
        val pr = get(j, b, cstr(j, "prototype"));
        if (pr.t != T_OBJ) return boolv(false);
        for (jobj *p = a.o->proto; p; p = p->proto) if (p == pr.o) return boolv(true);
        return boolv(false);
    }
    double x = to_num(j, a), y = to_num(j, b);
    if (!strcmp(op, "-")) return num(x - y);
    if (!strcmp(op, "*")) return num(x * y);
    if (!strcmp(op, "/")) return num(x / y);
    if (!strcmp(op, "%")) return num(fmod_d(x, y));
    if (!strcmp(op, "**")) return num(pow_d(x, y));
    int32_t ix = to_i32(x), iy = to_i32(y);
    if (!strcmp(op, "&")) return num(ix & iy);
    if (!strcmp(op, "|")) return num(ix | iy);
    if (!strcmp(op, "^")) return num(ix ^ iy);
    if (!strcmp(op, "<<")) return num((int32_t)((uint32_t)ix << (iy & 31)));
    if (!strcmp(op, ">>")) return num(ix >> (iy & 31));
    if (!strcmp(op, ">>>")) return num((uint32_t)ix >> (iy & 31));
    throw_err(j, "SyntaxError", "opérateur inconnu");
    return UNDEF;
}

static jstr *key_of(js_t *j, node *m, env *e) {
    if (m->flags & F_COMPUTED) { val k = eval(j, m->b, e); return to_str(j, k); }
    return m->b->str;
}

static void assign_to(js_t *j, node *t, env *e, val v) {
    if (t->type == N_ID) {
        var_t *var = lookup(e, t->str);
        if (var) { if (var->konst) throw_err(j, "TypeError", "affectation d'une constante"); var->v = v; }
        else declare(j, j->global, t->str, v, false);
        return;
    }
    if (t->type == N_MEMBER) {
        val o = t->a->type == N_SUPER ? this_of(e) : eval(j, t->a, e);
        put(j, o, key_of(j, t, e), v);
        return;
    }
    throw_err(j, "SyntaxError", "cible d'affectation invalide");
}

static void spread_into(js_t *j, jobj *dst, val src);
static val eval(js_t *j, node *n, env *e);
/* lie un motif à une valeur : déclaration (decl = vrai) ou affectation */
static void bind_pattern(js_t *j, node *pt, env *e, val v, bool decl, bool konst) {
    if (pt->type == N_ID && !pt->b) {
        if (v.t == T_UNDEF && pt->a) v = eval(j, pt->a, e);
        if (decl) declare(j, e, pt->str, v, konst); else assign_to(j, pt, e, v);
        return;
    }
    if (pt->type == N_ID && pt->b) { if (v.t == T_UNDEF && pt->a) v = eval(j, pt->a, e); bind_pattern(j, pt->b, e, v, decl, konst); return; }
    if (pt->type == N_MEMBER) { if (v.t == T_UNDEF && pt->c) v = eval(j, pt->c, e); assign_to(j, pt, e, v); return; }
    if (v.t == T_UNDEF && pt->c) v = eval(j, pt->c, e);
    if (pt->type == N_ARR) {
        jobj *src = mkarr(j);
        if (v.t != T_UNDEF && v.t != T_NULL) spread_into(j, src, v);
        else throw_err(j, "TypeError", "déstructuration de undefined");
        for (int i = 0; i < pt->n; i++) {
            node *x = pt->list[i];
            if (x->type == S_EMPTY) continue;
            if (x->type == N_SPREAD) { jobj *r = mkarr(j); for (int k = i; k < src->len; k++) arr_push(j, r, src->items[k]); bind_pattern(j, x->a, e, objv(r), decl, konst); break; }
            bind_pattern(j, x, e, i < src->len ? src->items[i] : UNDEF, decl, konst);
        }
        return;
    }
    if (pt->type == N_OBJ) {
        if (v.t == T_UNDEF || v.t == T_NULL) throw_err(j, "TypeError", "déstructuration de undefined ou null");
        jobj *used = mkarr(j);
        for (int i = 0; i < pt->n; i++) {
            node *pr = pt->list[i];
            if (pr->type == N_SPREAD) {
                jobj *r = mkobj(j, j->obj_proto);
                if (v.t == T_OBJ) for (int k = 0; k < v.o->np; k++) {
                    bool skip = v.o->props[k].k->d[0] == 1;
                    for (int u = 0; u < used->len && !skip; u++) if (jeq(used->items[u].s, v.o->props[k].k)) skip = true;
                    if (!skip) setprop(j, r, v.o->props[k].k, v.o->props[k].v);
                }
                bind_pattern(j, pr->a, e, objv(r), decl, konst);
                continue;
            }
            jstr *k = (pr->flags & F_COMPUTED) ? to_str(j, eval(j, pr->a, e)) : pr->a->str;
            arr_push(j, used, strv(k));
            bind_pattern(j, pr->b, e, get(j, v, k), decl, konst);
        }
        return;
    }
    throw_err(j, "SyntaxError", "motif de déstructuration invalide");
}

static bool iter_ouvrir(js_t *j, val src, val *it, val *suivant) {
    if (src.t != T_OBJ) return false;
    val f = get(j, src, cstr(j, "\001@@iterator"));
    if (!appelable(f)) return false;
    *it = call(j, f, src, 0, 0);
    if (it->t != T_OBJ) return false;
    *suivant = get(j, *it, cstr(j, "next"));
    return appelable(*suivant);
}
static val iter_fin;                              /* la valeur rendue avec « done: true » */
static bool iter_suivant(js_t *j, val it, val suivant, val *v) {
    if (++j->steps > j->max_steps) { snprintf(j->err, sizeof j->err, "Script arrêté : trop long (boucle infinie ?)"); fatal(j, 0); }
    val r = call(j, suivant, it, 0, 0);
    if (r.t != T_OBJ) throw_err(j, "TypeError", "itérateur invalide");
    if (truthy(get(j, r, cstr(j, "done")))) { iter_fin = get(j, r, cstr(j, "value")); return false; }
    *v = get(j, r, cstr(j, "value"));
    return true;
}

static void spread_into(js_t *j, jobj *dst, val src) {
    if (src.t == T_OBJ && src.o->kind == O_ARR) { for (int i = 0; i < src.o->len; i++) arr_push(j, dst, src.o->items[i]); return; }
    if (src.t == T_STR) { int n = ulen(src.s); for (int i = 0; i < n; i++) arr_push(j, dst, strv(usub(j, src.s, i, i + 1))); return; }
    val it, suivant;
    if (!iter_ouvrir(j, src, &it, &suivant)) throw_err(j, "TypeError", "valeur non itérable");
    val v;
    for (int i = 0; iter_suivant(j, it, suivant, &v); i++) {
        if (i >= 100000) throw_err(j, "RangeError", "itération sans fin");
        arr_push(j, dst, v);
    }
}

static int eval_args(js_t *j, node *call_node, env *e, val **out) {
    int n = 0, cap = call_node->n + 8;
    val *a = alloc(j, cap * sizeof(val));
    for (int i = 0; i < call_node->n; i++) {
        node *x = call_node->list[i];
        if (x->type == N_SPREAD) {
            jobj *tmp = mkarr(j); spread_into(j, tmp, eval(j, x->a, e));
            if (n + tmp->len > cap) { cap = n + tmp->len + 8; val *na = alloc(j, cap * sizeof(val)); memcpy(na, a, n * sizeof(val)); a = na; }
            for (int k = 0; k < tmp->len; k++) a[n++] = tmp->items[k];
        } else a[n++] = eval(j, x, e);
    }
    *out = a;
    return n;
}

static val make_class(js_t *j, node *c, env *e);

#define ARGS_SUR_PLACE 6
static __attribute__((noinline)) val appeler_noeud(js_t *j, node *n, env *e, val f, val self, bool neuf) {
    val sur_place[ARGS_SUR_PLACE], *args = sur_place;
    int argc = n->n;
    bool simple = argc <= ARGS_SUR_PLACE;
    for (int i = 0; i < n->n && simple; i++) simple = n->list[i]->type != N_SPREAD;
    if (simple) for (int i = 0; i < argc; i++) sur_place[i] = eval(j, n->list[i], e);
    else argc = eval_args(j, n, e, &args);
    return neuf ? construct(j, f, args, argc) : call(j, f, self, args, argc);
}

static val eval(js_t *j, node *n, env *e) {
    if ((j->steps & 2047) == 2047 && j->host.patienter) j->host.patienter(j->host.ud);
    char repere;                                             /* une très longue expression ne doit pas crever la pile */
    if (j->coro && (uintptr_t)&repere - (uintptr_t)j->coro->pile < 12 * 1024) throw_err(j, "RangeError", "expression trop profonde (pile)");
#ifdef JS_TEST
    dernier_noeud = n;
    if (j->steps == j->max_steps) montrer_ou("boucle");
#endif
    if (++j->steps > j->max_steps) { snprintf(j->err, sizeof j->err, "Script arrêté : trop long (boucle infinie ?)"); fatal(j, 0); }
    switch (n->type) {
    case N_NUM: return num(n->num);
    case N_STR: return strv(n->str);
    case N_REGEX: {
        int s = 0;
        while (s < n->str->len && n->str->d[s] != '/') s++;
        return new_regex(j, mkstr(j, n->str->d + s + 1, n->str->len - s - 1), mkstr(j, n->str->d, s));
    }
    case N_TAG: {                                            /* étiquette`texte ${x}` */
        val self = UNDEF, f;
        if (n->a->type == N_MEMBER) { self = eval(j, n->a->a, e); f = get(j, self, key_of(j, n->a, e)); }
        else f = eval(j, n->a, e);
        node *t = n->b;
        jobj *textes = mkarr(j);
        val *args = alloc(j, (t->n / 2 + 2) * sizeof(val));
        int na = 1;
        for (int i = 0; i < t->n; i++) {
            if (i & 1) args[na++] = eval(j, t->list[i], e);
            else arr_push(j, textes, strv(t->list[i]->str));
        }
        setc(j, textes, "raw", objv(textes));
        args[0] = objv(textes);
        return call(j, f, self, args, na);
    }
    case N_YIELD: {
        val v = n->a ? eval(j, n->a, e) : UNDEF;
        if (!j->coro || j->coro->asynchrone) return UNDEF;
        if (!(n->flags & F_PREFIX)) return coro_ceder(j, v);
        val it, suivant, x;
        if (iter_ouvrir(j, v, &it, &suivant)) { while (iter_suivant(j, it, suivant, &x)) coro_ceder(j, x); return iter_fin; }
        jobj *tout = mkarr(j);
        spread_into(j, tout, v);
        for (int i = 0; i < tout->len; i++) coro_ceder(j, tout->items[i]);
        return UNDEF;
    }
    case N_TPL: {
        jstr *s = cstr(j, "");
        for (int i = 0; i < n->n; i++) s = concat(j, s, to_str(j, eval(j, n->list[i], e)));
        return strv(s);
    }
    case N_ID: {
        var_t *v = lookup(e, n->str);
        if (!v) {
            if (streq(n->str, "undefined")) return UNDEF;
            char m[160]; snprintf(m, sizeof m, "%s n'est pas défini", n->str->d);
            throw_err(j, "ReferenceError", m);
        }
        return v->v;
    }
    case N_THIS: {
        val v = this_of(e);
        return v.t == T_UNDEF && j->window ? objv(j->window) : v;
    }
    case N_ARR: {
        jobj *a = mkarr(j);
        for (int i = 0; i < n->n; i++) {
            node *x = n->list[i];
            if (x->type == N_SPREAD) spread_into(j, a, eval(j, x->a, e));
            else if (x->type == S_EMPTY) arr_push(j, a, UNDEF);
            else arr_push(j, a, eval(j, x, e));
        }
        return objv(a);
    }
    case N_OBJ: {
        jobj *o = mkobj(j, j->obj_proto);
        for (int i = 0; i < n->n; i++) {
            node *p = n->list[i];
            if (p->type == N_SPREAD) {
                val s = eval(j, p->a, e);
                if (s.t == T_OBJ) {
                    if (s.o->kind == O_ARR) { char t[16]; for (int k = 0; k < s.o->len; k++) { num_to_str(k, t); setc(j, o, t, s.o->items[k]); } }
                    for (int k = 0; k < s.o->np; k++) { jstr *cle = s.o->props[k].k; setprop(j, o, cle, get(j, s, cle)); }
                }
                continue;
            }
            jstr *k = (p->flags & F_COMPUTED) ? to_str(j, eval(j, p->a, e)) : p->a->str;
            val v = eval(j, p->b, e);
            if (p->flags & F_GETTER) definir_acces(j, o, k, v, UNDEF);
            else if (p->flags & F_SETTER) definir_acces(j, o, k, UNDEF, v);
            else setprop(j, o, k, v);
        }
        return objv(o);
    }
    case N_FUNC: return make_func(j, n, e);
    case N_CLASS: return make_class(j, n, e);
    case N_MEMBER: {
        val o = n->a->type == N_SUPER ? UNDEF : eval(j, n->a, e);
        if (n->a->type == N_SUPER) {
            env *fe = func_env(e);
            jobj *home = fe->fnobj ? fe->fnobj->home : 0;
            if (!home) throw_err(j, "SyntaxError", "« super » hors d'une classe");
            jobj *pp = fn_proto_obj(j, home);
            return get(j, objv(pp), key_of(j, n, e));
        }
        if ((n->flags & F_OPTIONAL) && (o.t == T_UNDEF || o.t == T_NULL)) return UNDEF;
        return get(j, o, key_of(j, n, e));
    }
    case N_CALL: {
        val f, self = UNDEF;
        node *c = n->a;
        if (c->type == N_ID && n->n && streq(c->str, "eval")) {        /* eval(...) direct : dans la portée courante */
            val fe = eval(j, c, e);
            if (fe.t == T_OBJ && fe.o->kind == O_NATIVE && fe.o->native == g_eval) {
                val *args; int argc = eval_args(j, n, e, &args);
                return argc && args[0].t == T_STR ? evaluer_texte(j, args[0].s, e) : argc ? args[0] : UNDEF;
            }
        }
        if (c->type == N_SUPER) {                            /* super(...) dans un constructeur */
            env *fe = func_env(e);
            jobj *home = fe->fnobj ? fe->fnobj->home : 0;
            val *args; int argc = eval_args(j, n, e, &args);
            if (home) {
                if (home->kind == O_NATIVE) home->native(j, this_of(e), args, argc, home);
                else call_func(j, home, this_of(e), args, argc, home);
            }
            return UNDEF;
        }
        if (c->type == N_MEMBER) {
            if (c->a->type == N_SUPER) { self = this_of(e); f = eval(j, c, e); }
            else {
                self = eval(j, c->a, e);
                if ((c->flags & F_OPTIONAL) && (self.t == T_UNDEF || self.t == T_NULL)) return UNDEF;
                f = get(j, self, key_of(j, c, e));
            }
        } else f = eval(j, c, e);
        if ((n->flags & F_OPTIONAL) && (f.t == T_UNDEF || f.t == T_NULL)) return UNDEF;
        if (f.t != T_OBJ || (f.o->kind != O_FUNC && f.o->kind != O_NATIVE)) {
            char m[160];
            if (c->type == N_MEMBER && !(c->flags & F_COMPUTED)) snprintf(m, sizeof m, "%s n'est pas une fonction", c->b->str->d);
            else if (c->type == N_ID) snprintf(m, sizeof m, "%s n'est pas une fonction", c->str->d);
            else snprintf(m, sizeof m, "ce n'est pas une fonction");
            throw_err(j, "TypeError", m);
        }
        return appeler_noeud(j, n, e, f, self, false);
    }
    case N_NEW: {
        val f = eval(j, n->a, e);
        return appeler_noeud(j, n, e, f, UNDEF, true);
    }
    case N_UNARY: {
        if (n->op[0] == 'T') {                               /* typeof */
            val v;
            if (n->a->type == N_ID && !lookup(e, n->a->str)) return strv(cstr(j, "undefined"));
            v = eval(j, n->a, e);
            const char *t = v.t == T_UNDEF ? "undefined" : v.t == T_NULL ? "object" : v.t == T_BOOL ? "boolean" :
                            v.t == T_NUM ? "number" : v.t == T_STR ? (est_symbole(v.s) ? "symbol" : "string") : est_fonction(v.o) ? "function" : "object";
            return strv(cstr(j, t));
        }
        if (n->op[0] == 'D') {                               /* delete */
            if (n->a->type == N_MEMBER) {
                val o = eval(j, n->a->a, e); jstr *k = key_of(j, n->a, e);
                if (o.t == T_OBJ) {
                    prop_t *p = own(o.o, k);
                    if (p) { int i = p - o.o->props; memmove(o.o->props + i, o.o->props + i + 1, (o.o->np - i - 1) * sizeof(prop_t)); o.o->np--; }
                    int idx; if (o.o->kind == O_ARR && index_of(k, &idx) && idx < o.o->len) o.o->items[idx] = UNDEF;
                }
            }
            return boolv(true);
        }
        val v = eval(j, n->a, e);
        switch (n->op[0]) {
        case '!': return boolv(!truthy(v));
        case '-': return num(-to_num(j, v));
        case '+': return num(to_num(j, v));
        case '~': return num(~to_i32(to_num(j, v)));
        case 'V': return UNDEF;
        case 'A': return attendre(j, v);
        }
        return UNDEF;
    }
    case N_BIN: return binop(j, n->op, eval(j, n->a, e), eval(j, n->b, e));
    case N_LOGIC: {
        val a = eval(j, n->a, e);
        if (!strcmp(n->op, "&&")) return truthy(a) ? eval(j, n->b, e) : a;
        if (!strcmp(n->op, "||")) return truthy(a) ? a : eval(j, n->b, e);
        return (a.t == T_UNDEF || a.t == T_NULL) ? eval(j, n->b, e) : a;
    }
    case N_COND: return truthy(eval(j, n->a, e)) ? eval(j, n->b, e) : eval(j, n->c, e);
    case N_SEQ: { val v = UNDEF; for (int i = 0; i < n->n; i++) v = eval(j, n->list[i], e); return v; }
    case N_ASSIGN: {
        if (!strcmp(n->op, "=")) {
            if (n->a->type == N_MEMBER && n->a->a->type != N_SUPER) {     /* « a.b = c » : « a » se calcule avant « c » */
                val o = eval(j, n->a->a, e);
                jstr *k = key_of(j, n->a, e);
                val v = eval(j, n->b, e);
                put(j, o, k, v);
                return v;
            }
            val v = eval(j, n->b, e);
            if (n->a->type == N_ARR || n->a->type == N_OBJ) bind_pattern(j, n->a, e, v, false, false);
            else assign_to(j, n->a, e, v);
            return v;
        }
        val cur = eval(j, n->a, e);
        char op[5]; strcpy(op, n->op); op[strlen(op) - 1] = 0;
        if (!strcmp(op, "&&") || !strcmp(op, "||") || !strcmp(op, "??")) {
            bool doit = !strcmp(op, "&&") ? truthy(cur) : !strcmp(op, "||") ? !truthy(cur) : (cur.t == T_UNDEF || cur.t == T_NULL);
            if (!doit) return cur;
            val v = eval(j, n->b, e); assign_to(j, n->a, e, v); return v;
        }
        val v = binop(j, op, cur, eval(j, n->b, e));
        assign_to(j, n->a, e, v);
        return v;
    }
    case N_UPDATE: {
        double old = to_num(j, eval(j, n->a, e));
        double nv = n->op[0] == '+' ? old + 1 : old - 1;
        assign_to(j, n->a, e, num(nv));
        return num((n->flags & F_PREFIX) ? nv : old);
    }
    case N_SUPER: return this_of(e);
    }
    throw_err(j, "SyntaxError", "expression non prise en charge");
    return UNDEF;
}

static val make_class(js_t *j, node *c, env *e) {
    val parent = c->a ? eval(j, c->a, e) : UNDEF;
    node *ctor = 0;
    for (int i = 0; i < c->n; i++) { node *m = c->list[i]; if (m->type == N_ASSIGN && m->a->str && streq(m->a->str, "constructor")) ctor = m->b; }
    jobj *cls;
    if (ctor) cls = make_func(j, ctor, e).o;
    else {                                                   /* constructeur implicite : appelle le parent */
        static node *dflt;
        parser_t P; memset(&P, 0, sizeof P); P.j = j;
        const char *src = c->a ? "function(...a){super(...a)}" : "function(){}";
        P.L.src = src; P.L.len = strlen(src); P.L.line = 1; next(j, &P.L);
        dflt = primary(&P);
        cls = make_func(j, dflt, e).o;
    }
    if (c->str) setc(j, cls, "name", strv(c->str));
    jobj *proto = fn_proto_obj(j, cls);
    if (parent.t == T_OBJ) {
        cls->home = parent.o;
        cls->proto = parent.o;
        val pp = get(j, parent, cstr(j, "prototype"));
        proto->proto = pp.t == T_OBJ ? pp.o : j->obj_proto;
    } else if (c->a) throw_err(j, "TypeError", "la classe parente n'est pas un constructeur");
    jobj *holder = mkobj(j, 0); holder->fn = c;               /* pour initialiser les champs dans construct() */
    setc(j, cls, "\001" "fields", objv(holder));
    env *ce = mkenv(j, e, false);
    if (c->str) declare(j, ce, c->str, objv(cls), false);
    cls->clo = ctor ? ce : cls->clo;
    for (int i = 0; i < c->n; i++) {
        node *m = c->list[i];
        if (m->type != N_ASSIGN || m == 0 || (m->a->str && streq(m->a->str, "constructor") && !(m->flags & F_STATIC))) {
            if (m->type == S_VAR && (m->flags & F_STATIC)) put(j, objv(cls), m->a->str ? m->a->str : to_str(j, eval(j, m->a, ce)), m->b ? eval(j, m->b, ce) : UNDEF);
            continue;
        }
        jstr *k = (m->flags & F_COMPUTED) ? to_str(j, eval(j, m->a, ce)) : m->a->str;
        val f = make_func(j, m->b, ce);
        f.o->home = cls->home;
        jobj *ou = (m->flags & F_STATIC) ? cls : proto;
        if (m->flags & F_GETTER) definir_acces(j, ou, k, f, UNDEF);
        else if (m->flags & F_SETTER) definir_acces(j, ou, k, UNDEF, f);
        else setprop(j, ou, k, f);
    }
    return objv(cls);
}

/* ---------------- instructions ---------------- */
static void hisser_nom(js_t *j, jstr *k, env *e) {
    for (int i = 0; i < e->n; i++) if (jeq(e->v[i].k, k)) return;           /* paramètre ou déjà là : on garde sa valeur */
    declare(j, e, k, UNDEF, false);
}
static void hisser_motif(js_t *j, node *pt, env *e) {
    if (!pt) return;
    if (pt->type == N_ID) { if (pt->b) hisser_motif(j, pt->b, e); else if (pt->str) hisser_nom(j, pt->str, e); return; }
    if (pt->type == N_SPREAD) { hisser_motif(j, pt->a, e); return; }
    if (pt->type == N_ARR) for (int i = 0; i < pt->n; i++) hisser_motif(j, pt->list[i], e);
    if (pt->type == N_OBJ) for (int i = 0; i < pt->n; i++) hisser_motif(j, pt->list[i]->type == N_SPREAD ? pt->list[i]->a : pt->list[i]->b, e);
}
/* parcourt les instructions (jamais les fonctions imbriquées) à la recherche des « var » */
static void hisser_var(js_t *j, node *n, env *e) {
    if (!n || n->type < S_VAR) return;
    if (n->type == S_VAR) {
        if (n->flags & F_VAR) for (int i = 0; i < n->n; i++) { node *d = n->list[i]; if (d->b) hisser_motif(j, d->b, e); else hisser_nom(j, d->str, e); }
        return;
    }
    if (n->type != S_BLOCK && n->type != S_IF && n->type != S_WHILE && n->type != S_DO && n->type != S_FOR &&
        n->type != S_FORIN && n->type != S_FOROF && n->type != S_TRY && n->type != S_SWITCH && n->type != S_LABEL) return;
    hisser_var(j, n->a, e); hisser_var(j, n->b, e); hisser_var(j, n->c, e); hisser_var(j, n->d, e);
    for (int i = 0; i < n->n; i++) hisser_var(j, n->list[i], e);
}
static void hoist(js_t *j, node *b, env *e) {
    if (!b || b->type != S_BLOCK) return;
    if (e->func || !e->up) hisser_var(j, b, e);
    for (int i = 0; i < b->n; i++)
        if (b->list[i]->type == S_FUNC) declare(j, e, b->list[i]->str, make_func(j, b->list[i]->a, e), false);
}

static int exec_block(js_t *j, node *b, env *e, val *ret) {
    for (int i = 0; i < b->n; i++) {
        int c = exec(j, b->list[i], e, ret);
        if (c != C_NORMAL) return c;
    }
    return C_NORMAL;
}

static void bind_loop_var(js_t *j, node *decl, env *e, val v) {
    if (decl->type == S_VAR) {
        node *d = decl->list[0];
        bool neuf = !(decl->flags & F_VAR);
        if (d->b) bind_pattern(j, d->b, e, v, neuf, false);
        else if (neuf) declare(j, e, d->str, v, false);
        else { var_t *x = lookup(e, d->str); if (x) x->v = v; else declare(j, func_env(e), d->str, v, false); }
    }
    else bind_pattern(j, decl, e, v, false, false);
}

/* « break » et « continue », avec ou sans étiquette */
#define SORTIE_DE_BOUCLE(c) \
    if ((c) == C_RETURN) return (c); \
    if ((c) == C_BREAK || (c) == C_CONTINUE) { \
        if (j->label && !(n->str && jeq(j->label, n->str))) return (c); \
        j->label = 0; \
        if ((c) == C_BREAK) break; \
    }

static int exec(js_t *j, node *n, env *e, val *ret) {
    switch (n->type) {
    case S_EMPTY: return C_NORMAL;
    case S_EXPR: *ret = eval(j, n->a, e); return C_NORMAL;
    case S_VAR:
        for (int i = 0; i < n->n; i++) {
            node *d = n->list[i];
            val v = d->a ? eval(j, d->a, e) : UNDEF;
            if (d->b) { bind_pattern(j, d->b, e, v, !(n->flags & F_VAR), n->flags & F_CONST); continue; }
            if (d->a && d->a->type == N_FUNC && !d->a->str && v.t == T_OBJ) setc(j, v.o, "name", strv(d->str));
            if (!(n->flags & F_VAR)) declare(j, e, d->str, v, n->flags & F_CONST);
            else if (d->a) {                                  /* « var x » seul ne change rien */
                var_t *x = lookup(e, d->str);
                if (x) x->v = v; else declare(j, func_env(e), d->str, v, false);
            }
        }
        return C_NORMAL;
    case S_FUNC:                                             /* déjà « hissée », sauf « if (x) function f(){} » */
        if (!lookup(e, n->str)) declare(j, func_env(e), n->str, make_func(j, n->a, e), false);
        return C_NORMAL;
    case S_CLASS: declare(j, e, n->str, make_class(j, n->a, e), false); return C_NORMAL;
    case S_BLOCK: {
        bool needs = false;                                  /* une portée seulement si le bloc déclare quelque chose */
        for (int i = 0; i < n->n && !needs; i++) { int t = n->list[i]->type; needs = (t == S_VAR && !(n->list[i]->flags & F_VAR)) || t == S_FUNC || t == S_CLASS; }
        if (!needs) return exec_block(j, n, e, ret);
        env *be = mkenv(j, e, false);
        hoist(j, n, be);
        for (int i = 0; i < n->n; i++)                        /* « if (x) function f(){} » : visible aussi dans la fonction */
            if (n->list[i]->type == S_FUNC) { var_t *x = lookup(be, n->list[i]->str); if (x) declare(j, func_env(e), x->k, x->v, false); }
        return exec_block(j, n, be, ret);
    }
    case S_IF:
        if (truthy(eval(j, n->a, e))) return exec(j, n->b, e, ret);
        return n->c ? exec(j, n->c, e, ret) : C_NORMAL;
    case S_WHILE:
        while (truthy(eval(j, n->a, e))) {
            int c = exec(j, n->b, e, ret);
            SORTIE_DE_BOUCLE(c)
        }
        return C_NORMAL;
    case S_DO:
        do {
            int c = exec(j, n->b, e, ret);
            SORTIE_DE_BOUCLE(c)
        } while (truthy(eval(j, n->a, e)));
        return C_NORMAL;
    case S_FOR: {
        env *fe = mkenv(j, e, false);
        if (n->a) { if (n->a->type == S_VAR) exec(j, n->a, fe, ret); else eval(j, n->a, fe); }
        if (!contient(n, false)) {                            /* aucune fermeture possible : la même portée suffit */
            for (;;) {
                if (++j->steps > j->max_steps) { snprintf(j->err, sizeof j->err, "Script arrêté : trop long (boucle infinie ?)"); fatal(j, 0); }
                if (n->b && !truthy(eval(j, n->b, fe))) break;
                int c = exec(j, n->d, fe, ret);
                SORTIE_DE_BOUCLE(c)
                if (n->c) eval(j, n->c, fe);
            }
            return C_NORMAL;
        }
        for (;;) {
            if (n->b && !truthy(eval(j, n->b, fe))) break;
            env *it = mkenv(j, fe, false);                   /* une portée par tour (fermetures correctes) */
            if (fe->n) for (int i = 0; i < fe->n; i++) declare(j, it, fe->v[i].k, fe->v[i].v, false);
            int c = exec(j, n->d, it, ret);
            for (int i = 0; i < fe->n && i < it->n; i++) fe->v[i].v = it->v[i].v;
            SORTIE_DE_BOUCLE(c)
            if (n->c) eval(j, n->c, fe);
        }
        return C_NORMAL;
    }
    case S_FORIN: case S_FOROF: {
        val o = eval(j, n->b, e);
        jobj *keys = mkarr(j);
        val it, suivant, v;
        if (n->type == S_FOROF && !(o.t == T_OBJ && o.o->kind == O_ARR) && iter_ouvrir(j, o, &it, &suivant)) {
            while (iter_suivant(j, it, suivant, &v)) {       /* au fur et à mesure : un générateur peut être sans fin */
                env *tour = mkenv(j, e, false);
                bind_loop_var(j, n->a, tour, v);
                int c = exec(j, n->c, tour, ret);
                SORTIE_DE_BOUCLE(c)
            }
            return C_NORMAL;
        }
        if (n->type == S_FOROF) spread_into(j, keys, o);
        else if (o.t == T_OBJ) {
            char t[16];
            if (o.o->kind == O_ARR) for (int i = 0; i < o.o->len; i++) { num_to_str(i, t); arr_push(j, keys, strv(cstr(j, t))); }
            for (int i = 0; i < o.o->np; i++) if (o.o->props[i].k->d[0] != 1) arr_push(j, keys, strv(o.o->props[i].k));
        } else if (o.t == T_STR) { char t[16]; int l = ulen(o.s); for (int i = 0; i < l; i++) { num_to_str(i, t); arr_push(j, keys, strv(cstr(j, t))); } }
        for (int i = 0; i < keys->len; i++) {
            env *it = mkenv(j, e, false);
            bind_loop_var(j, n->a, it, keys->items[i]);
            int c = exec(j, n->c, it, ret);
            SORTIE_DE_BOUCLE(c)
        }
        return C_NORMAL;
    }
    case S_RETURN: *ret = n->a ? eval(j, n->a, e) : UNDEF; return C_RETURN;
    case S_BREAK: j->label = n->str; return C_BREAK;
    case S_CONTINUE: j->label = n->str; return C_CONTINUE;
    case S_LABEL: {
        int c = exec(j, n->a, e, ret);
        if (c == C_BREAK && j->label && jeq(j->label, n->str)) { j->label = 0; return C_NORMAL; }
        return c;
    }
    case S_THROW: throw_val(j, eval(j, n->a, e)); return C_NORMAL;
    case S_SWITCH: {
        val v = eval(j, n->a, e);
        env *se = mkenv(j, e, false);
        int start = -1;
        for (int i = 0; i < n->n && start < 0; i++) if (n->list[i]->a && strict_eq(v, eval(j, n->list[i]->a, se))) start = i;
        if (start < 0) for (int i = 0; i < n->n; i++) if (n->list[i]->flags & F_PREFIX) start = i;
        if (start < 0) return C_NORMAL;
        for (int i = start; i < n->n; i++) {
            int c = exec_block(j, n->list[i], se, ret);
            if (c == C_BREAK && !j->label) break;
            if (c != C_NORMAL) return c;
        }
        return C_NORMAL;
    }
    case S_TRY: {
        void *jb[5], **saved = j->catch_jmp;
        int depth = j->depth;
        int code = C_NORMAL;
        val r = UNDEF;
        j->catch_jmp = jb;
        if (__builtin_setjmp(jb) == 0) {
            code = exec(j, n->a, e, &r);
            j->catch_jmp = saved;
        } else {
            j->catch_jmp = saved;
            j->depth = depth;
            if (!n->b) { if (n->c) exec(j, n->c, e, &r); throw_val(j, j->thrown); }
            env *ce = mkenv(j, e, false);
            if (n->str) declare(j, ce, n->str, j->thrown, false);
            code = exec(j, n->b, ce, &r);
        }
        if (n->c) { val fr; int fc = exec(j, n->c, e, &fr); if (fc != C_NORMAL) { *ret = fr; return fc; } }
        *ret = r;
        return code;
    }
    }
    *ret = eval(j, n, e);
    return C_NORMAL;
}

/* ================================================================ 5. bibliothèque standard */
#define ARG(i) ((i) < n ? a[i] : UNDEF)

static double sqrt_d(double x) { double r; __asm__("fsqrt" : "=t"(r) : "0"(x)); return r; }
static long double log_ld(long double x) { long double r; __asm__("fldln2; fxch; fyl2x" : "=t"(r) : "0"(x)); return r; }
static double log_d(double x) { return (double)log_ld(x); }
static long double exp_ld(long double x) {
    if (x != x) return x;
    if (x > 709) return 1.0 / 0.0;
    if (x < -745) return 0;
    long double t = x * 1.4426950408889634074L;            /* log2(e) */
    long double ip = (long double)floor_d((double)t), fp = t - ip, r;
    __asm__("f2xm1" : "=t"(r) : "0"(fp));
    r += 1;
    __asm__("fscale" : "=t"(r) : "0"(r), "u"(ip));
    return r;
}
static double exp_d(double x) { return (double)exp_ld(x); }
static double pow_d(double x, double y) {
    if (y == 0) return 1;
    if (x != x || y != y) return 0.0 / 0.0;
    if (y == floor_d(y) && y > -1024 && y < 1024) {
        long double r = 1, b = x; long long k = (long long)(y < 0 ? -y : y);
        while (k) { if (k & 1) r *= b; b *= b; k >>= 1; }
        return (double)(y < 0 ? 1 / r : r);
    }
    if (x < 0) return 0.0 / 0.0;
    if (x == 0) return y > 0 ? 0 : 1.0 / 0.0;
    if (y == 0.5) return sqrt_d(x);
    return (double)exp_ld(y * log_ld(x));
}
static double sin_d(double x) { double r; __asm__("fsin" : "=t"(r) : "0"(x)); return r; }
static double cos_d(double x) { double r; __asm__("fcos" : "=t"(r) : "0"(x)); return r; }
static double atan2_d(double y, double x) { double r; __asm__("fpatan" : "=t"(r) : "0"(x), "u"(y) : "st(1)"); return r; }

static uint32_t rng = 2463534242u;

static val m_math(js_t *j, val self, val *a, int n, jobj *fn) {
    (void)self;
    int op = (int)fn->data[0].n;
    double x = to_num(j, ARG(0));
    switch (op) {
    case 0: return num(floor_d(x));
    case 1: return num(-floor_d(-x));
    case 2: return num(floor_d(x + 0.5));
    case 3: return num(x < 0 ? -x : x);
    case 4: return num(sqrt_d(x));
    case 5: return num(pow_d(x, to_num(j, ARG(1))));
    case 6: { double r = -1.0 / 0.0; for (int i = 0; i < n; i++) { double v = to_num(j, a[i]); if (v != v) return num(v); if (v > r) r = v; } return num(r); }
    case 7: { double r = 1.0 / 0.0; for (int i = 0; i < n; i++) { double v = to_num(j, a[i]); if (v != v) return num(v); if (v < r) r = v; } return num(r); }
    case 8: rng ^= rng << 13; rng ^= rng >> 17; rng ^= rng << 5; rng += ticks; return num((rng & 0xFFFFFF) / 16777216.0);
    case 9: return num(sin_d(x));
    case 10: return num(cos_d(x));
    case 11: return num(log_d(x));
    case 12: return num(exp_d(x));
    case 13: return num(x < 0 ? -floor_d(-x) : floor_d(x));
    case 14: return num(x > 0 ? 1 : x < 0 ? -1 : x);
    case 15: return num(atan2_d(to_num(j, ARG(0)), to_num(j, ARG(1))));
    case 16: return num(sin_d(x) / cos_d(x));
    case 17: return num(atan2_d(x, 1));
    case 18: { double s = 0; for (int i = 0; i < n; i++) { double v = to_num(j, a[i]); s += v * v; } return num(sqrt_d(s)); }
    case 19: return num(log_d(x) / 0.6931471805599453);
    case 20: return num(log_d(x) / 2.302585092994046);
    case 21: return num(exp_d(log_d(x < 0 ? -x : x) / 3) * (x < 0 ? -1 : 1));
    }
    return UNDEF;
}

/* ---- console / affichage façon Node.js ---- */
static void inspect(js_t *j, val v, char **buf, int *len, int *cap, int depth, bool top);
static void app(char **b, int *len, int *cap, const char *s, int n) {
    if (*len + n + 1 > *cap) { int nc = (*cap + n) * 2; char *nb = kmalloc(nc); memcpy(nb, *b, *len); kfree(*b); *b = nb; *cap = nc; }
    memcpy(*b + *len, s, n); *len += n; (*b)[*len] = 0;
}
static void inspect(js_t *j, val v, char **b, int *len, int *cap, int depth, bool top) {
    if (*len > 4000) return;
    if (v.t == T_STR) {
        if (top) app(b, len, cap, v.s->d, v.s->len);
        else {
            app(b, len, cap, "'", 1);
            for (int i = 0; i < v.s->len; i++) {
                char c = v.s->d[i];
                if (c == '\n') app(b, len, cap, "\\n", 2);
                else if (c == '\t') app(b, len, cap, "\\t", 2);
                else if (c == '\'') app(b, len, cap, "\\'", 2);
                else app(b, len, cap, &c, 1);
            }
            app(b, len, cap, "'", 1);
        }
        return;
    }
    if (v.t != T_OBJ) { jstr *s = to_str(j, v); app(b, len, cap, s->d, s->len); return; }
    jobj *o = v.o;
    if (o->kind == O_FUNC || o->kind == O_NATIVE) {
        prop_t *nm = own(o, cstr(j, "name"));
        char t[100]; snprintf(t, sizeof t, "[Function: %s]", nm && nm->v.t == T_STR ? nm->v.s->d : "(anonyme)");
        app(b, len, cap, t, strlen(t)); return;
    }
    if (depth > 2) { app(b, len, cap, o->kind == O_ARR ? "[Array]" : "[Object]", o->kind == O_ARR ? 7 : 8); return; }
    if (o->kind == O_ARR) {
        if (!o->len) { app(b, len, cap, "[]", 2); return; }
        app(b, len, cap, "[ ", 2);
        for (int i = 0; i < o->len; i++) { if (i) app(b, len, cap, ", ", 2); inspect(j, o->items[i], b, len, cap, depth + 1, false); }
        app(b, len, cap, " ]", 2);
        return;
    }
    val m = get(j, v, cstr(j, "message"));
    if (m.t == T_STR && (own(o, cstr(j, "stack")) || own(o, cstr(j, "name")))) { jstr *s = to_str(j, v); app(b, len, cap, s->d, s->len); return; }
    int shown = 0;
    for (int i = 0; i < o->np; i++) if (o->props[i].k->d[0] != 1) shown++;
    if (!shown) { app(b, len, cap, "{}", 2); return; }
    app(b, len, cap, "{ ", 2);
    int k = 0;
    for (int i = 0; i < o->np; i++) {
        if (o->props[i].k->d[0] == 1) continue;
        if (k++) app(b, len, cap, ", ", 2);
        jstr *key = o->props[i].k;
        bool ident_ok = key->len > 0 && is_id0((uint8_t)key->d[0]);
        for (int q = 0; q < key->len && ident_ok; q++) if (!is_id((uint8_t)key->d[q]) || (uint8_t)key->d[q] >= 0x80) ident_ok = false;
        bool numeric = key->len > 0; for (int q = 0; q < key->len; q++) if (key->d[q] < '0' || key->d[q] > '9') numeric = false;
        if (ident_ok || numeric) app(b, len, cap, key->d, key->len);
        else { app(b, len, cap, "'", 1); app(b, len, cap, key->d, key->len); app(b, len, cap, "'", 1); }
        app(b, len, cap, ": ", 2);
        inspect(j, o->props[i].v, b, len, cap, depth + 1, false);
    }
    app(b, len, cap, " }", 2);
}

static val c_log(js_t *j, val self, val *a, int n, jobj *fn) {
    (void)self; (void)fn;
    int cap = 256, len = 0; char *b = kmalloc(cap); b[0] = 0;
    for (int i = 0; i < n; i++) { if (i) app(&b, &len, &cap, " ", 1); inspect(j, a[i], &b, &len, &cap, 0, true); }
    app(&b, &len, &cap, "\n", 1);
    if (j->host.print) j->host.print(j->host.ud, b, len);
    kfree(b);
    return UNDEF;
}

/* ---- JSON ---- */
typedef struct { js_t *j; char *b; int len, cap; val filtre; jobj *liste; jstr *pas; } js_json_t;
static void json_texte(js_json_t *s, jstr *t) {
    app(&s->b, &s->len, &s->cap, "\"", 1);
    for (int i = 0; i < t->len; i++) {
        char c = t->d[i]; char x[8];
        if (c == '"' || c == '\\') { x[0] = '\\'; x[1] = c; app(&s->b, &s->len, &s->cap, x, 2); }
        else if (c == '\n') app(&s->b, &s->len, &s->cap, "\\n", 2);
        else if (c == '\t') app(&s->b, &s->len, &s->cap, "\\t", 2);
        else if (c == '\r') app(&s->b, &s->len, &s->cap, "\\r", 2);
        else if ((uint8_t)c < 32) { snprintf(x, sizeof x, "\\u%04x", c); app(&s->b, &s->len, &s->cap, x, 6); }
        else app(&s->b, &s->len, &s->cap, &c, 1);
    }
    app(&s->b, &s->len, &s->cap, "\"", 1);
}
/* applique toJSON puis la fonction de remplacement ; faux si la valeur ne s'écrit pas */
static bool json_prete(js_json_t *s, val porteur, jstr *cle, val *v) {
    js_t *j = s->j;
    if (v->t == T_OBJ && !est_fonction(v->o)) {
        val t = get(j, *v, cstr(j, "toJSON"));
        if (appelable(t)) { val k = strv(cle); *v = call(j, t, *v, &k, 1); }
    }
    if (appelable(s->filtre)) { val a[2] = { strv(cle), *v }; *v = call(j, s->filtre, porteur, a, 2); }
    if (v->t == T_UNDEF || (v->t == T_OBJ && est_fonction(v->o)) || (v->t == T_STR && est_symbole(v->s))) return false;
    return true;
}
static void json_ligne(js_json_t *s, int depth) {
    if (!s->pas->len) return;
    app(&s->b, &s->len, &s->cap, "\n", 1);
    for (int i = 0; i < depth; i++) app(&s->b, &s->len, &s->cap, s->pas->d, s->pas->len);
}
static void json_out(js_json_t *s, val v, int depth) {
    js_t *j = s->j;
    if (s->len > 4000000) throw_err(j, "RangeError", "texte JSON trop grand");
    if (v.t == T_STR) { json_texte(s, v.s); return; }
    if (v.t == T_NUM && (v.n != v.n || v.n == 1.0 / 0.0 || v.n == -1.0 / 0.0)) { app(&s->b, &s->len, &s->cap, "null", 4); return; }
    if (v.t != T_OBJ) { jstr *t = to_str(j, v); app(&s->b, &s->len, &s->cap, t->d, t->len); return; }
    if (depth > 24) throw_err(j, "TypeError", "objet cyclique ou trop profond pour JSON");
    jobj *o = v.o;
    if (o->kind == O_ARR) {
        app(&s->b, &s->len, &s->cap, "[", 1);
        for (int i = 0; i < o->len; i++) {
            if (i) app(&s->b, &s->len, &s->cap, ",", 1);
            json_ligne(s, depth + 1);
            val x = o->items[i];
            char t[16]; num_to_str(i, t);
            if (json_prete(s, v, cstr(j, t), &x)) json_out(s, x, depth + 1); else app(&s->b, &s->len, &s->cap, "null", 4);
        }
        if (o->len) json_ligne(s, depth);
        app(&s->b, &s->len, &s->cap, "]", 1);
        return;
    }
    jobj *cles = s->liste ? s->liste : keys_arr(j, v, 0);
    app(&s->b, &s->len, &s->cap, "{", 1);
    int k = 0;
    for (int i = 0; i < cles->len; i++) {
        jstr *cle = to_str(j, cles->items[i]);
        if (s->liste && !own(o, cle)) continue;
        val x = get(j, v, cle);
        if (!json_prete(s, v, cle, &x)) continue;
        if (k++) app(&s->b, &s->len, &s->cap, ",", 1);
        json_ligne(s, depth + 1);
        json_texte(s, cle);
        app(&s->b, &s->len, &s->cap, ":", 1);
        if (s->pas->len) app(&s->b, &s->len, &s->cap, " ", 1);
        json_out(s, x, depth + 1);
    }
    if (k) json_ligne(s, depth);
    app(&s->b, &s->len, &s->cap, "}", 1);
}

static jobj *keys_arr(js_t *j, val o, int mode);
static val j_stringify(js_t *j, val self, val *a, int n, jobj *fn) {
    (void)self; (void)fn;
    js_json_t s = { j, 0, 0, 256, UNDEF, 0, cstr(j, "") };
    val filtre = ARG(1), pas = ARG(2), v = ARG(0);
    if (appelable(filtre)) s.filtre = filtre;
    else if (filtre.t == T_OBJ && filtre.o->kind == O_ARR) s.liste = filtre.o;
    if (pas.t == T_NUM) { int k = pas.n > 10 ? 10 : pas.n < 0 ? 0 : (int)pas.n; s.pas = mkstr(j, "          ", k); }
    else if (pas.t == T_STR) s.pas = pas.s->len > 10 ? mkstr(j, pas.s->d, 10) : pas.s;
    jobj *porteur = mkobj(j, j->obj_proto);
    setc(j, porteur, "", v);
    s.b = kmalloc(s.cap); s.b[0] = 0;
    val r = UNDEF;
    if (json_prete(&s, objv(porteur), cstr(j, ""), &v)) { json_out(&s, v, 0); r = strv(mkstr(j, s.b, s.len)); }
    kfree(s.b);
    return r;
}

typedef struct { js_t *j; const char *s; int p, n; } jp_t;
static void jws(jp_t *p) { while (p->p < p->n && (p->s[p->p] == ' ' || p->s[p->p] == '\n' || p->s[p->p] == '\t' || p->s[p->p] == '\r')) p->p++; }
static val jparse(jp_t *p, int depth) {
    jws(p);
    if (p->p >= p->n || depth > 100) throw_err(p->j, "SyntaxError", "JSON invalide");
    char c = p->s[p->p];
    if (c == '{') {
        p->p++; jobj *o = mkobj(p->j, p->j->obj_proto);
        jws(p); if (p->s[p->p] == '}') { p->p++; return objv(o); }
        for (;;) {
            jws(p); val k = jparse(p, depth + 1);
            if (k.t != T_STR) throw_err(p->j, "SyntaxError", "JSON : clé attendue");
            jws(p); if (p->s[p->p] != ':') throw_err(p->j, "SyntaxError", "JSON : « : » attendu"); p->p++;
            setprop(p->j, o, k.s, jparse(p, depth + 1));
            jws(p); if (p->s[p->p] == ',') { p->p++; continue; }
            if (p->s[p->p] == '}') { p->p++; return objv(o); }
            throw_err(p->j, "SyntaxError", "JSON invalide");
        }
    }
    if (c == '[') {
        p->p++; jobj *a = mkarr(p->j);
        jws(p); if (p->s[p->p] == ']') { p->p++; return objv(a); }
        for (;;) {
            arr_push(p->j, a, jparse(p, depth + 1));
            jws(p); if (p->s[p->p] == ',') { p->p++; continue; }
            if (p->s[p->p] == ']') { p->p++; return objv(a); }
            throw_err(p->j, "SyntaxError", "JSON invalide");
        }
    }
    if (c == '"') {
        lex_t L; memset(&L, 0, sizeof L); L.src = p->s; L.len = p->n; L.pos = p->p + 1;
        jstr *s = read_str(p->j, &L, '"', false, 0);
        p->p = L.pos;
        return strv(s);
    }
    if (!strncmp(p->s + p->p, "true", 4)) { p->p += 4; return boolv(1); }
    if (!strncmp(p->s + p->p, "false", 5)) { p->p += 5; return boolv(0); }
    if (!strncmp(p->s + p->p, "null", 4)) { p->p += 4; return NUL; }
    int st = p->p;
    while (p->p < p->n && (strchr_c("+-0123456789.eE", p->s[p->p]))) p->p++;
    if (st == p->p) throw_err(p->j, "SyntaxError", "JSON invalide");
    return num(str_to_num(p->s + st, p->p - st, true));
}

static jobj *keys_arr(js_t *j, val o, int mode);
/* la fonction de relecture de JSON.parse : des feuilles vers la racine */
static val j_revoir(js_t *j, val porteur, jstr *cle, val f, int prof) {
    val v = get(j, porteur, cle);
    if (v.t == T_OBJ && prof < 24) {
        jobj *cles = keys_arr(j, v, 0);
        for (int i = 0; i < cles->len; i++) {
            jstr *k = to_str(j, cles->items[i]);
            val x = j_revoir(j, v, k, f, prof + 1);
            if (x.t != T_UNDEF) put(j, v, k, x);
            else if (v.o->kind == O_OBJ) { prop_t *p = own(v.o, k); if (p) { int q = p - v.o->props; memmove(v.o->props + q, v.o->props + q + 1, (v.o->np - q - 1) * sizeof(prop_t)); v.o->np--; } }
        }
    }
    val a[2] = { strv(cle), v };
    return call(j, f, porteur, a, 2);
}
static val j_parse_brut(js_t *j, val self, val *a, int n, jobj *fn);
static val j_parse(js_t *j, val self, val *a, int n, jobj *fn) {
    val v = j_parse_brut(j, self, a, n, fn);
    if (!appelable(ARG(1))) return v;
    jobj *porteur = mkobj(j, j->obj_proto);
    setc(j, porteur, "", v);
    return j_revoir(j, objv(porteur), cstr(j, ""), ARG(1), 0);
}
static val j_parse_brut(js_t *j, val self, val *a, int n, jobj *fn) {
    (void)self; (void)fn;
    jstr *s = to_str(j, ARG(0));
    jp_t p = { j, s->d, 0, s->len };
    val v = jparse(&p, 0);
    jws(&p);
    if (p.p != p.n) throw_err(j, "SyntaxError", "JSON : caractères en trop");
    return v;
}

/* ---- fonctions globales ---- */
static val g_parseInt(js_t *j, val self, val *a, int n, jobj *fn) {
    (void)self; (void)fn;
    jstr *s = to_str(j, ARG(0));
    int radix = ARG(1).t == T_UNDEF ? 10 : (int)to_num(j, ARG(1));
    int i = 0; while (i < s->len && (s->d[i] == ' ' || s->d[i] == '\n' || s->d[i] == '\t')) i++;
    double sign = 1;
    if (i < s->len && (s->d[i] == '-' || s->d[i] == '+')) { if (s->d[i] == '-') sign = -1; i++; }
    if ((radix == 16 || ARG(1).t == T_UNDEF) && i + 1 < s->len && s->d[i] == '0' && (s->d[i + 1] | 32) == 'x') { radix = 16; i += 2; }
    if (radix < 2 || radix > 36) radix = 10;
    double v = 0; int st = i;
    for (; i < s->len; i++) {
        int c = s->d[i] | 32, d = c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'z' ? c - 'a' + 10 : 99;
        if (d >= radix) break;
        v = v * radix + d;
    }
    return num(i == st ? 0.0 / 0.0 : sign * v);
}
static val g_parseFloat(js_t *j, val self, val *a, int n, jobj *fn) {
    (void)self; (void)fn;
    jstr *s = to_str(j, ARG(0));
    int e = 0; while (e < s->len && strchr_c(" \t\n+-0123456789.eEInfity", s->d[e])) e++;
    while (e > 0) { double v = str_to_num(s->d, e, true); if (v == v) return num(v); e--; }
    return num(0.0 / 0.0);
}
static val g_encodeURI(js_t *j, val self, val *a, int n, jobj *fn) {
    (void)self; (void)fn;
    jstr *s = to_str(j, ARG(0));
    static const char hex[] = "0123456789ABCDEF";
    char *b = kmalloc(s->len * 3 + 1); int k = 0;
    for (int i = 0; i < s->len; i++) {
        uint8_t c = s->d[i];
        if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || strchr_c("-_.!~*'()", c)) b[k++] = c;
        else { b[k++] = '%'; b[k++] = hex[c >> 4]; b[k++] = hex[c & 15]; }
    }
    jstr *r = mkstr(j, b, k); kfree(b);
    return strv(r);
}
static val g_decodeURI(js_t *j, val self, val *a, int n, jobj *fn) {
    (void)self; (void)fn;
    jstr *s = to_str(j, ARG(0));
    char *b = kmalloc(s->len + 1); int k = 0;
    for (int i = 0; i < s->len; i++) {
        if (s->d[i] == '%' && i + 2 < s->len && hexv(s->d[i + 1]) >= 0 && hexv(s->d[i + 2]) >= 0) { b[k++] = hexv(s->d[i + 1]) * 16 + hexv(s->d[i + 2]); i += 2; }
        else b[k++] = s->d[i];
    }
    jstr *r = mkstr(j, b, k); kfree(b);
    return strv(r);
}
static val g_isNaN(js_t *j, val self, val *a, int n, jobj *fn) { (void)self; (void)fn; double v = to_num(j, ARG(0)); return boolv(v != v); }
static val g_isFinite(js_t *j, val self, val *a, int n, jobj *fn) { (void)self; (void)fn; double v = to_num(j, ARG(0)); return boolv(v == v && v != 1.0 / 0.0 && v != -1.0 / 0.0); }
static val g_String(js_t *j, val self, val *a, int n, jobj *fn) { (void)self; (void)fn; return strv(n ? to_str(j, a[0]) : cstr(j, "")); }
static val g_Number(js_t *j, val self, val *a, int n, jobj *fn) { (void)self; (void)fn; return num(n ? to_num(j, a[0]) : 0); }
static val g_Boolean(js_t *j, val self, val *a, int n, jobj *fn) { (void)self; (void)fn; return boolv(truthy(ARG(0))); }
static val g_alert(js_t *j, val self, val *a, int n, jobj *fn) {
    (void)self; (void)fn;
    if (j->host.alert) j->host.alert(j->host.ud, to_str(j, ARG(0))->d);
    return UNDEF;
}
static val g_isArray(js_t *j, val self, val *a, int n, jobj *fn) { (void)j; (void)self; (void)fn; return boolv(ARG(0).t == T_OBJ && ARG(0).o->kind == O_ARR); }
static val g_Array(js_t *j, val self, val *a, int n, jobj *fn) {
    (void)self; (void)fn;
    jobj *r = mkarr(j);
    if (n == 1 && a[0].t == T_NUM) { int k = (int)a[0].n; if (k < 0 || k > 10000000) throw_err(j, "RangeError", "taille de tableau invalide"); for (int i = 0; i < k; i++) arr_push(j, r, UNDEF); }
    else for (int i = 0; i < n; i++) arr_push(j, r, a[i]);
    return objv(r);
}
static val g_from(js_t *j, val self, val *a, int n, jobj *fn) {
    (void)self; (void)fn;
    jobj *r = mkarr(j);
    val src = ARG(0);
    if (src.t == T_OBJ && src.o->kind != O_ARR) {
        val l = get(j, src, cstr(j, "length"));
        for (int i = 0; i < (int)to_num(j, l) && i < 10000000; i++) { char t[16]; num_to_str(i, t); arr_push(j, r, get(j, src, cstr(j, t))); }
    } else if (src.t != T_UNDEF && src.t != T_NULL) spread_into(j, r, src);
    if (ARG(1).t == T_OBJ) for (int i = 0; i < r->len; i++) { val args[2] = { r->items[i], num(i) }; r->items[i] = call(j, ARG(1), UNDEF, args, 2); }
    return objv(r);
}
static val g_of(js_t *j, val self, val *a, int n, jobj *fn) { (void)self; (void)fn; jobj *r = mkarr(j); for (int i = 0; i < n; i++) arr_push(j, r, a[i]); return objv(r); }

static val g_error(js_t *j, val self, val *a, int n, jobj *fn) {
    prop_t *pp = own(fn, cstr(j, "prototype"));
    bool fille = self.t == T_OBJ && self.o != j->window;       /* super() dans « class E extends Error » */
    jobj *o = fille ? self.o : mkobj(j, pp && pp->v.t == T_OBJ ? pp->v.o : j->obj_proto);
    jstr *m = n && a[0].t != T_UNDEF ? to_str(j, a[0]) : cstr(j, "");
    if (n && a[0].t != T_UNDEF) setc(j, o, "message", strv(m));
    setc(j, o, "stack", strv(concat(j, concat(j, fn->data[0].s, cstr(j, ": ")), m)));
    if (n > 1 && a[1].t == T_OBJ) { val c = get(j, a[1], cstr(j, "cause")); if (c.t != T_UNDEF) setc(j, o, "cause", c); }
    return objv(o);
}

static val g_now(js_t *j, val self, val *a, int n, jobj *fn) { (void)j; (void)self; (void)a; (void)n; (void)fn; return num(1765000000000.0 + ticks * 10.0); }

/* ---- Object ---- */
static jobj *keys_arr(js_t *j, val o, int mode) {      /* 0 clés, 1 valeurs, 2 paires */
    jobj *r = mkarr(j);
    if (o.t == T_OBJ && o.o->kind == O_PROXY) o = o.o->data[0];
    if (o.t != T_OBJ) return r;
    char t[16];
    if (o.o->kind == O_ARR)
        for (int i = 0; i < o.o->len; i++) {
            num_to_str(i, t);
            val k = strv(cstr(j, t));
            if (mode == 0) arr_push(j, r, k); else if (mode == 1) arr_push(j, r, o.o->items[i]);
            else { jobj *p = mkarr(j); arr_push(j, p, k); arr_push(j, p, o.o->items[i]); arr_push(j, r, objv(p)); }
        }
    for (int i = 0; i < o.o->np; i++) {
        prop_t *p = &o.o->props[i];
        if (p->k->d[0] == 1 || (est_fonction(o.o) && (streq(p->k, "name") || streq(p->k, "prototype")))) continue;
        jstr *cle = p->k;
        if (mode == 0) { arr_push(j, r, strv(cle)); continue; }
        val v = get(j, o, cle);
        if (mode == 1) arr_push(j, r, v);
        else { jobj *q = mkarr(j); arr_push(j, q, strv(cle)); arr_push(j, q, v); arr_push(j, r, objv(q)); }
    }
    return r;
}
static val o_keys(js_t *j, val self, val *a, int n, jobj *fn) { (void)self; return objv(keys_arr(j, ARG(0), (int)fn->data[0].n)); }
static val o_assign(js_t *j, val self, val *a, int n, jobj *fn) {
    (void)self; (void)fn;
    val t = ARG(0);
    for (int i = 1; i < n; i++) {
        if (a[i].t != T_OBJ) continue;
        jobj *k = keys_arr(j, a[i], 2);
        for (int q = 0; q < k->len; q++) put(j, t, k->items[q].o->items[0].s, k->items[q].o->items[1]);
    }
    return t;
}
/* Object(x) : un objet reste lui-même ; rien donne un objet neuf ; un texte ou un nombre est rendu tel quel */
static val g_Object(js_t *j, val self, val *a, int n, jobj *fn) {
    (void)self; (void)fn;
    val v = ARG(0);
    return v.t == T_UNDEF || v.t == T_NULL ? objv(mkobj(j, j->obj_proto)) : v;
}
static val o_descripteur(js_t *j, val self, val *a, int n, jobj *fn) {
    (void)self; (void)fn;
    if (ARG(0).t == T_UNDEF || ARG(0).t == T_NULL) throw_err(j, "TypeError", "getOwnPropertyDescriptor de rien");
    jstr *k = to_str(j, ARG(1));
    jobj *o = ARG(0).t == T_OBJ ? ARG(0).o : 0;
    prop_t *p = o ? own(o, k) : 0;
    val valeur = UNDEF;
    if (!p) {
        int idx;
        if (ARG(0).t == T_STR && (streq(k, "length") || index_of(k, &idx))) valeur = get(j, a[0], k);
        else if (o && o->kind == O_ARR && (streq(k, "length") || (index_of(k, &idx) && idx < o->len))) valeur = get(j, a[0], k);
        else if (o && o == j->window && lookup(j->global, k)) valeur = get(j, a[0], k);
        else if (o && o->kind == O_FUNC && streq(k, "prototype")) valeur = get(j, a[0], k);
        else return UNDEF;
    }
    jobj *r = mkobj(j, j->obj_proto);
    if (p && p->v.t == T_OBJ && p->v.o->kind == O_ACC) { setc(j, r, "get", p->v.o->data[0]); setc(j, r, "set", p->v.o->data[1]); }
    else { setc(j, r, "value", p ? p->v : valeur); setc(j, r, "writable", boolv(1)); }
    setc(j, r, "enumerable", boolv(1)); setc(j, r, "configurable", boolv(1));
    return objv(r);
}
static val o_create(js_t *j, val self, val *a, int n, jobj *fn) { (void)self; (void)fn; return objv(mkobj(j, ARG(0).t == T_OBJ ? ARG(0).o : 0)); }
static val o_freeze(js_t *j, val self, val *a, int n, jobj *fn) { (void)j; (void)self; (void)fn; return ARG(0); }
static val o_getproto(js_t *j, val self, val *a, int n, jobj *fn) { (void)self; (void)fn; return ARG(0).t == T_OBJ && ARG(0).o->proto ? objv(ARG(0).o->proto) : NUL; }
static val o_setproto(js_t *j, val self, val *a, int n, jobj *fn) { (void)j; (void)self; (void)fn; if (ARG(0).t == T_OBJ) ARG(0).o->proto = ARG(1).t == T_OBJ ? ARG(1).o : 0; return ARG(0); }
static val o_defprop(js_t *j, val self, val *a, int n, jobj *fn) {
    (void)self; (void)fn;
    if (ARG(0).t != T_OBJ || ARG(2).t != T_OBJ) return ARG(0);
    val v = get(j, ARG(2), cstr(j, "value")), g = get(j, ARG(2), cstr(j, "get")), s = get(j, ARG(2), cstr(j, "set"));
    jstr *k = to_str(j, ARG(1));
    jobj *o = ARG(0).o;
    if (appelable(g) || appelable(s)) definir_acces(j, o, k, g, s);
    else if (o->kind == O_ARR || o == j->window || o->kind == O_PROXY) put(j, ARG(0), k, v);
    else setprop(j, o, k, v);
    return ARG(0);
}
static val o_hasown(js_t *j, val self, val *a, int n, jobj *fn) {
    (void)fn;
    if (self.t != T_OBJ) return boolv(false);
    jstr *k = to_str(j, ARG(0)); int idx;
    if (self.o->kind == O_ARR && index_of(k, &idx)) return boolv(idx < self.o->len);
    return boolv(own(self.o, k) != 0);
}
static val o_tostring(js_t *j, val self, val *a, int n, jobj *fn) {
    (void)a; (void)n; (void)fn;
    return strv(cstr(j, self.t == T_OBJ && est_fonction(self.o) ? "function () { [code] }" : "[object Object]"));
}
/* Object.prototype.toString.call(x) : sert aux pages à reconnaître le type */
static val o_classe(js_t *j, val self, val *a, int n, jobj *fn) {
    (void)fn;
    val v = ARG(0);
    const char *t = "Object";
    (void)self;
    if (v.t == T_UNDEF) t = "Undefined";
    else if (v.t == T_NULL) t = "Null";
    else if (v.t == T_NUM) t = "Number";
    else if (v.t == T_BOOL) t = "Boolean";
    else if (v.t == T_STR) t = est_symbole(v.s) ? "Symbol" : "String";
    else if (v.o->kind == O_ARR) t = "Array";
    else if (est_fonction(v.o)) t = "Function";
    else if (v.o->proto == j->re_proto) t = "RegExp";
    else if (own(v.o, cstr(j, "_t"))) t = "Date";
    else if (own(v.o, cstr(j, "stack"))) t = "Error";
    char m[40];
    snprintf(m, sizeof m, "[object %s]", t);
    return strv(cstr(j, m));
}

/* ---- Function.prototype ---- */
static val f_call(js_t *j, val self, val *a, int n, jobj *fn) { (void)fn; return call(j, self, ARG(0), n > 1 ? a + 1 : 0, n > 1 ? n - 1 : 0); }
static val f_apply(js_t *j, val self, val *a, int n, jobj *fn) {
    (void)fn;
    val arr = ARG(1);
    if (arr.t == T_OBJ && arr.o->kind == O_ARR) return call(j, self, ARG(0), arr.o->items, arr.o->len);
    return call(j, self, ARG(0), 0, 0);
}
static val f_bound(js_t *j, val self, val *a, int n, jobj *fn) {
    (void)self;
    jobj *pre = fn->data[1].o;
    int total = pre->len - 1 + n;
    val *args = alloc(j, (total + 1) * sizeof(val));
    for (int i = 1; i < pre->len; i++) args[i - 1] = pre->items[i];
    for (int i = 0; i < n; i++) args[pre->len - 1 + i] = a[i];
    return call(j, fn->data[0], pre->items[0], args, total);
}
static val f_bind(js_t *j, val self, val *a, int n, jobj *fn) {
    (void)fn;
    jobj *b = mknative(j, f_bound);
    jobj *pre = mkarr(j);
    arr_push(j, pre, ARG(0));
    for (int i = 1; i < n; i++) arr_push(j, pre, a[i]);
    b->data[0] = self; b->data[1] = objv(pre);
    return objv(b);
}

/* ---- Array.prototype ---- */
static jobj *this_arr(js_t *j, val self) {
    if (self.t == T_OBJ && self.o->kind == O_ARR) return self.o;
    jobj *r = mkarr(j);                                      /* « Array.prototype.x.call(presque un tableau) » : sur une copie */
    if (self.t == T_STR) spread_into(j, r, self);
    else if (self.t == T_OBJ) {
        int l = (int)to_num(j, get(j, self, cstr(j, "length")));
        for (int i = 0; i < l && i < 100000; i++) { char t[16]; num_to_str(i, t); arr_push(j, r, get(j, self, cstr(j, t))); }
    } else throw_err(j, "TypeError", "méthode de tableau appelée sur rien");
    return r;
}
static int rel_index(double v, int len) { int i = (int)v; if (v != v) i = 0; if (i < 0) { i += len; if (i < 0) i = 0; } if (i > len) i = len; return i; }

/* « Array.prototype.push.call(objet, x) » : jQuery s'en sert partout ; le résultat doit revenir dans l'objet */
static void rendre_tableau(js_t *j, val self, jobj *r, int avant) {
    if (self.t != T_OBJ || self.o->kind == O_ARR) return;
    char t[16];
    for (int i = 0; i < r->len; i++) { num_to_str(i, t); put(j, self, cstr(j, t), r->items[i]); }
    for (int i = r->len; i < avant; i++) {
        num_to_str(i, t);
        prop_t *p = own(self.o, cstr(j, t));
        if (p) { int q = p - self.o->props; memmove(self.o->props + q, self.o->props + q + 1, (self.o->np - q - 1) * sizeof(prop_t)); self.o->np--; }
    }
    put(j, self, cstr(j, "length"), num(r->len));
}
static val a_push(js_t *j, val self, val *a, int n, jobj *fn) {
    (void)fn;
    if (self.t == T_OBJ && self.o->kind != O_ARR && !est_fonction(self.o)) {      /* sans recopier tout l'objet */
        double l = to_num(j, get(j, self, cstr(j, "length")));
        int k = l > 0 && l < 1e7 ? (int)l : 0;
        char t[16];
        for (int i = 0; i < n; i++) { num_to_str(k, t); put(j, self, cstr(j, t), a[i]); k++; }
        put(j, self, cstr(j, "length"), num(k));
        return num(k);
    }
    jobj *r = this_arr(j, self);
    for (int i = 0; i < n; i++) arr_push(j, r, a[i]);
    return num(r->len);
}
static val a_pop(js_t *j, val self, val *a, int n, jobj *fn) { (void)a; (void)n; (void)fn; jobj *r = this_arr(j, self); int av = r->len; val v = r->len ? r->items[--r->len] : UNDEF; rendre_tableau(j, self, r, av); return v; }
static val a_shift(js_t *j, val self, val *a, int n, jobj *fn) {
    (void)a; (void)n; (void)fn; jobj *r = this_arr(j, self);
    if (!r->len) return UNDEF;
    int av = r->len;
    val v = r->items[0]; memmove(r->items, r->items + 1, (r->len - 1) * sizeof(val)); r->len--; rendre_tableau(j, self, r, av); return v;
}
static val a_unshift(js_t *j, val self, val *a, int n, jobj *fn) {
    (void)fn; jobj *r = this_arr(j, self);
    for (int i = 0; i < n; i++) arr_push(j, r, UNDEF);
    memmove(r->items + n, r->items, (r->len - n) * sizeof(val));
    for (int i = 0; i < n; i++) r->items[i] = a[i];
    rendre_tableau(j, self, r, r->len);
    return num(r->len);
}
static val a_slice(js_t *j, val self, val *a, int n, jobj *fn) {
    (void)fn; jobj *r = this_arr(j, self), *o = mkarr(j);
    int s = rel_index(to_num(j, ARG(0)), r->len), e = ARG(1).t == T_UNDEF ? r->len : rel_index(to_num(j, ARG(1)), r->len);
    for (int i = s; i < e; i++) arr_push(j, o, r->items[i]);
    return objv(o);
}
static val a_splice(js_t *j, val self, val *a, int n, jobj *fn) {
    (void)fn; jobj *r = this_arr(j, self), *o = mkarr(j);
    int s = rel_index(to_num(j, ARG(0)), r->len);
    int av = r->len;
    int dc = n < 2 ? r->len - s : (int)to_num(j, a[1]);
    if (dc < 0) dc = 0;
    if (s + dc > r->len) dc = r->len - s;
    for (int i = 0; i < dc; i++) arr_push(j, o, r->items[s + i]);
    int ins = n > 2 ? n - 2 : 0;
    jobj *tail = mkarr(j);
    for (int i = s + dc; i < r->len; i++) arr_push(j, tail, r->items[i]);
    r->len = s;
    for (int i = 0; i < ins; i++) arr_push(j, r, a[2 + i]);
    for (int i = 0; i < tail->len; i++) arr_push(j, r, tail->items[i]);
    rendre_tableau(j, self, r, av);
    return objv(o);
}
static val a_concat(js_t *j, val self, val *a, int n, jobj *fn) {
    (void)fn; jobj *o = mkarr(j); spread_into(j, o, self);
    for (int i = 0; i < n; i++) { if (a[i].t == T_OBJ && a[i].o->kind == O_ARR) spread_into(j, o, a[i]); else arr_push(j, o, a[i]); }
    return objv(o);
}
static jstr *arr_join(js_t *j, jobj *a, jstr *sep) {
    if (j->depth > 60) return cstr(j, "");
    j->depth++;
    jstr *s = cstr(j, "");
    for (int i = 0; i < a->len; i++) {
        if (i) s = concat(j, s, sep);
        if (a->items[i].t != T_UNDEF && a->items[i].t != T_NULL) s = concat(j, s, to_str(j, a->items[i]));
    }
    j->depth--;
    return s;
}
static val a_join(js_t *j, val self, val *a, int n, jobj *fn) { (void)fn; return strv(arr_join(j, this_arr(j, self), ARG(0).t == T_UNDEF ? cstr(j, ",") : to_str(j, ARG(0)))); }
static val a_indexOf(js_t *j, val self, val *a, int n, jobj *fn) {
    jobj *r = this_arr(j, self);
    for (int i = n > 1 ? rel_index(to_num(j, a[1]), r->len) : 0; i < r->len; i++)
        if (fn->data[0].n ? (strict_eq(r->items[i], ARG(0)) || (r->items[i].t == T_NUM && ARG(0).t == T_NUM && r->items[i].n != r->items[i].n && ARG(0).n != ARG(0).n)) : strict_eq(r->items[i], ARG(0)))
            return fn->data[0].n ? boolv(true) : num(i);
    return fn->data[0].n ? boolv(false) : num(-1);
}
static val a_reverse(js_t *j, val self, val *a, int n, jobj *fn) {
    (void)a; (void)n; (void)fn; jobj *r = this_arr(j, self);
    for (int i = 0; i < r->len / 2; i++) { val t = r->items[i]; r->items[i] = r->items[r->len - 1 - i]; r->items[r->len - 1 - i] = t; }
    rendre_tableau(j, self, r, r->len);
    return self;
}
/* map, filter, forEach, find, findIndex, some, every */
static val a_iter(js_t *j, val self, val *a, int n, jobj *fn) {
    jobj *r = this_arr(j, self), *o = mkarr(j);
    int mode = (int)fn->data[0].n;
    val f = ARG(0);
    if (f.t != T_OBJ) throw_err(j, "TypeError", "une fonction est attendue");
    int len = r->len;
    for (int i = 0; i < len && i < r->len; i++) {
        val args[3] = { r->items[i], num(i), self };
        val v = call(j, f, ARG(1), args, 3);
        switch (mode) {
        case 0: arr_push(j, o, v); break;
        case 1: if (truthy(v)) arr_push(j, o, r->items[i]); break;
        case 3: if (truthy(v)) return r->items[i]; break;
        case 4: if (truthy(v)) return num(i); break;
        case 5: if (truthy(v)) return boolv(true); break;
        case 6: if (!truthy(v)) return boolv(false); break;
        }
    }
    switch (mode) { case 0: case 1: return objv(o); case 3: return UNDEF; case 4: return num(-1); case 5: return boolv(false); case 6: return boolv(true); }
    return UNDEF;
}
static val a_reduce(js_t *j, val self, val *a, int n, jobj *fn) {
    (void)fn; jobj *r = this_arr(j, self);
    int i = 0; val acc;
    if (n > 1) acc = a[1];
    else { if (!r->len) throw_err(j, "TypeError", "reduce sur un tableau vide"); acc = r->items[i++]; }
    for (; i < r->len; i++) { val args[4] = { acc, r->items[i], num(i), self }; acc = call(j, ARG(0), UNDEF, args, 4); }
    return acc;
}
static int sort_cmp(js_t *j, val f, val x, val y) {
    if (x.t == T_UNDEF) return y.t == T_UNDEF ? 0 : 1;
    if (y.t == T_UNDEF) return -1;
    if (f.t == T_OBJ) { val args[2] = { x, y }; double r = to_num(j, call(j, f, UNDEF, args, 2)); return r < 0 ? -1 : r > 0 ? 1 : 0; }
    return cmp_str(to_str(j, x), to_str(j, y));
}
static val a_sort(js_t *j, val self, val *a, int n, jobj *fn) {
    (void)fn; jobj *r = this_arr(j, self);
    val *tmp = alloc(j, (r->len + 1) * sizeof(val));
    for (int w = 1; w < r->len; w *= 2)                      /* tri fusion stable */
        for (int lo = 0; lo < r->len - w; lo += 2 * w) {
            int mid = lo + w, hi = lo + 2 * w < r->len ? lo + 2 * w : r->len, x = lo, y = mid, k = lo;
            while (x < mid && y < hi) tmp[k++] = sort_cmp(j, ARG(0), r->items[y], r->items[x]) < 0 ? r->items[y++] : r->items[x++];
            while (x < mid) tmp[k++] = r->items[x++];
            while (y < hi) tmp[k++] = r->items[y++];
            memcpy(r->items + lo, tmp + lo, (hi - lo) * sizeof(val));
        }
    rendre_tableau(j, self, r, r->len);
    return self;
}
static val a_fill(js_t *j, val self, val *a, int n, jobj *fn) { (void)fn; jobj *r = this_arr(j, self); for (int i = 0; i < r->len; i++) r->items[i] = ARG(0); return self; }
static val a_flat(js_t *j, val self, val *a, int n, jobj *fn) {
    (void)a; (void)n; (void)fn; jobj *r = this_arr(j, self), *o = mkarr(j);
    for (int i = 0; i < r->len; i++) { if (r->items[i].t == T_OBJ && r->items[i].o->kind == O_ARR) spread_into(j, o, r->items[i]); else arr_push(j, o, r->items[i]); }
    return objv(o);
}
static val a_keys(js_t *j, val self, val *a, int n, jobj *fn) {
    (void)a; (void)n; jobj *r = this_arr(j, self), *o = mkarr(j);
    for (int i = 0; i < r->len; i++) {
        if (fn->data[0].n == 0) arr_push(j, o, num(i));
        else { jobj *p = mkarr(j); arr_push(j, p, num(i)); arr_push(j, p, r->items[i]); arr_push(j, o, objv(p)); }
    }
    return objv(o);
}

/* ---- expressions régulières ---- */
static int byte_to_idx(jstr *s, int b);
static bool est_regex(js_t *j, val v) { return v.t == T_OBJ && v.o->proto == j->re_proto; }
static val new_regex(js_t *j, jstr *source, jstr *options) {
    jobj *o = mkobj(j, j->re_proto);
    bool g = false, i = false, m = false, y = false;
    for (int k = 0; k < options->len; k++) {
        char c = options->d[k];
        if (c == 'g') g = true; else if (c == 'i') i = true; else if (c == 'm') m = true; else if (c == 'y') y = true;
    }
    setc(j, o, "source", strv(source));
    setc(j, o, "flags", strv(options));
    setc(j, o, "global", boolv(g));
    setc(j, o, "ignoreCase", boolv(i));
    setc(j, o, "multiline", boolv(m));
    setc(j, o, "sticky", boolv(y));
    setc(j, o, "lastIndex", num(0));
    return objv(o);
}
static const regex_t *motif_de(js_t *j, val re) {
    jstr *src = to_str(j, get(j, re, cstr(j, "source"))), *opt = to_str(j, get(j, re, cstr(j, "flags")));
    int o = 0;
    for (int k = 0; k < opt->len; k++) o |= opt->d[k] == 'i' ? RE_I : opt->d[k] == 'm' ? RE_M : opt->d[k] == 's' ? RE_S : 0;
    const regex_t *r = re_compiler(src->d, src->len, o);
    if (!r) throw_err(j, "SyntaxError", "expression régulière non comprise");
    j->re_courant = r;
    return r;
}
static bool drapeau(js_t *j, val re, const char *nom) { return truthy(get(j, re, cstr(j, nom))); }
static int octet_de(jstr *s, int idx) { return idx <= 0 ? 0 : uoff(s, idx); }

/* une recherche : le tableau des captures, avec index et input, ou null */
static val re_resultat(js_t *j, jstr *s, const int *caps, int groupes) {
    jobj *a = mkarr(j);
    for (int g = 0; g < groupes; g++)
        arr_push(j, a, caps[2 * g] >= 0 && caps[2 * g + 1] >= caps[2 * g] ? strv(mkstr(j, s->d + caps[2 * g], caps[2 * g + 1] - caps[2 * g])) : UNDEF);
    setc(j, a, "index", num(byte_to_idx(s, caps[0])));
    setc(j, a, "input", strv(s));
    val noms = UNDEF;
    for (int g = 1; g < groupes; g++) {
        const char *nom; int l;
        if (!re_nom(j->re_courant, g, &nom, &l)) continue;
        if (noms.t == T_UNDEF) noms = objv(mkobj(j, j->obj_proto));
        put(j, noms, mkstr(j, nom, l), a->items[g]);
    }
    setc(j, a, "groups", noms);
    return objv(a);
}
static val re_exec_js(js_t *j, val re, jstr *s) {
    const regex_t *r = motif_de(j, re);
    bool suivi = drapeau(j, re, "global") || drapeau(j, re, "sticky");
    int depuis = 0, caps[RE_GROUPES * 2];
    if (suivi) {
        int i = (int)to_num(j, get(j, re, cstr(j, "lastIndex")));
        if (i > ulen(s)) { put(j, re, cstr(j, "lastIndex"), num(0)); return NUL; }
        depuis = octet_de(s, i);
    }
    if (!re_chercher(r, s->d, s->len, depuis, drapeau(j, re, "sticky"), caps)) {
        if (suivi) put(j, re, cstr(j, "lastIndex"), num(0));
        return NUL;
    }
    if (suivi) put(j, re, cstr(j, "lastIndex"), num(byte_to_idx(s, caps[1])));
    return re_resultat(j, s, caps, re_groupes(r));
}
static val r_method(js_t *j, val self, val *a, int n, jobj *fn) {
    int op = (int)fn->data[0].n;
    if (!est_regex(j, self)) return UNDEF;
    jstr *s = to_str(j, n ? a[0] : UNDEF);
    if (op == 0) return boolv(re_exec_js(j, self, s).t == T_OBJ);       /* test */
    if (op == 1) return re_exec_js(j, self, s);                          /* exec */
    jstr *r = concat(j, cstr(j, "/"), to_str(j, get(j, self, cstr(j, "source"))));      /* toString */
    return strv(concat(j, concat(j, r, cstr(j, "/")), to_str(j, get(j, self, cstr(j, "flags")))));
}
static val g_RegExp(js_t *j, val self, val *a, int n, jobj *fn) {
    (void)self; (void)fn;
    jstr *src, *opt = n > 1 && a[1].t != T_UNDEF ? to_str(j, a[1]) : cstr(j, "");
    if (n && est_regex(j, a[0])) {
        src = to_str(j, get(j, a[0], cstr(j, "source")));
        if (n < 2) opt = to_str(j, get(j, a[0], cstr(j, "flags")));
    } else src = n && a[0].t != T_UNDEF ? to_str(j, a[0]) : cstr(j, "(?:)");
    val re = new_regex(j, src, opt);
    motif_de(j, re);                                                     /* un motif faux se signale tout de suite */
    return re;
}

/* remplace « $1 », « $& »... dans le texte de remplacement */
static jstr *re_modele(js_t *j, jstr *m, jstr *s, const int *caps, int groupes) {
    jstr *r = cstr(j, "");
    int debut = 0;
    for (int i = 0; i + 1 < m->len; i++) {
        if (m->d[i] != '$') continue;
        char c = m->d[i + 1];
        jstr *x = 0;
        if (c == '$') x = cstr(j, "$");
        else if (c == '&') x = mkstr(j, s->d + caps[0], caps[1] - caps[0]);
        else if (c == '<') {                                                   /* $<nom> */
            int f = i + 2;
            while (f < m->len && m->d[f] != '>') f++;
            for (int g = 1; g < groupes && f < m->len; g++) {
                const char *nom; int l;
                if (re_nom(j->re_courant, g, &nom, &l) && l == f - i - 2 && !memcmp(nom, m->d + i + 2, l)) {
                    x = caps[2 * g] >= 0 ? mkstr(j, s->d + caps[2 * g], caps[2 * g + 1] - caps[2 * g]) : cstr(j, "");
                    r = concat(j, concat(j, r, mkstr(j, m->d + debut, i - debut)), x);
                    i = f; debut = f + 1;
                    break;
                }
            }
            continue;
        }
        else if (c >= '1' && c <= '9' && c - '0' < groupes) {
            int g = c - '0';
            x = caps[2 * g] >= 0 ? mkstr(j, s->d + caps[2 * g], caps[2 * g + 1] - caps[2 * g]) : cstr(j, "");
        }
        if (!x) continue;
        r = concat(j, concat(j, r, mkstr(j, m->d + debut, i - debut)), x);
        i++;
        debut = i + 1;
    }
    return concat(j, r, mkstr(j, m->d + debut, m->len - debut));
}

/* replace, split, match, matchAll, search avec une expression régulière */
static val re_chaine(js_t *j, jstr *s, val re, int op, val arg2) {
    const regex_t *r = motif_de(j, re);
    int caps[RE_GROUPES * 2], groupes = re_groupes(r);
    bool global = drapeau(j, re, "global");
    if (op == 30) {                                                       /* search */
        return num(re_chercher(r, s->d, s->len, 0, false, caps) ? byte_to_idx(s, caps[0]) : -1);
    }
    if (op == 31 && !global) {                                            /* match, une seule fois */
        return re_chercher(r, s->d, s->len, 0, false, caps) ? re_resultat(j, s, caps, groupes) : NUL;
    }
    jobj *liste = mkarr(j);
    jstr *sortie = cstr(j, "");
    int pos = 0, fait = 0, limite = op == 15 && arg2.t != T_UNDEF ? (int)to_num(j, arg2) : 1 << 30;
    for (int essai = pos, tours = 0; essai <= s->len && tours < 20000; tours++) {
        r = motif_de(j, re);                                              /* une fonction de remplacement a pu en compiler d'autres */
        if (!re_chercher(r, s->d, s->len, essai, false, caps)) break;
        int d = caps[0], f = caps[1];
        int suivant = f > d ? f : f + 1;                                  /* une correspondance vide avance quand même */
        while (suivant < s->len && ((uint8_t)s->d[suivant] & 0xC0) == 0x80) suivant++;
        essai = suivant;
        if (op == 15) {                                                   /* split */
            if (f == d && (d == 0 || d >= s->len)) continue;
            if (liste->len >= limite) break;
            arr_push(j, liste, strv(mkstr(j, s->d + pos, d - pos)));
            for (int g = 1; g < groupes && liste->len < limite; g++)
                arr_push(j, liste, caps[2 * g] >= 0 ? strv(mkstr(j, s->d + caps[2 * g], caps[2 * g + 1] - caps[2 * g])) : UNDEF);
            pos = f;
        } else if (op == 31) arr_push(j, liste, strv(mkstr(j, s->d + d, f - d)));
        else if (op == 32) arr_push(j, liste, re_resultat(j, s, caps, groupes));
        else {                                                            /* replace */
            sortie = concat(j, sortie, mkstr(j, s->d + pos, d - pos));
            jstr *par;
            if (arg2.t == T_OBJ && arg2.o->kind != O_ARR && !est_regex(j, arg2)) {
                val args[RE_GROUPES + 2];
                int na = 0;
                for (int g = 0; g < groupes; g++)
                    args[na++] = caps[2 * g] >= 0 ? strv(mkstr(j, s->d + caps[2 * g], caps[2 * g + 1] - caps[2 * g])) : UNDEF;
                args[na++] = num(byte_to_idx(s, d));
                args[na++] = strv(s);
                par = to_str(j, call(j, arg2, UNDEF, args, na));
            } else par = re_modele(j, to_str(j, arg2), s, caps, groupes);
            sortie = concat(j, sortie, par);
            pos = f;
            fait++;
            if (!global) break;
        }
    }
    if (op == 15) {
        if (liste->len < limite && (s->len || !liste->len)) arr_push(j, liste, strv(mkstr(j, s->d + pos, s->len - pos)));
        return objv(liste);
    }
    if (op == 31) return liste->len ? objv(liste) : NUL;
    if (op == 32) return objv(liste);
    return strv(concat(j, sortie, mkstr(j, s->d + pos, s->len - pos)));
}

/* ---- String.prototype ---- */
static jstr *this_str(js_t *j, val self) { return to_str(j, self); }
static int str_find(jstr *h, jstr *nd, int from) {
    if (from < 0) from = 0;
    for (int i = from; i + nd->len <= h->len; i++) if (!memcmp(h->d + i, nd->d, nd->len)) return i;
    return -1;
}
static int byte_to_idx(jstr *s, int b) { int n = 0; for (int i = 0; i < b && i < s->len; i++) if (((uint8_t)s->d[i] & 0xC0) != 0x80) n++; return n; }

static val s_method(js_t *j, val self, val *a, int n, jobj *fn) {
    jstr *s = this_str(j, self);
    if ((int)fn->data[0].n == 22 && est_symbole(s)) {           /* Symbol(nom).toString() */
        int f = 2; while (f < s->len && s->d[f] != 1) f++;
        return strv(concat(j, concat(j, cstr(j, "Symbol("), mkstr(j, s->d + 2, f - 2)), cstr(j, ")")));
    }
    int op = (int)fn->data[0].n, len = ulen(s);
    switch (op) {
    case 0: { int i = (int)to_num(j, ARG(0)); return strv(i >= 0 && i < len ? usub(j, s, i, i + 1) : cstr(j, "")); }   /* charAt */
    case 1: {                                                                                                             /* charCodeAt */
        int i = n ? (int)to_num(j, a[0]) : 0; if (i < 0 || i >= len) return num(0.0 / 0.0);
        const char *p = s->d + uoff(s, i); uint8_t c = p[0];
        if (c < 0x80) return num(c);
        if ((c & 0xE0) == 0xC0) return num(((c & 0x1F) << 6) | (p[1] & 0x3F));
        if ((c & 0xF0) == 0xE0) return num(((c & 0x0F) << 12) | ((p[1] & 0x3F) << 6) | (p[2] & 0x3F));
        return num(0xFFFD);
    }
    case 2: { jstr *nd = to_str(j, ARG(0)); int st = n > 1 ? uoff(s, (int)to_num(j, a[1])) : 0; int r = str_find(s, nd, st); return num(r < 0 ? -1 : byte_to_idx(s, r)); }   /* indexOf */
    case 3: { jstr *nd = to_str(j, ARG(0)); int r = -1; for (int i = 0; (i = str_find(s, nd, i)) >= 0; i++) r = i; return num(r < 0 ? -1 : byte_to_idx(s, r)); }      /* lastIndexOf */
    case 4: return boolv(str_find(s, to_str(j, ARG(0)), 0) >= 0);                                                        /* includes */
    case 5: { jstr *p = to_str(j, ARG(0)); return boolv(p->len <= s->len && !memcmp(s->d, p->d, p->len)); }               /* startsWith */
    case 6: { jstr *p = to_str(j, ARG(0)); return boolv(p->len <= s->len && !memcmp(s->d + s->len - p->len, p->d, p->len)); }   /* endsWith */
    case 7: { int x = rel_index(to_num(j, ARG(0)), len), y = ARG(1).t == T_UNDEF ? len : rel_index(to_num(j, ARG(1)), len); return strv(usub(j, s, x, y)); }   /* slice */
    case 8: {                                                                                                             /* substring */
        int x = (int)to_num(j, ARG(0)), y = ARG(1).t == T_UNDEF ? len : (int)to_num(j, ARG(1));
        if (x < 0) x = 0;
        if (y < 0) y = 0;
        if (x > len) x = len;
        if (y > len) y = len;
        if (x > y) { int t = x; x = y; y = t; }
        return strv(usub(j, s, x, y));
    }
    case 9: { int x = rel_index(to_num(j, ARG(0)), len), l = ARG(1).t == T_UNDEF ? len - x : (int)to_num(j, ARG(1)); if (l < 0) l = 0; if (x + l > len) l = len - x; return strv(usub(j, s, x, x + l)); }   /* substr */
    case 10: case 11: {                                                                                                  /* toUpperCase / toLowerCase */
        jstr *r = mkstr(j, s->d, s->len);
        for (int i = 0; i < r->len; i++) {
            uint8_t c = r->d[i];
            if (op == 10 && c >= 'a' && c <= 'z') r->d[i] -= 32;
            if (op == 11 && c >= 'A' && c <= 'Z') r->d[i] += 32;
            if (c == 0xC3 && i + 1 < r->len) {                  /* lettres accentuées Latin-1 */
                uint8_t d = r->d[i + 1];
                if (op == 10 && d >= 0xA0 && d <= 0xBE && d != 0xB7) r->d[i + 1] = d - 0x20;
                if (op == 11 && d >= 0x80 && d <= 0x9E && d != 0x97) r->d[i + 1] = d + 0x20;
                i++;
            }
        }
        return strv(r);
    }
    case 12: case 13: case 14: {                                                                                         /* trim, trimStart, trimEnd */
        int x = 0, y = s->len;
        if (op != 14) while (x < y && strchr_c(" \t\n\r\v\f", s->d[x])) x++;
        if (op != 13) while (y > x && strchr_c(" \t\n\r\v\f", s->d[y - 1])) y--;
        return strv(mkstr(j, s->d + x, y - x));
    }
    case 15: {                                                                                                            /* split */
        jobj *o = mkarr(j);
        if (ARG(0).t == T_UNDEF) { arr_push(j, o, strv(s)); return objv(o); }
        if (est_regex(j, ARG(0))) return re_chaine(j, s, a[0], 15, ARG(1));
        jstr *sep = to_str(j, ARG(0));
        int limit = ARG(1).t == T_UNDEF ? 1 << 30 : (int)to_num(j, ARG(1));
        if (!sep->len) { for (int i = 0; i < len && o->len < limit; i++) arr_push(j, o, strv(usub(j, s, i, i + 1))); return objv(o); }
        int st = 0;
        for (;;) {
            if (o->len >= limit) break;
            int f = str_find(s, sep, st);
            if (f < 0) { arr_push(j, o, strv(mkstr(j, s->d + st, s->len - st))); break; }
            arr_push(j, o, strv(mkstr(j, s->d + st, f - st)));
            st = f + sep->len;
        }
        return objv(o);
    }
    case 16: case 17: {                                                                                                  /* replace, replaceAll */
        if (est_regex(j, ARG(0))) return re_chaine(j, s, a[0], 16, ARG(1));
        jstr *nd = to_str(j, ARG(0));
        jstr *r = cstr(j, ""); int st = 0;
        for (;;) {
            int f = str_find(s, nd, st);
            if (f < 0 || (!nd->len && f >= s->len)) break;
            r = concat(j, r, mkstr(j, s->d + st, f - st));
            val rep = ARG(1);
            if (rep.t == T_OBJ) { val args[2] = { strv(nd), num(byte_to_idx(s, f)) }; rep = call(j, rep, UNDEF, args, 2); }
            r = concat(j, r, to_str(j, rep));
            st = f + nd->len;
            if (op == 16) break;
            if (!nd->len) { if (st < s->len) r = concat(j, r, mkstr(j, s->d + st, 1)); st++; }
        }
        if (st < s->len) r = concat(j, r, mkstr(j, s->d + st, s->len - st));
        return strv(r);
    }
    case 30: case 31: case 32: {                                                                                          /* search, match, matchAll */
        val re = ARG(0);
        if (!est_regex(j, re)) re = new_regex(j, to_str(j, re), cstr(j, op == 32 ? "g" : ""));
        return re_chaine(j, s, re, op, UNDEF);
    }
    case 18: {                                                                                                            /* repeat */
        int k = (int)to_num(j, ARG(0));
        if (k < 0 || (long long)k * s->len > 10000000) throw_err(j, "RangeError", "repeat : nombre invalide");
        jstr *r = alloc(j, sizeof(jstr) + k * s->len + 1); r->len = k * s->len;
        for (int i = 0; i < k; i++) memcpy(r->d + i * s->len, s->d, s->len);
        r->d[r->len] = 0; return strv(r);
    }
    case 19: case 20: {                                                                                                  /* padStart, padEnd */
        int target = (int)to_num(j, ARG(0));
        jstr *pad = ARG(1).t == T_UNDEF ? cstr(j, " ") : to_str(j, ARG(1));
        if (target <= len || !pad->len || target > 100000) return strv(s);
        jstr *fill = cstr(j, "");
        while (ulen(fill) < target - len) fill = concat(j, fill, pad);
        fill = usub(j, fill, 0, target - len);
        return strv(op == 19 ? concat(j, fill, s) : concat(j, s, fill));
    }
    case 21: { jstr *r = s; for (int i = 0; i < n; i++) r = concat(j, r, to_str(j, a[i])); return strv(r); }            /* concat */
    case 22: return strv(s);                                                                                              /* toString / valueOf */
    case 23: { int i = (int)to_num(j, ARG(0)); if (i < 0) i += len; return i >= 0 && i < len ? strv(usub(j, s, i, i + 1)) : UNDEF; }   /* at */
    }
    return UNDEF;
}

/* ---- Number.prototype ---- */
static val n_toFixed(js_t *j, val self, val *a, int n, jobj *fn) {
    (void)fn;
    double v = to_num(j, self); int d = (int)to_num(j, ARG(0));
    if (d < 0 || d > 20) d = 0;
    if (v != v) return strv(cstr(j, "NaN"));
    char t[64]; int k = 0;
    if (v < 0) { t[k++] = '-'; v = -v; }
    long double scale = 1; for (int i = 0; i < d; i++) scale *= 10;
    unsigned long long m = (unsigned long long)(v * scale + 0.5L);
    unsigned long long ip = (unsigned long long)(m / (unsigned long long)scale), fp = m - ip * (unsigned long long)scale;
    char ib[24]; int q = 0; do { ib[q++] = '0' + ip % 10; ip /= 10; } while (ip);
    while (q) t[k++] = ib[--q];
    if (d) { t[k++] = '.'; char fb[24]; for (int i = d - 1; i >= 0; i--) { fb[i] = '0' + fp % 10; fp /= 10; } memcpy(t + k, fb, d); k += d; }
    t[k] = 0;
    return strv(cstr(j, t));
}
static val n_toString(js_t *j, val self, val *a, int n, jobj *fn) {
    (void)fn;
    if (self.t == T_BOOL) return strv(to_str(j, self));
    int radix = ARG(0).t == T_UNDEF ? 10 : (int)to_num(j, ARG(0));
    double v = to_num(j, self);
    if (radix == 10 || radix < 2 || radix > 36 || v != floor_d(v)) return strv(to_str(j, num(v)));
    char t[80]; int k = 0; bool neg = v < 0; if (neg) v = -v;
    unsigned long long u = (unsigned long long)v;
    do { int d = u % radix; t[k++] = d < 10 ? '0' + d : 'a' + d - 10; u /= radix; } while (u);
    if (neg) t[k++] = '-';
    char r[80]; for (int i = 0; i < k; i++) r[i] = t[k - 1 - i]; r[k] = 0;
    return strv(cstr(j, r));
}

/* ---- minuteries : exécutées à la fin du script, dans l'ordre ---- */
static val g_timeout(js_t *j, val self, val *a, int n, jobj *fn) {
    (void)self; (void)fn;
    int id = ++j->no_minuterie;
    if (appelable(ARG(0)) && j->timers->len < 1000) {
        double d = n > 1 ? to_num(j, a[1]) : 0;
        if (!(d >= 0)) d = 0;
        jobj *t = mkarr(j);
        arr_push(j, t, a[0]); arr_push(j, t, num(j->horloge + d)); arr_push(j, t, num(id));
        arr_push(j, j->timers, objv(t));
    }
    return num(id);
}

/* ---- document (page web) ---- */
static val d_write(js_t *j, val self, val *a, int n, jobj *fn) {
    (void)self;
    for (int i = 0; i < n; i++) { jstr *s = to_str(j, a[i]); if (j->host.write) j->host.write(j->host.ud, s->d, s->len); }
    if (fn->data[0].n && j->host.write) j->host.write(j->host.ud, "\n", 1);
    return UNDEF;
}
static val d_byid(js_t *j, val self, val *a, int n, jobj *fn) {
    (void)self; (void)fn;
    jstr *id = to_str(j, ARG(0));
    char tmp[4];
    if (!j->host.get_html || !j->host.get_html(j->host.ud, id->d, tmp, 1)) return NUL;
    jobj *el = mkobj(j, j->obj_proto);
    setc(j, el, "\001" "el", strv(id));
    setc(j, el, "id", strv(id));
    jobj *style = mkobj(j, j->obj_proto);
    setc(j, el, "style", objv(style));
    return objv(el);
}
static val d_noop(js_t *j, val self, val *a, int n, jobj *fn) { (void)j; (void)self; (void)a; (void)n; (void)fn; return UNDEF; }
static val d_null(js_t *j, val self, val *a, int n, jobj *fn) { (void)j; (void)self; (void)a; (void)n; (void)fn; return NUL; }
static val d_list(js_t *j, val self, val *a, int n, jobj *fn) { (void)self; (void)a; (void)n; (void)fn; return objv(mkarr(j)); }

/* lecture/écriture de innerHTML / textContent sur un élément de la page */
static bool el_get(js_t *j, val o, jstr *k, val *out) {
    if (o.t != T_OBJ || !o.o->np || o.o->props[0].k->d[0] != 1 || !streq(o.o->props[0].k, "\001" "el")) return false;
    if (!streq(k, "innerHTML") && !streq(k, "textContent") && !streq(k, "innerText")) return false;
    int cap = 65536; char *buf = kmalloc(cap);
    buf[0] = 0;
    j->host.get_html(j->host.ud, o.o->props[0].v.s->d, buf, cap);
    *out = strv(cstr(j, buf));
    kfree(buf);
    return true;
}
static bool el_put(js_t *j, val o, jstr *k, val v) {
    if (o.t != T_OBJ || !o.o->np || o.o->props[0].k->d[0] != 1 || !streq(o.o->props[0].k, "\001" "el")) return false;
    if (!streq(k, "innerHTML") && !streq(k, "textContent") && !streq(k, "innerText")) return false;
    if (j->host.set_html) j->host.set_html(j->host.ud, o.o->props[0].v.s->d, to_str(j, v)->d, !streq(k, "innerHTML"));
    return true;
}

/* ================================================================ création du moteur */
static val g_Symbol(js_t *j, val self, val *a, int n, jobj *fn) {
    (void)self;
    jstr *d = n && a[0].t != T_UNDEF ? to_str(j, a[0]) : cstr(j, "");
    jstr *r = concat(j, cstr(j, "\001" "@"), d);
    if ((int)fn->data[0].n) return strv(r);                  /* Symbol.for : le même pour le même nom */
    char t[20];
    snprintf(t, sizeof t, "\001%d", ++j->no_symbole);
    return strv(concat(j, r, cstr(j, t)));
}
static val g_fromCharCode(js_t *j, val self, val *a, int n, jobj *fn) {
    (void)self;
    bool points = fn->data[0].n != 0;
    if (n > 65536) n = 65536;
    char *b = alloc(j, n * 4 + 1);
    int l = 0;
    for (int i = 0; i < n; i++) {
        uint32_t c = (uint32_t)to_i32(to_num(j, a[i]));
        if (!points) c &= 0xFFFF;
        if (c >= 0xD800 && c < 0xDC00 && i + 1 < n) {
            uint32_t d = (uint32_t)to_i32(to_num(j, a[i + 1])) & 0xFFFF;
            if (d >= 0xDC00 && d < 0xE000) { c = 0x10000 + ((c - 0xD800) << 10) + (d - 0xDC00); i++; }
        }
        put_utf8(b, &l, c > 0x10FFFF ? '?' : c);
    }
    return strv(mkstr(j, b, l));
}
static val s_codePointAt(js_t *j, val self, val *a, int n, jobj *fn) {
    (void)fn;
    jstr *s = to_str(j, self);
    int i = n ? (int)to_num(j, a[0]) : 0;
    if (i < 0 || i >= ulen(s)) return UNDEF;
    int o = uoff(s, i);
    uint8_t c = s->d[o];
    uint32_t v = c;
    int plus = 0;
    if (c >= 0xF0) { v = c & 7; plus = 3; } else if (c >= 0xE0) { v = c & 15; plus = 2; } else if (c >= 0xC0) { v = c & 31; plus = 1; }
    for (int k = 1; k <= plus && o + k < s->len; k++) v = (v << 6) | (s->d[o + k] & 0x3F);
    return num(v);
}
static val g_micro(js_t *j, val self, val *a, int n, jobj *fn) {
    (void)self; (void)fn;
    if (appelable(ARG(0)) && j->micro->len < 100000) arr_push(j, j->micro, ARG(0));
    return UNDEF;
}
static val g_annuler(js_t *j, val self, val *a, int n, jobj *fn) {
    (void)self; (void)fn;
    double id = to_num(j, ARG(0));
    for (int i = 0; i < j->timers->len; i++) {
        jobj *t = j->timers->items[i].o;
        if (t->items[2].n == id) t->items[0] = UNDEF;
    }
    return UNDEF;
}
static val g_Proxy(js_t *j, val self, val *a, int n, jobj *fn) {
    (void)self; (void)fn;
    if (ARG(0).t != T_OBJ || ARG(1).t != T_OBJ) throw_err(j, "TypeError", "Proxy demande deux objets");
    if (est_fonction(ARG(0).o)) return ARG(0);
    jobj *p = mkobj(j, ARG(0).o->proto);
    p->kind = O_PROXY; p->data[0] = ARG(0); p->data[1] = ARG(1);
    return objv(p);
}

/* exécute une suite (promesse, minuterie) : une erreur dedans n'empêche pas les autres */
static void appel_protege(js_t *j, val f) {
    if (!appelable(f)) return;
    void *jb[5], **avant = j->catch_jmp;
    int depth = j->depth;
    j->catch_jmp = jb;
    if (__builtin_setjmp(jb) == 0) call(j, f, UNDEF, 0, 0);
    else if (j->host.print) {
        jstr *m = to_str(j, j->thrown);
        char t[220];
        int l = snprintf(t, sizeof t, "Uncaught (suite) : %s\n", m->d);
        j->host.print(j->host.ud, t, l < (int)sizeof t ? l : (int)sizeof t - 1);
    }
    j->catch_jmp = avant;
    j->depth = depth;
}
static void appel_protege_args(js_t *j, val f, val *a, int n) {
    if (!appelable(f)) return;
    void *jb[5], **avant = j->catch_jmp;
    j->catch_jmp = jb;
    if (__builtin_setjmp(jb) == 0) call(j, f, UNDEF, a, n);
    j->catch_jmp = avant;
}
/* après le script : les promesses d'abord, puis la minuterie la plus proche, et ainsi de suite */
static void boucle_evenements(js_t *j) {
    for (int tours = 0; tours < 3000; tours++) {
        for (int k = 0; j->micro_tete < j->micro->len && k < 20000; k++) appel_protege(j, j->micro->items[j->micro_tete++]);
        j->micro->len = j->micro_tete = 0;
        if (j->differer) return;
        int m = -1;
        for (int i = 0; i < j->timers->len; i++) {
            jobj *t = j->timers->items[i].o;
            if (m < 0 || t->items[1].n < j->timers->items[m].o->items[1].n) m = i;
        }
        if (m < 0) break;
        jobj *t = j->timers->items[m].o;
        val f = t->items[0];
        if (t->items[1].n > j->horloge) j->horloge = t->items[1].n;
        memmove(j->timers->items + m, j->timers->items + m + 1, (j->timers->len - m - 1) * sizeof(val));
        j->timers->len--;
        if (j->horloge > 60000) break;                        /* une page qui attend plus d'une minute attendra */
        appel_protege(j, f);
    }
    j->timers->len = 0;
    j->horloge = 0;
}

static jobj *new_ns(js_t *j, const char *name) { jobj *o = mkobj(j, j->obj_proto); declare(j, j->global, cstr(j, name), objv(o), false); return o; }
static void defg(js_t *j, const char *name, native_fn f) { jobj *fo = mknative(j, f); setc(j, fo, "name", strv(cstr(j, name))); declare(j, j->global, cstr(j, name), objv(fo), false); }
static jobj *defn_op(js_t *j, jobj *o, const char *name, native_fn f, int op) { jobj *fo = mknative(j, f); fo->data[0] = num(op); setc(j, fo, "name", strv(cstr(j, name))); setc(j, o, name, objv(fo)); return fo; }

#include "js_prelude.h"

js_t *js_new(size_t arena, const js_host_t *host) {
    js_t *j = kmalloc(sizeof *j);
    if (!j) return 0;
    memset(j, 0, sizeof *j);
    j->arena = kmalloc(arena);
    if (!j->arena) { kfree(j); return 0; }
    j->size = arena;
    j->max_steps = 8000000;
    if (host) j->host = *host;
    j->jmp_ok = true;
    if (__builtin_setjmp(j->jmp)) { j->jmp_ok = false; return j; }   /* mémoire insuffisante à l'initialisation */

    j->obj_proto = mkobj(j, 0);
    j->fun_proto = mkobj(j, j->obj_proto);
    j->arr_proto = mkobj(j, j->obj_proto);
    j->str_proto = mkobj(j, j->obj_proto);
    j->num_proto = mkobj(j, j->obj_proto);
    j->global = mkenv(j, 0, true);
    j->timers = mkarr(j);
    j->micro = mkarr(j);

    defn(j, j->obj_proto, "hasOwnProperty", o_hasown);
    defn(j, j->obj_proto, "toString", o_tostring);
    defn(j, j->fun_proto, "call", f_call);
    defn(j, j->fun_proto, "apply", f_apply);
    defn(j, j->fun_proto, "bind", f_bind);

    defn(j, j->arr_proto, "push", a_push); defn(j, j->arr_proto, "pop", a_pop);
    defn(j, j->arr_proto, "shift", a_shift); defn(j, j->arr_proto, "unshift", a_unshift);
    defn(j, j->arr_proto, "slice", a_slice); defn(j, j->arr_proto, "splice", a_splice);
    defn(j, j->arr_proto, "concat", a_concat); defn(j, j->arr_proto, "join", a_join);
    defn_op(j, j->arr_proto, "indexOf", a_indexOf, 0); defn_op(j, j->arr_proto, "includes", a_indexOf, 1);
    defn(j, j->arr_proto, "reverse", a_reverse); defn(j, j->arr_proto, "reduce", a_reduce);
    defn(j, j->arr_proto, "sort", a_sort); defn(j, j->arr_proto, "fill", a_fill); defn(j, j->arr_proto, "flat", a_flat);
    defn_op(j, j->arr_proto, "map", a_iter, 0); defn_op(j, j->arr_proto, "filter", a_iter, 1);
    defn_op(j, j->arr_proto, "forEach", a_iter, 2); defn_op(j, j->arr_proto, "find", a_iter, 3);
    defn_op(j, j->arr_proto, "findIndex", a_iter, 4); defn_op(j, j->arr_proto, "some", a_iter, 5);
    defn_op(j, j->arr_proto, "every", a_iter, 6);
    defn_op(j, j->arr_proto, "keys", a_keys, 0); defn_op(j, j->arr_proto, "entries", a_keys, 1);
    defn(j, j->arr_proto, "toString", o_tostring);

    static const char *smeth[] = { "charAt", "charCodeAt", "indexOf", "lastIndexOf", "includes", "startsWith", "endsWith", "slice",
        "substring", "substr", "toUpperCase", "toLowerCase", "trim", "trimStart", "trimEnd", "split", "replace", "replaceAll",
        "repeat", "padStart", "padEnd", "concat", "toString", "at", 0 };
    for (int i = 0; smeth[i]; i++) defn_op(j, j->str_proto, smeth[i], s_method, i);
    defn_op(j, j->str_proto, "valueOf", s_method, 22);
    defn_op(j, j->str_proto, "search", s_method, 30);
    defn_op(j, j->str_proto, "match", s_method, 31);
    defn_op(j, j->str_proto, "matchAll", s_method, 32);
    j->re_proto = mkobj(j, j->obj_proto);
    defn_op(j, j->re_proto, "test", r_method, 0);
    defn_op(j, j->re_proto, "exec", r_method, 1);
    defn_op(j, j->re_proto, "toString", r_method, 2);
    {
        jobj *re = mknative(j, g_RegExp);
        setc(j, re, "prototype", objv(j->re_proto));
        declare(j, j->global, cstr(j, "RegExp"), objv(re), false);
    }
    defn_op(j, j->str_proto, "toLocaleUpperCase", s_method, 10);
    defn_op(j, j->str_proto, "toLocaleLowerCase", s_method, 11);
    defn(j, j->num_proto, "toFixed", n_toFixed);
    defn(j, j->num_proto, "toString", n_toString);

    jobj *math = new_ns(j, "Math");
    static const char *mm[] = { "floor", "ceil", "round", "abs", "sqrt", "pow", "max", "min", "random", "sin", "cos", "log", "exp",
                                "trunc", "sign", "atan2", "tan", "atan", "hypot", "log2", "log10", "cbrt", 0 };
    for (int i = 0; mm[i]; i++) defn_op(j, math, mm[i], m_math, i);
    setc(j, math, "PI", num(3.141592653589793)); setc(j, math, "E", num(2.718281828459045));
    setc(j, math, "SQRT2", num(1.4142135623730951)); setc(j, math, "LN2", num(0.6931471805599453));

    jobj *con = new_ns(j, "console");
    defn(j, con, "log", c_log); defn(j, con, "info", c_log); defn(j, con, "warn", c_log); defn(j, con, "error", c_log); defn(j, con, "debug", c_log);
    jobj *json = new_ns(j, "JSON");
    defn(j, json, "stringify", j_stringify); defn(j, json, "parse", j_parse);

    defg(j, "parseInt", g_parseInt); defg(j, "parseFloat", g_parseFloat);
    defg(j, "encodeURIComponent", g_encodeURI); defg(j, "decodeURIComponent", g_decodeURI);
    defg(j, "isNaN", g_isNaN); defg(j, "isFinite", g_isFinite);
    defg(j, "alert", g_alert);
    defg(j, "setTimeout", g_timeout); defg(j, "setInterval", g_timeout); defg(j, "requestAnimationFrame", g_timeout);
    defg(j, "clearTimeout", g_annuler); defg(j, "clearInterval", g_annuler); defg(j, "cancelAnimationFrame", g_annuler);
    declare(j, j->global, cstr(j, "NaN"), num(0.0 / 0.0), true);
    declare(j, j->global, cstr(j, "null"), NUL, true);
    declare(j, j->global, cstr(j, "true"), boolv(1), true);
    declare(j, j->global, cstr(j, "false"), boolv(0), true);
    declare(j, j->global, cstr(j, "Infinity"), num(1.0 / 0.0), true);

    jobj *fs = mknative(j, g_String); setc(j, fs, "prototype", objv(j->str_proto)); declare(j, j->global, cstr(j, "String"), objv(fs), false);
    jobj *fnum = mknative(j, g_Number); setc(j, fnum, "prototype", objv(j->num_proto)); declare(j, j->global, cstr(j, "Number"), objv(fnum), false);
    defn(j, fnum, "isInteger", g_isFinite); defn(j, fnum, "parseInt", g_parseInt); defn(j, fnum, "parseFloat", g_parseFloat); defn(j, fnum, "isNaN", g_isNaN);
    setc(j, fnum, "MAX_SAFE_INTEGER", num(9007199254740991.0)); setc(j, fnum, "EPSILON", num(2.220446049250313e-16));
    defg(j, "Boolean", g_Boolean);
    jobj *farr = mknative(j, g_Array); setc(j, farr, "prototype", objv(j->arr_proto)); declare(j, j->global, cstr(j, "Array"), objv(farr), false);
    defn(j, farr, "isArray", g_isArray); defn(j, farr, "from", g_from); defn(j, farr, "of", g_of);
    jobj *fobj = mknative(j, g_Object); setc(j, fobj, "prototype", objv(j->obj_proto)); declare(j, j->global, cstr(j, "Object"), objv(fobj), false);
    defn_op(j, fobj, "keys", o_keys, 0); defn_op(j, fobj, "values", o_keys, 1); defn_op(j, fobj, "entries", o_keys, 2);
    defn(j, fobj, "assign", o_assign); defn(j, fobj, "create", o_create); defn(j, fobj, "freeze", o_freeze); defn(j, fobj, "seal", o_freeze);
    defn(j, fobj, "getPrototypeOf", o_getproto); defn(j, fobj, "setPrototypeOf", o_setproto); defn(j, fobj, "defineProperty", o_defprop); defn(j, fobj, "getOwnPropertyDescriptor", o_descripteur);
    jobj *ffun = mknative(j, g_Function); setc(j, ffun, "prototype", objv(j->fun_proto)); declare(j, j->global, cstr(j, "Function"), objv(ffun), false);
    static const char *errs[] = { "Error", "TypeError", "RangeError", "SyntaxError", "ReferenceError", "EvalError", "URIError", 0 };
    jobj *erreur_mere = 0;
    for (int i = 0; errs[i]; i++) {
        jobj *fe = mknative(j, g_error); fe->data[0] = strv(cstr(j, errs[i]));
        jobj *pr = mkobj(j, erreur_mere ? erreur_mere : j->obj_proto);
        if (!erreur_mere) { erreur_mere = pr; setc(j, pr, "message", strv(cstr(j, ""))); }
        setc(j, pr, "name", strv(cstr(j, errs[i]))); setc(j, pr, "constructor", objv(fe)); setc(j, fe, "prototype", objv(pr));
        setc(j, fe, "name", strv(cstr(j, errs[i])));
        declare(j, j->global, cstr(j, errs[i]), objv(fe), false);
    }
    jobj *sym = mknative(j, g_Symbol); declare(j, j->global, cstr(j, "Symbol"), objv(sym), false);
    setc(j, sym, "iterator", strv(cstr(j, "\001@@iterator")));
    setc(j, sym, "asyncIterator", strv(cstr(j, "\001@@asyncIterator")));
    defn_op(j, sym, "for", g_Symbol, 1);
    j->gen_proto = mkobj(j, j->obj_proto);
    defn_op(j, j->gen_proto, "next", gen_methode, 0);
    defn_op(j, j->gen_proto, "return", gen_methode, 1);
    defn_op(j, j->gen_proto, "throw", gen_methode, 2);
    jobj *date = mknative(j, g_now); declare(j, j->global, cstr(j, "Date"), objv(date), false);
    defn(j, date, "now", g_now);

    /* page web */
    jobj *doc = new_ns(j, "document");
    defn_op(j, doc, "write", d_write, 0); defn_op(j, doc, "writeln", d_write, 1);
    defn(j, doc, "getElementById", d_byid);
    defn(j, doc, "querySelector", d_null); defn(j, doc, "querySelectorAll", d_list);
    defn(j, doc, "getElementsByTagName", d_list); defn(j, doc, "getElementsByClassName", d_list);
    defn(j, doc, "addEventListener", d_noop); defn(j, doc, "createElement", o_create);
    setc(j, doc, "title", strv(cstr(j, host && host->title ? host->title : "")));
    jobj *win = new_ns(j, "window");
    defn(j, win, "addEventListener", d_noop); defn(j, win, "alert", g_alert);
    setc(j, win, "document", objv(doc));
    jobj *nav = new_ns(j, "navigator");
    setc(j, nav, "userAgent", strv(cstr(j, "Mozilla/5.0 (compatible; BTOS-Navigateur/0.4)")));
    setc(j, nav, "language", strv(cstr(j, "fr-FR")));
    declare(j, j->global, cstr(j, "globalThis"), objv(win), false);
    declare(j, j->global, cstr(j, "self"), objv(win), false);
    defg(j, "__btos_maintenant", g_now);
    defg(j, "eval", g_eval);
    defg(j, "__micro", g_micro);
    defg(j, "Proxy", g_Proxy);
    defn_op(j, fs, "fromCharCode", g_fromCharCode, 0);
    defn_op(j, fs, "fromCodePoint", g_fromCharCode, 1);
    defn(j, j->str_proto, "codePointAt", s_codePointAt);
    defn(j, j->obj_proto, "__classe", o_classe);
    declare(j, j->global, cstr(j, "__generateur"), objv(j->gen_proto), false);
    j->window = win;
    j->jmp_ok = false;
    {   /* ce qu'un navigateur fournit et que les pages attendent, écrit en JavaScript */
        char err[120];
        if (!js_run(j, PRELUDE, sizeof PRELUDE - 1, 0, 0, err, sizeof err)) {
#ifdef JS_TEST
            fprintf(stderr, "prelude : %s\n", err);
#endif
        }
        j->steps = 0;
    }
    return j;
}

void js_free(js_t *j) { if (j) { kfree(j->arena); kfree(j); } }
int js_steps(js_t *j) { return j->steps; }
void js_set_limit(js_t *j, int steps) { j->max_steps = steps; }

/* analyse puis exécute un texte dans la portée donnée ; la valeur est celle de la dernière expression */
static val evaluer_texte(js_t *j, jstr *src, env *e) {
    void *avant[5];
    bool sans_in = no_in_flag;
    memcpy(avant, j->jmp, sizeof avant);
    if (__builtin_setjmp(j->jmp)) {                          /* erreur de syntaxe : une exception comme les autres */
        memcpy(j->jmp, avant, sizeof avant);
        no_in_flag = sans_in;
        if (strncmp(j->err, "Erreur de syntaxe", 17)) fatal(j, 0);
        char m[160];
        snprintf(m, sizeof m, "%s", j->err);
        j->err[0] = 0;
        throw_err(j, "SyntaxError", m);
    }
    parser_t P; memset(&P, 0, sizeof P); P.j = j;
    P.L.src = src->d; P.L.len = src->len; P.L.line = 1;
    no_in_flag = false;
    next(j, &P.L);
    node *prog = mk(&P, S_BLOCK);
    while (P.L.kind != K_EOF) push(&P, prog, statement(&P));
    memcpy(j->jmp, avant, sizeof avant);
    no_in_flag = sans_in;
    hisser_var(j, prog, func_env(e));
    hoist(j, prog, e);
    val r = UNDEF;
    for (int i = 0; i < prog->n; i++) if (exec(j, prog->list[i], e, &r) == C_RETURN) break;
    return r;
}
static val g_eval(js_t *j, val self, val *a, int n, jobj *fn) {
    (void)self; (void)fn;
    if (!n) return UNDEF;
    return a[0].t == T_STR ? evaluer_texte(j, a[0].s, j->global) : a[0];
}
/* new Function("a", "b", "return a*b") */
static val g_Function(js_t *j, val self, val *a, int n, jobj *fn) {
    (void)self; (void)fn;
    jstr *t = cstr(j, "(function anonymous(");
    for (int i = 0; i + 1 < n; i++) { if (i) t = concat(j, t, cstr(j, ",")); t = concat(j, t, to_str(j, a[i])); }
    t = concat(j, t, cstr(j, "\n){\n"));
    if (n) t = concat(j, t, to_str(j, a[n - 1]));
    return evaluer_texte(j, concat(j, t, cstr(j, "\n})")), j->global);
}

bool js_run(js_t *j, const char *src, int len, char *result, int rmax, char *err, int emax) {
    if (result && rmax) result[0] = 0;
    if (err && emax) err[0] = 0;
    if (!j->global) { if (err) snprintf(err, emax, "mémoire insuffisante pour JavaScript"); return false; }
    j->err[0] = 0; j->steps = 0; j->depth = 0; j->catch_jmp = 0; j->coro = 0; j->label = 0;
    size_t mark = j->used; (void)mark;
    j->jmp_ok = true;
    if (__builtin_setjmp(j->jmp)) {
        j->jmp_ok = false;
        j->coro = 0; j->catch_jmp = 0;
        if (err) snprintf(err, emax, "%s", j->err[0] ? j->err : "erreur interne");
        return false;
    }
    parser_t P; memset(&P, 0, sizeof P); P.j = j;
    P.L.src = src; P.L.len = len; P.L.line = 1;
    no_in_flag = false;
    next(j, &P.L);
    node *prog = mk(&P, S_BLOCK);
    while (P.L.kind != K_EOF) push(&P, prog, statement(&P));
    hoist(j, prog, j->global);
    val last = UNDEF;
    for (int i = 0; i < prog->n; i++) {
        val r = UNDEF;
        int c = exec(j, prog->list[i], j->global, &r);
        if (prog->list[i]->type == S_EXPR) last = r;
        if (c == C_RETURN) break;
    }
    boucle_evenements(j);
    if (result && rmax) {
        int cap = 256, l = 0; char *b = kmalloc(cap); b[0] = 0;
        inspect(j, last, &b, &l, &cap, 0, false);
        snprintf(result, rmax, "%s", b);
        kfree(b);
    }
    j->jmp_ok = false;
    return true;
}

#include "jsdom.h"
