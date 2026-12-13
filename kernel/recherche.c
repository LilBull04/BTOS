/* BTOS — résultats de recherche affichés par BTNav.
 * La page de Bing pèse des dizaines de feuilles de style ; on n'en garde que les résultats
 * (titre, adresse, résumé), rangés dans une page légère. Aucun script de Bing n'est exécuté. */
#ifdef JS_TEST                                  /* essai sur PC */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdbool.h>
#define kmalloc malloc
#define kfree free
#else
#include "kernel.h"
#endif
#include "recherche.h"

typedef struct { char *b; int len, cap; } sortie_t;

static void ajoute(sortie_t *s, const char *t, int n) {
    if (s->len + n + 1 >= s->cap) return;                  /* la page est bornée */
    memcpy(s->b + s->len, t, n);
    s->len += n;
    s->b[s->len] = 0;
}
static void texte(sortie_t *s, const char *t) { ajoute(s, t, strlen(t)); }

/* première occurrence de « quoi » dans [p, fin) */
static const char *chercher(const char *p, const char *fin, const char *quoi) {
    int n = strlen(quoi);
    for (; p + n <= fin; p++)
        if (*p == *quoi && !memcmp(p, quoi, n)) return p;
    return 0;
}

static void echapper(sortie_t *s, const char *t, int n) {
    for (int i = 0; i < n; i++) {
        if (t[i] == '<') texte(s, "&lt;");
        else if (t[i] == '>') texte(s, "&gt;");
        else if (t[i] == '"') texte(s, "&quot;");
        else ajoute(s, t + i, 1);
    }
}
/* le texte d'un morceau de HTML : les balises sont retirées, les entités restent */
static void sans_balises(sortie_t *s, const char *p, const char *fin, int max) {
    int ecrits = 0;
    bool balise = false;
    for (; p < fin && ecrits < max; p++) {
        if (*p == '<') balise = true;
        else if (*p == '>') balise = false;
        else if (!balise) { ajoute(s, p, 1); ecrits++; }
    }
    if (p < fin) {                                          /* coupé : ni milieu de lettre, ni milieu d'entité */
        while (s->len && ((unsigned char)s->b[s->len - 1] & 0xC0) == 0x80) s->len--;
        if (s->len && ((unsigned char)s->b[s->len - 1] & 0xC0) == 0xC0) s->len--;
        for (int k = s->len - 1; k >= 0 && k > s->len - 9; k--) {
            if (s->b[k] == ';') break;
            if (s->b[k] == '&') { s->len = k; break; }
        }
        s->b[s->len] = 0;
        texte(s, "...");
    }
}

static int base64(int c) {
    if (c >= 'A' && c <= 'Z') return c - 'A';
    if (c >= 'a' && c <= 'z') return c - 'a' + 26;
    if (c >= '0' && c <= '9') return c - '0' + 52;
    return c == '-' || c == '+' ? 62 : c == '_' || c == '/' ? 63 : -1;
}
/* l'adresse visée : Bing l'enveloppe dans « /ck/a?...&u=a1<adresse en base64> » */
static int adresse(const char *p, const char *fin, char *out, int max) {
    const char *u = chercher(p, fin, "/ck/a?") ? chercher(p, fin, "&amp;u=a1") : 0;
    int n = 0;
    if (u) {
        unsigned acc = 0;
        int bits = 0;
        for (u += 9; u < fin && n < max - 1; u++) {
            int v = base64((unsigned char)*u);
            if (v < 0) break;
            acc = (acc << 6) | v;
            bits += 6;
            if (bits >= 8) { bits -= 8; out[n++] = (char)(acc >> bits); }
        }
    } else {
        for (; p < fin && n < max - 1; p++) {
            if (!strncmp(p, "&amp;", 5)) { out[n++] = '&'; p += 4; }
            else out[n++] = *p;
        }
    }
    out[n] = 0;
    for (int i = 0; i < n; i++) if ((unsigned char)out[i] <= ' ') return 0;   /* une adresse n'a pas d'espaces */
    return (!strncmp(out, "http://", 7) || !strncmp(out, "https://", 8)) ? n : 0;
}

static int hexa(int c) { return c >= '0' && c <= '9' ? c - '0' : (c | 32) >= 'a' && (c | 32) <= 'f' ? (c | 32) - 'a' + 10 : -1; }

char *recherche_bing(const char *html, int len, const char *chemin, int *outlen) {
    sortie_t s = { kmalloc(60000), 0, 60000 };
    char *lien = kmalloc(2048);
    if (!s.b || !lien) { if (s.b) kfree(s.b); if (lien) kfree(lien); return 0; }
    s.b[0] = 0;

    /* les mots cherchés, tels qu'ils sont dans l'adresse (« q=... ») */
    char mots[200], brut[200];
    int nm = 0, nb = 0, page = 1;
    const char *q = strstr(chemin, "?q=");
    if (!q) q = strstr(chemin, "&q=");
    if (q) for (q += 3; *q && *q != '&' && nm < (int)sizeof mots - 1; q++) {
        brut[nb++] = *q;
        if (*q == '+') mots[nm++] = ' ';
        else if (*q == '%' && hexa((unsigned char)q[1]) >= 0 && hexa((unsigned char)q[2]) >= 0 && nb < (int)sizeof brut - 3) {
            mots[nm++] = hexa((unsigned char)q[1]) * 16 + hexa((unsigned char)q[2]);
            brut[nb++] = q[1]; brut[nb++] = q[2];
            q += 2;
        } else mots[nm++] = *q;
        if (nb >= (int)sizeof brut - 1) break;
    }
    mots[nm] = 0;
    brut[nb] = 0;
    const char *f = strstr(chemin, "first=");
    if (f) { page = 0; for (f += 6; *f >= '0' && *f <= '9' && page < 10000; f++) page = page * 10 + *f - '0'; }

    texte(&s, "<title>");
    echapper(&s, mots, nm);
    texte(&s, " - Recherche</title><style>"
              "body{background:#f3f5fb;color:#1f2433;line-height:1.45}"
              ".tete{background:linear-gradient(90deg,#4f46e5,#0ea5e9);color:#fff;border-radius:16px;padding:16px 22px;margin:4px 0 14px}"
              ".tete h2{color:#fff;margin:0}.tete p{color:#e6ecff;margin:2px 0 0;font-size:13px}"
              ".r{background:#fff;border:1px solid #e2e6f0;border-radius:14px;padding:13px 18px;margin:10px 0;box-shadow:0 2px 8px rgba(20,30,70,.08)}"
              ".r a{color:#2447d5;text-decoration:none;font-weight:700}"
              ".h{color:#15803d;font-size:13px}.d{color:#4b5266;margin:4px 0 0}"
              ".suite{display:inline-block;background:#4f46e5;color:#fff;font-weight:700;text-decoration:none;border-radius:20px;padding:9px 24px}"
              "</style><div class=\"tete\"><h2>");
    echapper(&s, mots, nm);
    texte(&s, "</h2><p>Résultats de Bing, affichés par BTNav</p></div>");

    int trouves = 0;
    const char *fin = html + len, *p = html;
    while (trouves < 20 && (p = chercher(p, fin, "<li class=\"b_algo"))) {
        p += 12;
        const char *suivant = chercher(p, fin, "<li class=\"b_algo");
        const char *bout = suivant ? suivant : fin;
        const char *h2 = chercher(p, bout, "<h2");
        const char *a = h2 ? chercher(h2, bout, "<a ") : 0;
        const char *href = a ? chercher(a, bout, "href=\"") : 0;
        if (!href) continue;
        href += 6;
        const char *fh = chercher(href, bout, "\"");
        const char *t = fh ? chercher(fh, bout, ">") : 0;
        const char *ft = t ? chercher(t, bout, "</a>") : 0;
        if (!ft || !adresse(href, fh, lien, 2048)) continue;

        texte(&s, "<div class=\"r\"><a href=\"");
        echapper(&s, lien, strlen(lien));
        texte(&s, "\">");
        sans_balises(&s, t + 1, ft, 160);
        texte(&s, "</a><div class=\"h\">");
        const char *hote = strstr(lien, "://") + 3, *fin_hote = hote;
        while (*fin_hote && *fin_hote != '/' && *fin_hote != '?' && fin_hote - hote < 80) fin_hote++;
        echapper(&s, hote, fin_hote - hote);
        texte(&s, "</div>");
        const char *par = chercher(ft, bout, "<p");
        const char *pd = par ? chercher(par, bout, ">") : 0;
        const char *pf = pd ? chercher(pd, bout, "</p>") : 0;
        if (pf) { texte(&s, "<div class=\"d\">"); sans_balises(&s, pd + 1, pf, 300); texte(&s, "</div>"); }
        texte(&s, "</div>");
        trouves++;
    }
    kfree(lien);
    if (!trouves) { kfree(s.b); return 0; }

    char suite[96];
    snprintf(suite, sizeof suite, "&amp;setlang=fr&amp;cc=FR&amp;first=%d\">Résultats suivants</a></p>", page + 10);
    texte(&s, "<p><a class=\"suite\" href=\"https://www.bing.com/search?q=");
    echapper(&s, brut, nb);
    texte(&s, suite);
    *outlen = s.len;
    return s.b;
}
