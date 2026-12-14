/* BTOS — moteur d'expressions régulières : le motif est traduit en petites instructions,
 * puis essayé avec une pile de retours en arrière. */
#include "regex.h"

enum { OP_CAR, OP_TOUT, OP_CLASSE, OP_FOURCHE, OP_SAUT, OP_NOTE, OP_DEBUT, OP_FIN, OP_MOT, OP_PASMOT,
       OP_RENVOI, OP_AVANT, OP_PASAVANT, OP_ARRIERE, OP_PASARRIERE, OP_ICI, OP_AVANCE, OP_GAGNE };
typedef struct { uint8_t op; int x, y; } inst_t;       /* sauts relatifs, pour pouvoir déplacer des morceaux */
typedef struct { uint32_t a, b; } plage_t;

#define MAX_INST 900
#define MAX_PLAGES 160
#define MAX_CLASSES 40
#define MAX_MARQUES 24

struct regex {
    inst_t code[MAX_INST]; int n;
    plage_t plages[MAX_PLAGES]; int np;
    struct { int debut, fin; bool sauf; } classes[MAX_CLASSES]; int nc;
    int groupes, marques, options;
    char motif[256]; int lm; bool bon; uint32_t age;
    struct { char t[24]; int l; } noms[RE_GROUPES];
};

typedef struct { regex_t *r; const char *p, *f; bool erreur; int prof; } comp_t;

/* un caractère UTF-8 (un octet isolé compte pour lui-même) ; renvoie sa longueur en octets */
static int lire_car(const char *s, const char *f, uint32_t *c) {
    uint8_t a = *s;
    if (a >= 0xC0 && s + 1 < f && (s[1] & 0xC0) == 0x80) {
        if (a < 0xE0) { *c = ((a & 0x1F) << 6) | (s[1] & 0x3F); return 2; }
        if (a < 0xF0 && s + 2 < f) { *c = ((a & 0x0F) << 12) | ((s[1] & 0x3F) << 6) | (s[2] & 0x3F); return 3; }
        if (s + 3 < f) { *c = ((a & 0x07) << 18) | ((s[1] & 0x3F) << 12) | ((s[2] & 0x3F) << 6) | (s[3] & 0x3F); return 4; }
    }
    *c = a;
    return 1;
}

static uint32_t plier(uint32_t c) {
    if (c >= 'A' && c <= 'Z') return c + 32;
    if (c >= 0xC0 && c <= 0xDE && c != 0xD7) return c + 32;
    return c;
}

/* ================================================================ traduction du motif */
static int emettre(comp_t *c, int op, int x, int y) {
    if (c->r->n >= MAX_INST) { c->erreur = true; return 0; }
    c->r->code[c->r->n] = (inst_t){ op, x, y };
    return c->r->n++;
}
static void inserer(comp_t *c, int ou, int op) {
    if (c->r->n >= MAX_INST) { c->erreur = true; return; }
    memmove(&c->r->code[ou + 1], &c->r->code[ou], (c->r->n - ou) * sizeof(inst_t));
    c->r->n++;
    c->r->code[ou] = (inst_t){ op, 0, 0 };
}

static int hexa(int c) { return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1; }

static void plage(comp_t *c, uint32_t a, uint32_t b) {
    if (c->r->np >= MAX_PLAGES) { c->erreur = true; return; }
    c->r->plages[c->r->np++] = (plage_t){ a, b };
}
/* \d \w \s : ajoute leurs plages ; faux si la lettre n'est pas une de celles-là */
static bool raccourci(comp_t *c, int l) {
    if (l == 'd') plage(c, '0', '9');
    else if (l == 'w') { plage(c, 'a', 'z'); plage(c, 'A', 'Z'); plage(c, '0', '9'); plage(c, '_', '_'); }
    else if (l == 's') { plage(c, 9, 13); plage(c, ' ', ' '); plage(c, 0xA0, 0xA0); plage(c, 0x2000, 0x200A); plage(c, 0x2028, 0x2029); plage(c, 0x202F, 0x202F); plage(c, 0xFEFF, 0xFEFF); }
    else return false;
    return true;
}
/* le caractère désigné par un échappement, à partir de ce qui suit « \ » */
static uint32_t echappe(comp_t *c) {
    if (c->p >= c->f) { c->erreur = true; return 0; }
    uint32_t v;
    c->p += lire_car(c->p, c->f, &v);
    if (v == 'n') return '\n';
    if (v == 't') return '\t';
    if (v == 'r') return '\r';
    if (v == 'f') return '\f';
    if (v == 'v') return '\v';
    if (v == '0') return 0;
    if (v == 'x' || v == 'u') {
        int nb = v == 'x' ? 2 : 4;
        bool accolade = v == 'u' && c->p < c->f && *c->p == '{';
        if (accolade) { c->p++; nb = 6; }
        uint32_t x = 0; int i = 0;
        for (; i < nb && c->p < c->f && hexa(*c->p) >= 0; i++) x = x * 16 + hexa(*c->p++);
        if (accolade && c->p < c->f && *c->p == '}') c->p++;
        return i ? x : v;
    }
    if (v == 'c' && c->p < c->f) return (uint8_t)*c->p++ & 31;
    return v;
}

static int nouvelle_classe(comp_t *c, bool sauf, int debut) {
    if (c->r->nc >= MAX_CLASSES) { c->erreur = true; return 0; }
    c->r->classes[c->r->nc].debut = debut;
    c->r->classes[c->r->nc].fin = c->r->np;
    c->r->classes[c->r->nc].sauf = sauf;
    return c->r->nc++;
}

/* \p{...} : les lettres et les chiffres des écritures courantes (approximation suffisante pour les pages) */
static void propriete(comp_t *c) {
    char n = 0;
    if (c->p < c->f && *c->p == '{') {
        c->p++;
        if (c->p < c->f) n = *c->p;
        while (c->p < c->f && *c->p != '}') c->p++;
        if (c->p < c->f) c->p++;
    } else if (c->p < c->f) n = *c->p++;
    if (n == 'N') plage(c, '0', '9');
    else if (n == 'P') { plage(c, 33, 47); plage(c, 58, 64); plage(c, 91, 96); plage(c, 123, 126); plage(c, 0x2010, 0x205E); }
    else {
        plage(c, 'A', 'Z'); plage(c, 'a', 'z'); plage(c, 0xC0, 0xD6); plage(c, 0xD8, 0xF6); plage(c, 0xF8, 0x2AF);
        plage(c, 0x370, 0x3FF); plage(c, 0x400, 0x52F); plage(c, 0x5D0, 0x5EA); plage(c, 0x620, 0x64A); plage(c, 0x3040, 0x30FF); plage(c, 0x4E00, 0x9FFF); plage(c, 0xAC00, 0xD7A3);
    }
}

static void classe(comp_t *c) {                                  /* après « [ » */
    bool sauf = c->p < c->f && *c->p == '^';
    if (sauf) c->p++;
    int debut = c->r->np;
    while (c->p < c->f && *c->p != ']' && !c->erreur) {
        uint32_t a, b;
        if (*c->p == '\\') {
            c->p++;
            if (c->p < c->f && raccourci(c, *c->p)) { c->p++; continue; }
            if (c->p + 1 < c->f && *c->p == 'p' && c->p[1] == '{') { c->p++; propriete(c); continue; }
            if (c->p < c->f && (*c->p == 'D' || *c->p == 'W' || *c->p == 'S')) {
                /* complément dans une classe : on ajoute les trous entre les plages */
                int l = *c->p++ | 32, d = c->r->np;
                raccourci(c, l);
                plage_t t[8]; int nt = c->r->np - d;
                if (nt > 8) nt = 8;
                memcpy(t, &c->r->plages[d], nt * sizeof(plage_t));
                for (int i = 1; i < nt; i++) for (int j = i; j && t[j - 1].a > t[j].a; j--) { plage_t x = t[j]; t[j] = t[j - 1]; t[j - 1] = x; }
                c->r->np = d;
                uint32_t bas = 0;
                for (int i = 0; i < nt; i++) { if (t[i].a > bas) plage(c, bas, t[i].a - 1); bas = t[i].b + 1; }
                plage(c, bas, 0x10FFFF);
                continue;
            }
            if (c->p < c->f && *c->p == 'b') { a = 8; c->p++; }
            else a = echappe(c);
        } else c->p += lire_car(c->p, c->f, &a);
        b = a;
        if (c->p + 1 < c->f && *c->p == '-' && c->p[1] != ']') {
            c->p++;
            if (*c->p == '\\') { c->p++; b = echappe(c); }
            else c->p += lire_car(c->p, c->f, &b);
        }
        plage(c, a, b);
    }
    if (c->p >= c->f) { c->erreur = true; return; }
    c->p++;
    emettre(c, OP_CLASSE, nouvelle_classe(c, sauf, debut), 0);
}

static void alternatives(comp_t *c);

static void atome(comp_t *c) {
    char k = *c->p;
    if (k == '.') { c->p++; emettre(c, OP_TOUT, 0, 0); return; }
    if (k == '^') { c->p++; emettre(c, OP_DEBUT, 0, 0); return; }
    if (k == '$') { c->p++; emettre(c, OP_FIN, 0, 0); return; }
    if (k == '[') { c->p++; classe(c); return; }
    if (k == '(') {
        c->p++;
        int genre = 0, groupe = -1;                     /* 0 : capture, 1 : simple, 2 : (?=, 3 : (?!, 4 : (?<=, 5 : (?<! */
        const char *nom = 0; int lnom = 0;
        if (c->p + 1 < c->f && *c->p == '?') {
            if (c->p[1] == ':') genre = 1;
            else if (c->p[1] == '=') genre = 2;
            else if (c->p[1] == '!') genre = 3;
            else if (c->p[1] == '<' && c->p + 2 < c->f && (c->p[2] == '=' || c->p[2] == '!')) genre = c->p[2] == '=' ? 4 : 5;
            else if (c->p[1] == '<') {                                                            /* groupe nommé */
                nom = c->p + 2;
                while (c->p < c->f && *c->p != '>') c->p++;
                lnom = c->p - nom;
                genre = -1;
            } else { c->erreur = true; return; }
            c->p += genre < 0 ? 1 : genre >= 4 ? 3 : 2;
            if (genre < 0) genre = 0;
        }
        if (++c->prof > 16) { c->erreur = true; return; }
        if (genre == 0 && c->r->groupes < RE_GROUPES) {
            groupe = c->r->groupes++;
            c->r->noms[groupe].l = 0;
            if (nom && lnom > 0 && lnom < (int)sizeof c->r->noms[0].t) { memcpy(c->r->noms[groupe].t, nom, lnom); c->r->noms[groupe].l = lnom; }
        }
        if (groupe >= 0) emettre(c, OP_NOTE, groupe * 2, 0);
        static const uint8_t ops[] = { 0, 0, OP_AVANT, OP_PASAVANT, OP_ARRIERE, OP_PASARRIERE };
        int av = genre >= 2 ? emettre(c, ops[genre], 0, 0) : -1;
        alternatives(c);
        if (av >= 0) {
            if (genre >= 4) emettre(c, OP_ICI, 0, 0);
            emettre(c, OP_GAGNE, 0, 0); c->r->code[av].x = c->r->n - av;
        }
        if (c->p >= c->f || *c->p != ')') { c->erreur = true; return; }
        c->p++;
        c->prof--;
        if (groupe >= 0) emettre(c, OP_NOTE, groupe * 2 + 1, 0);
        return;
    }
    if (k == '\\' && c->p + 1 < c->f) {
        char l = c->p[1];
        if (l == 'b' || l == 'B') { c->p += 2; emettre(c, l == 'b' ? OP_MOT : OP_PASMOT, 0, 0); return; }
        if (l >= '1' && l <= '9') { c->p += 2; emettre(c, OP_RENVOI, l - '0', 0); return; }
        int m = l | 32;
        if (m == 'p' && c->p + 2 < c->f && c->p[2] == '{') {
            c->p += 2;
            int debut = c->r->np;
            propriete(c);
            emettre(c, OP_CLASSE, nouvelle_classe(c, l == 'P', debut), 0);
            return;
        }
        if (m == 'd' || m == 'w' || m == 's') {
            c->p += 2;
            int debut = c->r->np;
            raccourci(c, m);
            emettre(c, OP_CLASSE, nouvelle_classe(c, l != m, debut), 0);
            return;
        }
        c->p++;
        emettre(c, OP_CAR, echappe(c), 0);
        return;
    }
    uint32_t v;
    c->p += lire_car(c->p, c->f, &v);
    emettre(c, OP_CAR, v, 0);
}

static bool nombre(comp_t *c, int *v) {
    if (c->p >= c->f || *c->p < '0' || *c->p > '9') return false;
    *v = 0;
    while (c->p < c->f && *c->p >= '0' && *c->p <= '9') { if (*v < 10000) *v = *v * 10 + *c->p - '0'; c->p++; }
    return true;
}

/* « morceau{min,max} » : le morceau [debut, r->n) est recopié autant de fois qu'il faut (max < 0 : sans limite) */
static void repeter(comp_t *c, int debut, int min, int max, bool gourmand) {
    int lg = c->r->n - debut;
    if (min > 60 || max > 60 || lg * ((max < 0 ? min + 1 : max) + 1) > MAX_INST - debut - 8) {
        if (min > 1 || max >= 0) { c->erreur = true; return; }
    }
    static inst_t copie[MAX_INST];
    memcpy(copie, &c->r->code[debut], lg * sizeof(inst_t));
    c->r->n = debut;
    for (int i = 0; i < min && !c->erreur; i++)
        for (int k = 0; k < lg; k++) emettre(c, copie[k].op, copie[k].x, copie[k].y);
    if (max < 0) {
        if (c->r->marques >= MAX_MARQUES) { c->erreur = true; return; }
        int tete = emettre(c, OP_FOURCHE, 0, 0);
        /* interdit de tourner sur du vide ; inutile si le morceau avale forcément un caractère */
        if (lg != 1 || (copie[0].op != OP_CAR && copie[0].op != OP_TOUT && copie[0].op != OP_CLASSE)) emettre(c, OP_AVANCE, c->r->marques++, 0);
        for (int k = 0; k < lg; k++) emettre(c, copie[k].op, copie[k].x, copie[k].y);
        int retour = emettre(c, OP_SAUT, 0, 0);
        if (c->erreur) return;
        c->r->code[retour].x = tete - retour;
        int corps = 1, sortie = c->r->n - tete;
        c->r->code[tete].x = gourmand ? corps : sortie;
        c->r->code[tete].y = gourmand ? sortie : corps;
    } else {
        int fourches[64], nf = 0;
        for (int i = min; i < max && nf < 64 && !c->erreur; i++) {
            fourches[nf++] = emettre(c, OP_FOURCHE, 0, 0);
            for (int k = 0; k < lg; k++) emettre(c, copie[k].op, copie[k].x, copie[k].y);
        }
        for (int i = 0; i < nf && !c->erreur; i++) {
            int sortie = c->r->n - fourches[i];
            c->r->code[fourches[i]].x = gourmand ? 1 : sortie;
            c->r->code[fourches[i]].y = gourmand ? sortie : 1;
        }
    }
}

static void suite(comp_t *c) {
    while (c->p < c->f && *c->p != '|' && *c->p != ')' && !c->erreur) {
        int debut = c->r->n;
        if (*c->p == '*' || *c->p == '+' || *c->p == '?') { c->erreur = true; return; }
        atome(c);
        if (c->p >= c->f || c->erreur) continue;
        int min, max;
        const char *avant = c->p;
        if (*c->p == '*') { min = 0; max = -1; c->p++; }
        else if (*c->p == '+') { min = 1; max = -1; c->p++; }
        else if (*c->p == '?') { min = 0; max = 1; c->p++; }
        else if (*c->p == '{') {
            c->p++;
            if (!nombre(c, &min)) { c->p = avant; continue; }          /* accolade ordinaire */
            max = min;
            if (c->p < c->f && *c->p == ',') { c->p++; if (!nombre(c, &max)) max = -1; }
            if (c->p >= c->f || *c->p != '}' || (max >= 0 && max < min)) { c->p = avant; continue; }
            c->p++;
        } else continue;
        bool gourmand = true;
        if (c->p < c->f && *c->p == '?') { gourmand = false; c->p++; }
        repeter(c, debut, min, max, gourmand);
    }
}

static void alternatives(comp_t *c) {
    int debut = c->r->n;
    suite(c);
    if (c->p >= c->f || *c->p != '|' || c->erreur) return;
    c->p++;
    inserer(c, debut, OP_FOURCHE);                       /* premier choix, sinon la suite */
    int saut = emettre(c, OP_SAUT, 0, 0);
    if (c->erreur) return;
    c->r->code[debut].x = 1;
    c->r->code[debut].y = c->r->n - debut;
    alternatives(c);
    c->r->code[saut].x = c->r->n - saut;
}

#define NB_GARDES 6
static regex_t gardes[NB_GARDES];
static uint32_t horodate;

const regex_t *re_compiler(const char *motif, int len, int options) {
    if (len < 0 || len > 2000) return 0;
    regex_t *r = &gardes[0];
    for (int i = 0; i < NB_GARDES; i++) {
        regex_t *g = &gardes[i];
        if (g->bon && g->lm == len && len < (int)sizeof g->motif && g->options == options && !memcmp(g->motif, motif, len)) {
            g->age = ++horodate;
            return g;
        }
        if (g->age < r->age) r = g;
    }
    r->n = r->np = r->nc = r->marques = 0;
    r->groupes = 1;
    r->options = options;
    r->lm = len;
    if (len < (int)sizeof r->motif) memcpy(r->motif, motif, len);
    comp_t c = { r, motif, motif + len, false, 0 };
    emettre(&c, OP_NOTE, 0, 0);
    alternatives(&c);
    if (c.p != c.f) c.erreur = true;
    emettre(&c, OP_NOTE, 1, 0);
    emettre(&c, OP_GAGNE, 0, 0);
    r->bon = !c.erreur;
    r->age = ++horodate;
    return r->bon ? r : 0;
}

int re_groupes(const regex_t *r) { return r->groupes; }
bool re_nom(const regex_t *r, int g, const char **nom, int *len) {
    if (!r || g < 1 || g >= r->groupes || !r->noms[g].l) return false;
    *nom = r->noms[g].t; *len = r->noms[g].l;
    return true;
}

/* ================================================================ essai */
#define PILE 40000
typedef struct { int pc, pos, *case_, ancien; } retour_t;       /* case_ non nulle : valeur à remettre */
static retour_t pile[PILE];
typedef struct { const regex_t *r; const char *s; int n; int caps[RE_GROUPES * 2]; int marques[MAX_MARQUES]; long essais; int haut; int cible; } essai_t;

static bool lettre_de_mot(essai_t *e, int pos) {
    if (pos < 0 || pos >= e->n) return false;
    char c = e->s[pos];
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_';
}

static bool dans_classe(const regex_t *r, int k, uint32_t c) {
    bool oui = false;
    uint32_t autre = c;
    if (r->options & RE_I) autre = (c >= 'a' && c <= 'z') || (c >= 0xE0 && c <= 0xFE && c != 0xF7) ? c - 32 : plier(c);
    for (int i = r->classes[k].debut; i < r->classes[k].fin && !oui; i++)
        oui = (c >= r->plages[i].a && c <= r->plages[i].b) || (autre >= r->plages[i].a && autre <= r->plages[i].b);
    return oui != r->classes[k].sauf;
}

static bool empiler(essai_t *e, int pc, int pos, int *case_, int ancien) {
    if (e->haut >= PILE) return false;
    pile[e->haut++] = (retour_t){ pc, pos, case_, ancien };
    return true;
}

/* exécute depuis l'instruction pc à la position pos ; renvoie la position d'arrivée ou -1 */
static int courir(essai_t *e, int pc, int pos, int prof) {
    const regex_t *r = e->r;
    int fond = e->haut;
    for (;;) {
        if (--e->essais < 0) break;
        const inst_t *i = &r->code[pc];
        bool ok = true;
        uint32_t c;
        switch (i->op) {
        case OP_CAR: case OP_TOUT: case OP_CLASSE: {
            if (pos >= e->n) { ok = false; break; }
            int l = lire_car(e->s + pos, e->s + e->n, &c);
            if (i->op == OP_CAR) ok = (r->options & RE_I) ? plier(c) == plier(i->x) : c == (uint32_t)i->x;
            else if (i->op == OP_TOUT) ok = (r->options & RE_S) || (c != '\n' && c != '\r' && c != 0x2028 && c != 0x2029);
            else ok = dans_classe(r, i->x, c);
            if (ok) { pos += l; pc++; }
            break;
        }
        case OP_FOURCHE:
            if (!empiler(e, pc + i->y, pos, 0, 0)) { e->essais = -1; ok = false; break; }
            pc += i->x;
            break;
        case OP_SAUT: pc += i->x; break;
        case OP_NOTE:
            if (!empiler(e, 0, 0, &e->caps[i->x], e->caps[i->x])) { e->essais = -1; ok = false; break; }
            e->caps[i->x] = pos; pc++;
            break;
        case OP_AVANCE:
            if (e->marques[i->x] == pos) { ok = false; break; }
            if (!empiler(e, 0, 0, &e->marques[i->x], e->marques[i->x])) { e->essais = -1; ok = false; break; }
            e->marques[i->x] = pos; pc++;
            break;
        case OP_DEBUT: ok = pos == 0 || ((r->options & RE_M) && e->s[pos - 1] == '\n'); pc++; break;
        case OP_FIN: ok = pos == e->n || ((r->options & RE_M) && e->s[pos] == '\n'); pc++; break;
        case OP_MOT: ok = lettre_de_mot(e, pos - 1) != lettre_de_mot(e, pos); pc++; break;
        case OP_PASMOT: ok = lettre_de_mot(e, pos - 1) == lettre_de_mot(e, pos); pc++; break;
        case OP_RENVOI: {
            int g = i->x;
            if (g < r->groupes && e->caps[2 * g] >= 0 && e->caps[2 * g + 1] >= e->caps[2 * g]) {
                int l = e->caps[2 * g + 1] - e->caps[2 * g];
                ok = pos + l <= e->n && !memcmp(e->s + pos, e->s + e->caps[2 * g], l);
                if (ok) pos += l;
            }
            pc++;
            break;
        }
        case OP_AVANT: case OP_PASAVANT: {
            int avant = e->haut;
            bool trouve = prof < 8 && courir(e, pc + 1, pos, prof + 1) >= 0;
            if (trouve) e->haut = avant;                    /* on ne revient pas à l'intérieur */
            ok = trouve == (i->op == OP_AVANT);
            pc += i->x;
            break;
        }
        case OP_ICI: ok = pos == e->cible; pc++; break;
        case OP_ARRIERE: case OP_PASARRIERE: {              /* (?<=...) : essayer de finir exactement ici */
            int avant = e->haut, cible = e->cible;
            bool trouve = false;
            e->cible = pos;
            for (int d = pos; d >= 0 && d >= pos - 200 && !trouve && prof < 8 && e->essais >= 0; d--)
                trouve = courir(e, pc + 1, d, prof + 1) >= 0;
            e->cible = cible;
            if (trouve) e->haut = avant;
            ok = trouve == (i->op == OP_ARRIERE);
            pc += i->x;
            break;
        }
        case OP_GAGNE: return pos;
        }
        if (ok) continue;
        /* échec : retour au dernier choix laissé ouvert */
        for (;;) {
            if (e->haut <= fond || e->essais < 0) { e->haut = fond; return -1; }
            retour_t t = pile[--e->haut];
            if (t.case_) { *t.case_ = t.ancien; continue; }
            pc = t.pc; pos = t.pos;
            break;
        }
    }
    e->haut = fond;
    return -1;
}

bool re_chercher(const regex_t *r, const char *s, int n, int depuis, bool colle, int *caps) {
    static essai_t e;
    e.r = r; e.s = s; e.n = n;
    e.essais = 400000 + 6L * n;
    int premier = -1;                                    /* motif commençant par une lettre fixe : on saute droit dessus */
    if (!(r->options & RE_I) && r->n > 1 && r->code[1].op == OP_CAR && r->code[1].x < 128) premier = r->code[1].x;
    for (int pos = depuis < 0 ? 0 : depuis; pos <= n; pos++) {
        if (premier >= 0 && !colle) { while (pos < n && s[pos] != premier) pos++; if (pos >= n) break; }
        if (pos < n && pos > 0 && ((uint8_t)s[pos] & 0xC0) == 0x80) continue;     /* pas au milieu d'une lettre */
        for (int i = 0; i < RE_GROUPES * 2; i++) e.caps[i] = -1;
        for (int i = 0; i < MAX_MARQUES; i++) e.marques[i] = -1;
        e.haut = 0;
        if (courir(&e, 0, pos, 0) >= 0) {
            memcpy(caps, e.caps, sizeof e.caps);
            return true;
        }
        if (colle || e.essais < 0) break;
    }
    return false;
}
