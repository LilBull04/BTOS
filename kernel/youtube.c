/* Lecture des données de youtube.com. La page contient un grand objet JSON ; on n'en lit que les
 * quelques champs utiles, sans le charger en entier. Les textes viennent du réseau : tout est borné. */
#include "youtube.h"

typedef struct { const char *d, *f; } zone_t;               /* un morceau du document : [d, f) */

static const char *chercher(zone_t z, const char *motif) {
    int l = strlen(motif);
    for (const char *p = z.d; p + l <= z.f; p++)
        if (*p == *motif && !memcmp(p, motif, l)) return p;
    return 0;
}

/* p pointe sur '{' : renvoie la position juste après l'accolade qui le ferme (les textes sont sautés) */
static const char *fin_objet(const char *p, const char *f) {
    int prof = 0;
    for (; p < f; p++) {
        if (*p == '"') {
            for (p++; p < f && *p != '"'; p++) if (*p == '\\') p++;
        } else if (*p == '{') prof++;
        else if (*p == '}' && !--prof) return p + 1;
    }
    return f;
}

/* l'objet qui suit « "cle":{ » à l'intérieur de z (zone vide s'il n'y en a pas) */
static zone_t objet(zone_t z, const char *cle) {
    const char *p = chercher(z, cle);
    if (!p) return (zone_t){ z.f, z.f };
    p += strlen(cle);
    if (p >= z.f || *p != '{') return (zone_t){ z.f, z.f };
    return (zone_t){ p, fin_objet(p, z.f) };
}

static int hexa(char c) { return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1; }

/* la chaîne qui suit « motif" » : déséchappée, sur une ligne, sans tabulation ; renvoie sa longueur */
static int texte(zone_t z, const char *motif, char *out, int max, bool lignes) {
    out[0] = 0;
    const char *p = chercher(z, motif);
    if (!p) return 0;
    p += strlen(motif);
    int n = 0;
    while (p < z.f && *p != '"' && n < max - 4) {
        unsigned c = (uint8_t)*p++;
        if (c == '\\' && p < z.f) {
            char e = *p++;
            if (e == 'n') c = lignes ? '\n' : ' ';
            else if (e == 't' || e == 'r') c = ' ';
            else if (e == 'u' && p + 4 <= z.f) {
                int v = 0, ok = 1;
                for (int i = 0; i < 4; i++) { int h = hexa(p[i]); if (h < 0) ok = 0; else v = v * 16 + h; }
                if (ok) p += 4;
                if (!ok || (v >= 0xD800 && v <= 0xDFFF)) continue;        /* moitiés d'émojis : ignorées */
                if (v < 32) v = ' ';
                if (v < 0x80) out[n++] = v;
                else if (v < 0x800) { out[n++] = 0xC0 | (v >> 6); out[n++] = 0x80 | (v & 0x3F); }
                else { out[n++] = 0xE0 | (v >> 12); out[n++] = 0x80 | ((v >> 6) & 0x3F); out[n++] = 0x80 | (v & 0x3F); }
                continue;
            } else c = (uint8_t)e;
        } else if (c < 32) c = ' ';
        else if (c >= 0xF0) {                                        /* émojis : la police n'en a pas */
            while (p < z.f && ((uint8_t)*p & 0xC0) == 0x80) p++;
            continue;
        } else if (c >= 0xE0 && p + 2 <= z.f) {
            int v = ((c & 0x0F) << 12) | (((uint8_t)p[0] & 0x3F) << 6) | ((uint8_t)p[1] & 0x3F);
            if (v == 0x202F || v == 0x2009) { p += 2; out[n++] = ' '; continue; }   /* espaces fines */
            if ((v >= 0x2190 && v <= 0x2BFF) || (v >= 0xFE00 && v <= 0xFE0F) || v == 0x200D || v == 0x200B) { p += 2; continue; }
        }
        out[n++] = c;
    }
    while (n > 0 && ((uint8_t)out[n - 1] & 0xC0) == 0x80 && p < z.f && ((uint8_t)*p & 0xC0) == 0x80) n--;
    out[n] = 0;
    return n;
}

static bool identifiant(const char *s) {
    int n = 0;
    for (; s[n]; n++) {
        char c = s[n];
        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-' || c == '_')) return false;
    }
    return n == 11;
}

typedef struct { char *t; int n, max; char vus[24][12]; int nvus; } sortie_t;

static void ecrire_video(sortie_t *s, const char *id, const char *titre, const char *chaine, const char *vues, const char *duree) {
    if (s->nvus >= 24 || !identifiant(id) || !titre[0] || s->n > s->max - 700) return;
    for (int i = 0; i < s->nvus; i++) if (!memcmp(s->vus[i], id, 11)) return;
    memcpy(s->vus[s->nvus++], id, 12);
    s->n += snprintf(s->t + s->n, s->max - s->n, "V\t%s\t%.190s\t%.70s\t%.38s\t%.14s\n", id, titre, chaine, vues, duree);
}

/* résultats de recherche (videoRenderer) et anciennes suggestions (compactVideoRenderer) */
static void lire_rendus(sortie_t *s, zone_t tout, const char *cle) {
    zone_t reste = tout;
    for (;;) {
        zone_t o = objet(reste, cle);
        if (o.d >= o.f) return;
        reste.d = o.f;
        char id[16], titre[200], chaine[80], vues[40], age[24], duree[16], ligne[72];
        texte((zone_t){ o.d, o.f }, "\"videoId\":\"", id, sizeof id, false);
        zone_t t = objet(o, "\"title\":");
        if (!texte(t, "\"text\":\"", titre, sizeof titre, false)) texte(t, "\"simpleText\":\"", titre, sizeof titre, false);
        zone_t c = objet(o, "\"ownerText\":");
        if (c.d >= c.f) c = objet(o, "\"shortBylineText\":");
        texte(c, "\"text\":\"", chaine, sizeof chaine, false);
        texte(objet(o, "\"shortViewCountText\":"), "\"simpleText\":\"", vues, sizeof vues, false);
        if (!vues[0]) texte(objet(o, "\"viewCountText\":"), "\"simpleText\":\"", vues, sizeof vues, false);
        texte(objet(o, "\"publishedTimeText\":"), "\"simpleText\":\"", age, sizeof age, false);
        texte(objet(o, "\"lengthText\":"), "\"simpleText\":\"", duree, sizeof duree, false);
        snprintf(ligne, sizeof ligne, "%s%s%s", vues, vues[0] && age[0] ? " · " : "", age);
        ecrire_video(s, id, titre, chaine, ligne, duree);
    }
}

/* suggestions au format actuel (lockupViewModel) */
static void lire_vignettes(sortie_t *s, zone_t tout) {
    zone_t reste = tout;
    for (;;) {
        zone_t o = objet(reste, "\"lockupViewModel\":");
        if (o.d >= o.f) return;
        reste.d = o.f;
        char id[16], titre[200], chaine[80] = "", vues[40] = "", duree[16];
        texte(o, "\"contentId\":\"", id, sizeof id, false);
        zone_t m = objet(o, "\"lockupMetadataViewModel\":");
        texte(objet(m, "\"title\":"), "\"content\":\"", titre, sizeof titre, false);
        zone_t meta = objet(m, "\"contentMetadataViewModel\":");
        const char *p = chercher(meta, "\"content\":\"");
        if (p) {
            texte((zone_t){ p, meta.f }, "\"content\":\"", chaine, sizeof chaine, false);
            texte((zone_t){ p + 12, meta.f }, "\"content\":\"", vues, sizeof vues, false);
        }
        texte(objet(o, "\"thumbnailBadgeViewModel\":"), "\"text\":\"", duree, sizeof duree, false);
        ecrire_video(s, id, titre, chaine, vues, duree);
    }
}

char *youtube_extraire(const char *html, int len, const char *recherche, const char *video, int *taille) {
    zone_t tout = { html, html + len };
    const char *p = chercher(tout, "ytInitialData");
    if (!p) return 0;
    while (p < tout.f && *p != '{') p++;
    if (p >= tout.f) return 0;
    zone_t data = { p, fin_objet(p, tout.f) };

    sortie_t *s = kcalloc(sizeof *s);
    s->max = 48 * 1024;
    s->t = kmalloc(s->max);
    s->n = snprintf(s->t, s->max, "BTYT1\n");
    if (*video) {
        char titre[200], chaine[80], vues[40], date[24];
        zone_t prim = objet(data, "\"videoPrimaryInfoRenderer\":");
        texte(objet(prim, "\"title\":"), "\"text\":\"", titre, sizeof titre, false);
        texte(objet(prim, "\"viewCount\":"), "\"simpleText\":\"", vues, sizeof vues, false);
        texte(objet(prim, "\"dateText\":"), "\"simpleText\":\"", date, sizeof date, false);
        zone_t prop = objet(data, "\"videoOwnerRenderer\":");
        texte(objet(prop, "\"title\":"), "\"text\":\"", chaine, sizeof chaine, false);
        s->n += snprintf(s->t + s->n, s->max - s->n, "T\t%s - YouTube\nI\t%s\t%s\t%s\t%s\t%s\t\n", titre, video, titre, chaine, vues, date);
        char *desc = kmalloc(4000);
        if (texte(objet(data, "\"attributedDescription\":"), "\"content\":\"", desc, 4000, true)) {
            char *l = desc;
            while (l && *l && s->n < s->max - 4200) {
                char *fin = l; while (*fin && *fin != '\n') fin++;
                char c = *fin; *fin = 0;
                for (char *q = l; *q; q++) if (*q == '\t') *q = ' ';
                s->n += snprintf(s->t + s->n, s->max - s->n, "D\t%s\n", l);
                l = c ? fin + 1 : 0;
            }
        }
        kfree(desc);
        memcpy(s->vus[s->nvus++], video, 11);             /* la vidéo ouverte n'est pas suggérée */
        lire_vignettes(s, data);
        lire_rendus(s, data, "\"compactVideoRenderer\":");
    } else {
        s->n += snprintf(s->t + s->n, s->max - s->n, "T\tYouTube\n");
        if (*recherche) s->n += snprintf(s->t + s->n, s->max - s->n, "Q\t%s\n", recherche);
        lire_rendus(s, data, "\"videoRenderer\":");
        if (!s->nvus) lire_vignettes(s, data);
    }
    char *out = s->t;
    *taille = s->n;
    bool rien = !s->nvus;
    kfree(s);
    if (rien) { kfree(out); return 0; }
    return out;
}
