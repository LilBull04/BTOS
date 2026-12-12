/* BTOS — préférences du système, enregistrées dans /Reglages/systeme.txt
 * (gardées d'un démarrage à l'autre quand BTOS est installé sur un disque). */
#include "systeme.h"
#include "wm.h"
#include "vfs.h"

#define FICHIER "/Reglages/systeme.txt"

prefs_t P = { .sombre = false, .transparence = true, .loupe = true, .masquer = false, .aimant = true, .icones = true,
              .h24 = true, .nuit = false, .widgets = true, .veille = 0, .azerty = true, .accent = 0, .fond = 0, .dock = 1, .luminosite = 100, .fuseau = 1 };

const uint32_t ACCENTS[NB_ACCENTS] = { RGB(58, 112, 246), RGB(150, 84, 220), RGB(216, 76, 140), RGB(226, 76, 68),
                                       RGB(214, 122, 16), RGB(22, 148, 112) };
const char *const NOMS_ACCENTS[NB_ACCENTS] = { "Bleu", "Violet", "Rose", "Rouge", "Orange", "Vert" };
uint32_t accent(void) { return ACCENTS[P.accent]; }

static const theme_t CLAIR = { RGB(236, 238, 246), RGB(246, 247, 252), RGB(255, 255, 255), RGB(255, 255, 255),
                               RGB(22, 25, 44), RGB(100, 106, 132), RGBA(60, 70, 120, 36) };
static const theme_t SOMBRE = { RGB(22, 24, 34), RGB(30, 32, 45), RGB(43, 46, 63), RGB(36, 38, 53),
                                RGB(238, 240, 250), RGB(155, 161, 188), RGBA(200, 205, 255, 34) };
const theme_t *theme_ui(void) { return P.sombre ? &SOMBRE : &CLAIR; }

static const struct { const char *nom; size_t off; bool booleen; int min, max; } CLES[] = {
#define B(n) { #n, __builtin_offsetof(prefs_t, n), true, 0, 1 }
#define E(n, a, z) { #n, __builtin_offsetof(prefs_t, n), false, a, z }
    B(sombre), B(transparence), B(loupe), B(masquer), B(aimant), B(icones), B(h24), B(nuit), B(widgets), B(azerty), E(veille, 0, 60),
    E(accent, 0, NB_ACCENTS - 1), E(fond, 0, NB_FONDS), E(dock, 0, 2), E(luminosite, 30, 100), E(fuseau, -12, 14),
};
#define NB_CLES (int)(sizeof CLES / sizeof *CLES)

static char presse[4096];
void presse_copier(const char *t, int n) {
    if (n > (int)sizeof presse - 1) {
        n = sizeof presse - 1;
        while (n > 0 && ((uint8_t)t[n] & 0xC0) == 0x80) n--;        /* pas au milieu d'une lettre */
    }
    memcpy(presse, t, n);
    presse[n] = 0;
}
const char *presse_texte(void) { return presse; }

static void appliquer(void) {
    kbd_azerty = P.azerty;
    tz_offset = P.fuseau;
}

void prefs_lire(void) {
    vfs_file_t *f = vfs_find(FICHIER);
    if (f) {
        const char *p = (const char *)f->data, *fin = p + f->size;
        while (p < fin) {
            const char *e = p; while (e < fin && *e != '\n') e++;
            if (e - p > 6 && !strncmp(p, "image ", 6)) {
                int n = e - p - 6 < (int)sizeof P.image - 1 ? e - p - 6 : (int)sizeof P.image - 1;
                memcpy(P.image, p + 6, n); P.image[n] = 0;
            }
            for (int i = 0; i < NB_CLES; i++) {
                int n = strlen(CLES[i].nom);
                if (e - p <= n + 1 || strncmp(p, CLES[i].nom, n) || p[n] != ' ') continue;
                const char *v = p + n + 1;
                int signe = 1, x = 0;
                if (*v == '-') { signe = -1; v++; }
                while (v < e && *v >= '0' && *v <= '9' && x < 1000) x = x * 10 + *v++ - '0';
                x *= signe;
                if (x < CLES[i].min || x > CLES[i].max) continue;
                char *dst = (char *)&P + CLES[i].off;
                if (CLES[i].booleen) *(bool *)dst = x; else *(int *)dst = x;
            }
            p = e + 1;
        }
    }
    appliquer();
}

void prefs_enregistrer(void) {
    char t[800];
    int n = 0;
    for (int i = 0; i < NB_CLES; i++) {
        const char *src = (const char *)&P + CLES[i].off;
        n += snprintf(t + n, sizeof t - n, "%s %d\n", CLES[i].nom, CLES[i].booleen ? *(const bool *)src : *(const int *)src);
    }
    if (P.image[0]) n += snprintf(t + n, sizeof t - n, "image %s\n", P.image);
    appliquer();
    vfs_write(FICHIER, t, n);
    wm_dirty();
}
