/* BTOS — fonds d'écran, tous calculés (aucune image). Ils se dessinent à toute taille,
 * ce qui sert aussi aux vignettes des Réglages. */
#include "systeme.h"

const char *const NOMS_FONDS[NB_FONDS + 1] = { "violet", "ocean", "foret", "coucher", "nuit",
                                               "aurore", "dunes", "vagues", "monts", "graphite", 0 };

enum { HALOS, COLLINES, RUBANS };
typedef struct { uint8_t style; uint8_t c[5][3]; uint8_t haut[3], bas[3]; } fond_t;

static const fond_t FONDS[NB_FONDS] = {
    { HALOS, { {90,60,255}, {255,90,190}, {40,200,255}, {140,80,255}, {255,170,90} }, {12,16,48}, {30,14,70} },
    { HALOS, { {40,120,255}, {40,220,230}, {60,170,255}, {20,90,200}, {120,240,220} }, {8,20,48}, {10,40,70} },
    { HALOS, { {60,200,120}, {180,230,90}, {40,160,140}, {90,220,170}, {230,220,120} }, {8,28,20}, {16,48,30} },
    { HALOS, { {255,120,60}, {255,80,140}, {255,190,90}, {200,70,160}, {255,220,140} }, {40,14,30}, {70,24,40} },
    { HALOS, { {60,70,140}, {110,60,160}, {40,90,140}, {80,80,120}, {140,110,180} }, {6,8,16}, {12,12,24} },
    { RUBANS,   { {60,255,170}, {60,200,255}, {170,90,255}, {40,230,200}, {255,110,200} }, {4,8,28}, {10,34,54} },
    { COLLINES, { {232,150,96}, {206,112,80}, {168,82,70}, {122,58,62}, {80,40,54} }, {255,206,150}, {250,160,120} },
    { COLLINES, { {110,190,235}, {70,150,220}, {40,110,190}, {26,78,150}, {14,48,106} }, {206,236,255}, {150,205,245} },
    { COLLINES, { {120,134,180}, {92,104,152}, {68,76,122}, {46,52,92}, {26,30,62} }, {255,190,170}, {170,150,210} },
    { HALOS, { {90,96,112}, {120,126,142}, {70,76,92}, {100,104,118}, {140,146,160} }, {22,24,30}, {44,48,58} },
};

/* sinus sur 1024 pas, résultat entre -1024 et 1024 (approximation parabolique) */
static int osc(int a) {
    a &= 1023;
    int s = 1;
    if (a >= 512) { a -= 512; s = -1; }
    return s * (a * (512 - a) / 64);
}

static int borne(int v) { return v > 255 ? 255 : v < 0 ? 0 : v; }

void fond_dessiner(surface_t *s, int n) {
    const fond_t *f = &FONDS[n >= 0 && n < NB_FONDS ? n : 0];
    int W = s->w, H = s->h;
    if (W < 2 || H < 2) return;
    for (int y = 0; y < H; y++) {
        int t = y * 255 / H;
        int br = f->haut[0] + (f->bas[0] - f->haut[0]) * t / 255, bg = f->haut[1] + (f->bas[1] - f->haut[1]) * t / 255,
            bb = f->haut[2] + (f->bas[2] - f->haut[2]) * t / 255;
        for (int x = 0; x < W; x++) {
            int r = br, g = bg, b = bb;
            int u = x * 1024 / W, v = y * 1024 / H;       /* position indépendante de la taille */
            if (f->style == HALOS) {
                static const int pos[5][3] = { { 184, 307, 460 }, { 819, 225, 410 }, { 635, 870, 512 }, { 358, 973, 307 }, { 973, 717, 256 } };
                for (int i = 0; i < 5; i++) {
                    int dx = u - pos[i][0], dy = (v - pos[i][1]) * 3 / 4;
                    int d2 = dx * dx + dy * dy, r2 = pos[i][2] * pos[i][2];
                    if (d2 >= r2) continue;
                    int k = 255 - d2 / (r2 / 255);
                    k = k * k / 255 * 150 / 255;
                    r += f->c[i][0] * k / 255; g += f->c[i][1] * k / 255; b += f->c[i][2] * k / 255;
                }
                int bande = (x + y * 2) - W;               /* fine bande de lumière diagonale */
                if (bande > -60 && bande < 60) {
                    int k = 60 - (bande < 0 ? -bande : bande);
                    r += k / 3; g += k / 3; b += k / 3;
                }
            } else if (f->style == COLLINES) {
                /* cinq crêtes de plus en plus proches ; la plus basse recouvre les autres */
                for (int i = 0; i < 5; i++) {
                    int crete = 430 + i * 118 + osc(u * (9 + i * 3) / 10 + i * 271) * (70 - i * 8) / 1024
                              + osc(u * (23 + i) / 10 + i * 97) * 24 / 1024;
                    if (v < crete) continue;
                    int ombre = (v - crete) / 9; if (ombre > 26) ombre = 26;
                    r = f->c[i][0] - ombre; g = f->c[i][1] - ombre; b = f->c[i][2] - ombre;
                }
                if (f->style == COLLINES && v < 430) {      /* soleil bas */
                    int dx = u - 730, dy = (v - 270) * H / W;
                    int d2 = dx * dx + dy * dy;
                    if (d2 < 130 * 130) {
                        int k = d2 < 58 * 58 ? 90 : 90 - (d2 - 58 * 58) * 90 / (130 * 130 - 58 * 58);
                        r += k; g += k * 3 / 4; b += k / 3;
                    }
                }
            } else {
                for (int i = 0; i < 4; i++) {             /* voiles d'aurore */
                    int centre = 250 + i * 115 + osc(u * (12 + i * 2) / 10 + i * 330) * 130 / 1024 + osc(u * 31 / 10 + i * 120) * 35 / 1024;
                    int d = v - centre;
                    int larg = d < 0 ? 210 : 60;          /* monte doucement, s'arrête net en bas */
                    if (d < -larg || d > larg) continue;
                    int k = 255 - (d < 0 ? -d : d) * 255 / larg;
                    k = k * k / 255 * (170 + osc(u * 9 + i * 200) * 60 / 1024) / 255;
                    r += f->c[i][0] * k / 420; g += f->c[i][1] * k / 420; b += f->c[i][2] * k / 420;
                }
                unsigned h = (unsigned)(x * 374761393u + y * 668265263u);
                h = (h ^ (h >> 13)) * 1274126177u;
                if (v < 600 && (h & 1023) == 7) { int e = 60 + (h >> 24) % 150; r += e; g += e; b += e; }   /* étoiles */
            }
            s->px[y * W + x] = RGB(borne(r), borne(g), borne(b));
        }
    }
}
