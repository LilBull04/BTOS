/* BTOS — « Dessin » (peindre et enregistrer une image) et « Horloge » (heures du monde,
 * chronomètre, minuteur avec alarme). */
#include "systeme.h"
#include "wm.h"
#include "vfs.h"
#include "son.h"
#include "images.h"
#include "creation.h"

static bool dans(rect_t r, int x, int y) { return x >= r.x && y >= r.y && x < r.x + r.w && y < r.y + r.h; }

/* ================================================================ sons */
/* suite de notes (fréquences en Hz, 0 pour finir), jouées d'un trait si une carte son est là */
void son_notes(const int *hz, int ms_par_note) {
    if (!snd_present() || !snd_volume()) return;
    uint32_t f = snd_set_rate(48000);
    if (!f) return;
    int nb = 0; while (hz[nb]) nb++;
    uint32_t par = f * ms_par_note / 1000, total = par * nb;
    int16_t *pcm = kmalloc(total * 4);
    if (!pcm) return;
    for (int n = 0; n < nb; n++) {
        uint32_t pas = (uint32_t)hz[n] * 65536u / f * 65536u, phase = 0;     /* 2^32 = une période */
        for (uint32_t i = 0; i < par; i++) {
            phase += pas;
            int t = phase >> 16;                                   /* onde triangulaire, douce */
            int v = t < 32768 ? t * 2 - 32768 : 98303 - t * 2;
            int env = i < 480 ? (int)i * 256 / 480 : (int)((par - i) * 256 / (par - 480 > 0 ? par - 480 : 1));
            if (env > 256) env = 256;
            v = v / 6 * env / 256;
            pcm[(n * par + i) * 2] = pcm[(n * par + i) * 2 + 1] = v;
        }
    }
    snd_push(pcm, total);
    kfree(pcm);
}

/* ================================================================ dessin */
#define TL 640
#define TH_ 420
static const uint32_t COULEURS[] = { RGB(20, 22, 34), RGB(255, 255, 255), RGB(226, 60, 60), RGB(240, 140, 30), RGB(250, 205, 40),
                                     RGB(46, 170, 80), RGB(30, 170, 190), RGB(50, 110, 240), RGB(140, 80, 220), RGB(230, 90, 160),
                                     RGB(130, 90, 60), RGB(140, 144, 160) };
#define NC 12
static const int TAILLES[] = { 2, 5, 10, 22 };
enum { O_PINCEAU, O_GOMME, O_LIGNE, O_RECTANGLE, O_POT };
static const char *OUTILS[] = { "Pinceau", "Gomme", "Ligne", "Cadre", "Remplir" };
typedef struct {
    surface_t *toile, *avant;      /* « avant » : pour annuler */
    int couleur, taille, outil, x0, y0, px, py;
    bool trace, annulable;
} dessin_t;

static void point(surface_t *s, int x, int y, int d, uint32_t c) {
    if (d <= 2) fill_rect(s, x - d / 2, y - d / 2, d, d, c);
    else fill_round(s, x - d / 2, y - d / 2, d, d, d / 2, c);
}
static void trait(surface_t *s, int x0, int y0, int x1, int y1, int d, uint32_t c) {
    int dx = x1 - x0, dy = y1 - y0, n = (dx < 0 ? -dx : dx) > (dy < 0 ? -dy : dy) ? (dx < 0 ? -dx : dx) : (dy < 0 ? -dy : dy);
    int pas = d > 8 ? d / 6 : 1;
    for (int i = 0; i <= n; i += pas) point(s, x0 + (n ? dx * i / n : 0), y0 + (n ? dy * i / n : 0), d, c);
    point(s, x1, y1, d, c);
}
static void remplir(surface_t *s, int x, int y, uint32_t c) {
    if (x < 0 || y < 0 || x >= TL || y >= TH_) return;
    uint32_t cible = s->px[y * TL + x];
    if (cible == c) return;
    int *pile = kmalloc(TL * TH_ * sizeof(int));
    if (!pile) return;
    int n = 0;
    s->px[y * TL + x] = c; pile[n++] = y * TL + x;
    while (n) {
        int i = pile[--n], cx = i % TL, cy = i / TL;
        static const int dx[4] = { 1, -1, 0, 0 }, dy[4] = { 0, 0, 1, -1 };
        for (int k = 0; k < 4; k++) {
            int u = cx + dx[k], v = cy + dy[k];
            if (u < 0 || v < 0 || u >= TL || v >= TH_ || s->px[v * TL + u] != cible) continue;
            s->px[v * TL + u] = c;                       /* marqué avant d'empiler : chaque point une fois */
            pile[n++] = v * TL + u;
        }
    }
    kfree(pile);
}

static rect_t toile_rect(rect_t c) { return (rect_t){ (c.w - TL) / 2 < 4 ? 4 : (c.w - TL) / 2, 52, TL, TH_ }; }
static rect_t outil_rect(int i) { return (rect_t){ 8 + i * 70, 10, 66, 30 }; }
static rect_t action_rect(rect_t c, int i) { return (rect_t){ c.w - 278 + i * 92, 10, 86, 30 }; }
static rect_t couleur_rect(rect_t c, int i) { return (rect_t){ 12 + i * 30, c.h - 40, 26, 26 }; }
static rect_t taille_rect(rect_t c, int i) { return (rect_t){ c.w - 160 + i * 38, c.h - 42, 34, 30 }; }

static void dessin_peindre(window_t *w, surface_t *s, rect_t c) {
    dessin_t *g = w->data;
    const theme_t *T = theme_ui();
    fill_round(s, c.x, c.y, c.w, c.h, 10, T->panneau);
    for (int i = 0; i < 5; i++) {
        rect_t r = outil_rect(i); r.x += c.x; r.y += c.y;
        fill_round(s, r.x, r.y, r.w, r.h, 8, g->outil == i ? accent() : T->carte);
        draw_text_center(s, font_ui, r, OUTILS[i], g->outil == i ? RGB(255, 255, 255) : T->texte);
    }
    static const char *actions[] = { "Annuler", "Effacer", "Enregistrer" };
    for (int i = 0; i < 3; i++) {
        rect_t r = action_rect(c, i); r.x += c.x; r.y += c.y;
        fill_round(s, r.x, r.y, r.w, r.h, 8, i == 2 ? accent() : T->carte);
        draw_text_center(s, font_ui, r, actions[i], i == 2 ? RGB(255, 255, 255) : i == 0 && !g->annulable ? T->doux : T->texte);
    }
    rect_t t = toile_rect(c); t.x += c.x; t.y += c.y;
    surface_t k = *s; set_clip(&k, (rect_t){ c.x, c.y + 48, c.w, c.h - 96 });
    for (int y = 0; y < TH_; y++) {                           /* la toile n'est jamais assombrie */
        int ty = t.y + y;
        if (ty < k.clip.y || ty >= k.clip.y + k.clip.h) continue;
        int x0 = 0, x1 = TL;
        if (t.x + x0 < k.clip.x) x0 = k.clip.x - t.x;
        if (t.x + x1 > k.clip.x + k.clip.w) x1 = k.clip.x + k.clip.w - t.x;
        if (x1 > x0) memcpy(&s->px[ty * s->w + t.x + x0], &g->toile->px[y * TL + x0], (x1 - x0) * 4);
    }
    for (int i = 0; i < NC; i++) {
        rect_t r = couleur_rect(c, i); r.x += c.x; r.y += c.y;
        int n = s->nuit; s->nuit = 0;
        fill_round(s, r.x, r.y, r.w, r.h, 13, COULEURS[i]);
        stroke_round(s, r.x, r.y, r.w, r.h, 13, RGBA(0, 0, 0, 60));
        s->nuit = n;
        if (g->couleur == i) stroke_round(s, r.x - 3, r.y - 3, r.w + 6, r.h + 6, 16, accent());
    }
    for (int i = 0; i < 4; i++) {
        rect_t r = taille_rect(c, i); r.x += c.x; r.y += c.y;
        fill_round(s, r.x, r.y, r.w, r.h, 8, g->taille == i ? accent() : T->carte);
        int d = TAILLES[i] > 18 ? 18 : TAILLES[i] + 1;
        fill_round(s, r.x + (r.w - d) / 2, r.y + (r.h - d) / 2, d, d, d / 2, g->taille == i ? RGB(255, 255, 255) : T->texte);
    }
}

static void dessin_annuler(dessin_t *g) {
    if (!g->annulable) return;
    uint32_t *t = g->toile->px; g->toile->px = g->avant->px; g->avant->px = t;
}

static void dessin_souris(window_t *w, int ev, int x, int y) {
    dessin_t *g = w->data;
    rect_t c = wm_client(w), t = toile_rect(c);
    int u = x - t.x, v = y - t.y;
    uint32_t col = g->outil == O_GOMME ? RGB(255, 255, 255) : COULEURS[g->couleur];
    int d = g->outil == O_GOMME ? TAILLES[g->taille] * 2 + 4 : TAILLES[g->taille];
    if (ev == EV_UP) { g->trace = false; return; }
    if (ev == EV_MOVE) {
        if (!g->trace) return;
        if (g->outil == O_PINCEAU || g->outil == O_GOMME) { trait(g->toile, g->px, g->py, u, v, d, col); g->px = u; g->py = v; }
        else {                                            /* aperçu : on repart de l'image d'avant */
            memcpy(g->toile->px, g->avant->px, TL * TH_ * 4);
            if (g->outil == O_LIGNE) trait(g->toile, g->x0, g->y0, u, v, d, col);
            else {
                trait(g->toile, g->x0, g->y0, u, g->y0, d, col); trait(g->toile, u, g->y0, u, v, d, col);
                trait(g->toile, u, v, g->x0, v, d, col); trait(g->toile, g->x0, v, g->x0, g->y0, d, col);
            }
        }
        wm_dirty();
        return;
    }
    if (ev != EV_DOWN && ev != EV_DBLCLICK) return;
    wm_dirty();
    for (int i = 0; i < 5; i++) if (dans(outil_rect(i), x, y)) { g->outil = i; return; }
    if (dans(action_rect(c, 0), x, y)) { dessin_annuler(g); return; }
    if (dans(action_rect(c, 1), x, y)) {
        memcpy(g->avant->px, g->toile->px, TL * TH_ * 4); g->annulable = true;
        memset(g->toile->px, 0xFF, TL * TH_ * 4);
        return;
    }
    if (dans(action_rect(c, 2), x, y)) { image_enregistrer(g->toile, "Dessin.bmp"); return; }
    for (int i = 0; i < NC; i++) if (dans(couleur_rect(c, i), x, y)) { g->couleur = i; if (g->outil == O_GOMME) g->outil = O_PINCEAU; return; }
    for (int i = 0; i < 4; i++) if (dans(taille_rect(c, i), x, y)) { g->taille = i; return; }
    if (u < 0 || v < 0 || u >= TL || v >= TH_ || y < 48 || y >= c.h - 48) return;
    memcpy(g->avant->px, g->toile->px, TL * TH_ * 4); g->annulable = true;
    if (g->outil == O_POT) { remplir(g->toile, u, v, col); return; }
    g->trace = true; g->x0 = g->px = u; g->y0 = g->py = v;
    if (g->outil == O_PINCEAU || g->outil == O_GOMME) point(g->toile, u, v, d, col);
}

static void dessin_touche(window_t *w, int k) {
    dessin_t *g = w->data;
    if (k == KEY_CTRL + 's') image_enregistrer(g->toile, "Dessin.bmp");
    else if (k == '\b') dessin_annuler(g);
}
static void dessin_fermer(window_t *w) {
    dessin_t *g = w->data;
    surface_free(g->toile); surface_free(g->avant);
    kfree(g); w->data = 0;
}

window_t *app_dessin(void) {
    int l = TL + 24 < screen.w - 20 ? TL + 24 : screen.w - 20, h = TH_ + 96 + TITLE_H + 8;
    if (h > screen.h - 90) h = screen.h - 90;
    window_t *w = wm_open("Dessin", ICON_DESSIN, l, h);
    w->y = 44;
    dessin_t *g = kcalloc(sizeof *g);
    g->toile = surface_new(TL, TH_); g->avant = surface_new(TL, TH_);
    memset(g->toile->px, 0xFF, TL * TH_ * 4);
    g->taille = 1;
    w->data = g;
    w->paint = dessin_peindre; w->mouse = dessin_souris; w->key = dessin_touche; w->on_close = dessin_fermer;
    return w;
}

/* ================================================================ horloge */
typedef struct {
    int onglet;
    bool chrono_marche; uint32_t chrono_depart, chrono_cumul;
    uint32_t tours[8]; int ntours;
    int reglage;                       /* minutes choisies */
    bool minuteur_marche; uint32_t fin, reste;
} horloge_t;
static window_t *horloge;
static horloge_t H;                    /* garde le minuteur même fenêtre fermée */

static uint32_t chrono_ms(void) { return (H.chrono_cumul + (H.chrono_marche ? ticks - H.chrono_depart : 0)) * 10; }
static uint32_t minuteur_reste(void) {
    if (H.minuteur_marche) return (int32_t)(H.fin - ticks) > 0 ? H.fin - ticks : 0;
    return H.reste ? H.reste : (uint32_t)H.reglage * 6000;
}
static void format_duree(uint32_t ms, char *t, int n, bool centiemes) {
    uint32_t s = ms / 1000;
    if (centiemes) snprintf(t, n, "%02u:%02u,%02u", s / 60, s % 60, ms / 10 % 100);
    else snprintf(t, n, "%02u:%02u", s / 60, s % 60);
}

static rect_t onglet_rect(rect_t c, int i) { int l = (c.w - 40) / 3; return (rect_t){ 20 + i * l, 10, l, 32 }; }
static rect_t gros_bouton(rect_t c, int i) { return (rect_t){ c.w / 2 - 130 + i * 134, 140, 126, 38 }; }
static rect_t preset(rect_t c, int i) { return (rect_t){ c.w / 2 - 172 + i * 70, 190, 64, 32 }; }
static const int PRESETS[5] = { 1, 3, 5, 10, 25 };

static void bouton(surface_t *s, rect_t c, rect_t r, const char *t, bool fort) {
    r.x += c.x; r.y += c.y;
    fill_round(s, r.x, r.y, r.w, r.h, 10, fort ? accent() : theme_ui()->carte);
    draw_text_center(s, font_ui, r, t, fort ? RGB(255, 255, 255) : theme_ui()->texte);
}

static void horloge_peindre(window_t *w, surface_t *s, rect_t c) {
    const theme_t *T = theme_ui();
    fill_round(s, c.x, c.y, c.w, c.h, 10, T->fond);
    static const char *noms[] = { "Monde", "Chronomètre", "Minuteur" };
    for (int i = 0; i < 3; i++) {
        rect_t r = onglet_rect(c, i); r.x += c.x; r.y += c.y;
        fill_round(s, r.x + 2, r.y, r.w - 4, r.h, 9, H.onglet == i ? accent() : T->carte);
        draw_text_center(s, font_ui, r, noms[i], H.onglet == i ? RGB(255, 255, 255) : T->texte);
    }
    char t[48];
    if (H.onglet == 0) {
        static const struct { const char *ville; int u; } V[] = { { "Paris", 1 }, { "Londres", 0 }, { "New York", -5 }, { "Los Angeles", -8 },
                                                                  { "Dubaï", 4 }, { "Tokyo", 9 } };
        rtc_time_t h; rtc_read(&h);                        /* l'horloge de la machine est en UTC */
        for (int i = 0; i < 6; i++) {
            rect_t r = { c.x + 16, c.y + 54 + i * 44, c.w - 32, 40 };
            if (r.y + r.h > c.y + c.h) break;
            fill_round(s, r.x, r.y, r.w, r.h, 10, T->carte);
            draw_text(s, font_ui, r.x + 14, r.y + (r.h - font_ui->height) / 2, V[i].ville, T->texte);
            int heure = (h.hour + V[i].u + 48) % 24;
            snprintf(t, sizeof t, "%02d:%02d", heure, h.min);
            draw_text(s, font_h2, r.x + r.w - 14 - text_width(font_h2, t), r.y + (r.h - font_h2->height) / 2, t,
                      heure >= 7 && heure < 20 ? T->texte : T->doux);
        }
    } else if (H.onglet == 1) {
        format_duree(chrono_ms(), t, sizeof t, true);
        draw_text_center(s, font_big, (rect_t){ c.x, c.y + 70, c.w, 40 }, t, T->texte);
        bouton(s, c, gros_bouton(c, 0), H.chrono_marche ? "Arrêter" : "Démarrer", true);
        bouton(s, c, gros_bouton(c, 1), H.chrono_marche ? "Tour" : "Remettre à zéro", false);
        for (int i = 0; i < H.ntours && i < 8; i++) {
            char d[24]; format_duree(H.tours[i], d, sizeof d, true);
            snprintf(t, sizeof t, "Tour %d : %s", H.ntours - i, d);
            int y = c.y + 194 + i * 22;
            if (y + 20 < c.y + c.h) draw_text_center(s, font_ui, (rect_t){ c.x, y, c.w, 20 }, t, T->doux);
        }
    } else {
        format_duree(minuteur_reste() * 10 + (H.minuteur_marche ? 990 : 0), t, sizeof t, false);
        draw_text_center(s, font_big, (rect_t){ c.x, c.y + 70, c.w, 40 }, t, T->texte);
        bouton(s, c, gros_bouton(c, 0), H.minuteur_marche ? "Pause" : "Démarrer", true);
        bouton(s, c, gros_bouton(c, 1), "Annuler", false);
        for (int i = 0; i < 5; i++) {
            snprintf(t, sizeof t, "%d min", PRESETS[i]);
            bouton(s, c, preset(c, i), t, H.reglage == PRESETS[i]);
        }
    }
    (void)w;
}

static void horloge_souris(window_t *w, int ev, int x, int y) {
    if (ev != EV_DOWN && ev != EV_DBLCLICK) return;
    rect_t c = wm_client(w);
    wm_dirty();
    for (int i = 0; i < 3; i++) if (dans(onglet_rect(c, i), x, y)) { H.onglet = i; return; }
    if (H.onglet == 1) {
        if (dans(gros_bouton(c, 0), x, y)) {
            if (H.chrono_marche) { H.chrono_cumul += ticks - H.chrono_depart; H.chrono_marche = false; }
            else { H.chrono_depart = ticks; H.chrono_marche = true; }
        } else if (dans(gros_bouton(c, 1), x, y)) {
            if (H.chrono_marche) {
                memmove(H.tours + 1, H.tours, 7 * sizeof H.tours[0]);
                H.tours[0] = chrono_ms(); H.ntours++;
            } else { H.chrono_cumul = 0; H.ntours = 0; }
        }
    } else if (H.onglet == 2) {
        if (dans(gros_bouton(c, 0), x, y)) {
            if (H.minuteur_marche) { H.reste = minuteur_reste(); H.minuteur_marche = false; }
            else { H.fin = ticks + minuteur_reste(); H.minuteur_marche = true; H.reste = 0; }
        } else if (dans(gros_bouton(c, 1), x, y)) { H.minuteur_marche = false; H.reste = 0; }
        else for (int i = 0; i < 5; i++)
            if (dans(preset(c, i), x, y)) { H.reglage = PRESETS[i]; H.minuteur_marche = false; H.reste = 0; }
    }
}

static void horloge_battement(void) {
    static uint32_t dernier;
    if (H.minuteur_marche && (int32_t)(ticks - H.fin) >= 0) {
        H.minuteur_marche = false; H.reste = 0;
        wm_notify("Minuteur terminé !");
        static const int alarme[] = { 880, 1175, 880, 1175, 880, 1175, 0 };
        son_notes(alarme, 180);
        app_horloge();
        H.onglet = 2;
    }
    if (!horloge || !wm_alive(horloge) || horloge->minimized) return;
    uint32_t periode = H.onglet == 1 && H.chrono_marche ? 10 : 50;
    if (ticks - dernier >= periode) { dernier = ticks; if (H.onglet != 1 || H.chrono_marche) wm_dirty(); }
}
static void horloge_fermer(window_t *w) { (void)w; horloge = 0; }

void horloge_demarrer(void) {                       /* le minuteur sonne même si la fenêtre est fermée */
    H.reglage = 5;
    wm_add_idle(horloge_battement);
}

window_t *app_horloge(void) {
    if (horloge && wm_alive(horloge)) { wm_focus(horloge); return horloge; }
    window_t *w = wm_open("Horloge", ICON_HORLOGE, 420, 400);
    w->paint = horloge_peindre; w->mouse = horloge_souris; w->on_close = horloge_fermer;
    w->data = &H;
    horloge = w;
    return w;
}

/* ================================================================ piano
 * Deux octaves ; au clavier, la rangée du milieu donne les touches blanches et celle du haut les noires. */
static const int BLANCHES[15] = { 262, 294, 330, 349, 392, 440, 494, 523, 587, 659, 698, 784, 880, 988, 1047 };
static const int NOIRES[14] = { 277, 311, 0, 370, 415, 466, 0, 554, 622, 0, 740, 831, 932, 0 };
static const char CLES_B[] = "qsdfghjklm";
static const char CLES_N[] = "ze\0tyu\0op";
typedef struct { int enfoncee; uint32_t depuis; } piano_t;      /* 1..15 blanche, 101..114 noire */
static window_t *piano;

static void jouer(int hz) { int n[2] = { hz, 0 }; snd_stop(); son_notes(n, 320); }

static rect_t blanche(rect_t c, int i) { int l = (c.w - 24) / 15; return (rect_t){ 12 + i * l, 56, l - 2, c.h - 68 }; }
static rect_t noire(rect_t c, int i) { int l = (c.w - 24) / 15; return (rect_t){ 12 + (i + 1) * l - l * 3 / 10 - 1, 56, l * 6 / 10, (c.h - 68) * 6 / 10 }; }

static void enfoncer(window_t *w, int k) {
    piano_t *p = w->data;
    p->enfoncee = k; p->depuis = ticks;
    jouer(k > 100 ? NOIRES[k - 101] : BLANCHES[k - 1]);
    wm_dirty();
}

static void piano_peindre(window_t *w, surface_t *s, rect_t c) {
    piano_t *p = w->data;
    fill_round(s, c.x, c.y, c.w, c.h, 10, RGB(32, 30, 40));
    draw_text(s, font_h2, c.x + 16, c.y + 16, "Piano", RGB(245, 245, 250));
    const char *aide = snd_present() ? (snd_volume() ? "Souris ou clavier (Q S D F... et Z E T Y U)" : "Le son est coupé") : "Aucune carte son détectée";
    draw_text(s, font_ui, c.x + c.w - 16 - text_width(font_ui, aide), c.y + 20, aide, RGB(170, 170, 190));
    for (int i = 0; i < 15; i++) {
        rect_t r = blanche(c, i); r.x += c.x; r.y += c.y;
        fill_round(s, r.x, r.y, r.w, r.h, 6, p->enfoncee == i + 1 ? accent() : RGB(250, 250, 252));
    }
    for (int i = 0; i < 14; i++) {
        if (!NOIRES[i]) continue;
        rect_t r = noire(c, i); r.x += c.x; r.y += c.y;
        fill_round(s, r.x, r.y, r.w, r.h, 5, p->enfoncee == i + 101 ? accent() : RGB(22, 22, 30));
    }
}

static void piano_souris(window_t *w, int ev, int x, int y) {
    if (ev != EV_DOWN && ev != EV_DBLCLICK) return;
    rect_t c = wm_client(w);
    for (int i = 0; i < 14; i++) if (NOIRES[i] && dans(noire(c, i), x, y)) { enfoncer(w, 101 + i); return; }
    for (int i = 0; i < 15; i++) if (dans(blanche(c, i), x, y)) { enfoncer(w, 1 + i); return; }
}
static void piano_touche(window_t *w, int k) {
    if (k >= 'A' && k <= 'Z') k += 32;
    for (int i = 0; CLES_B[i]; i++) if (CLES_B[i] == k) { enfoncer(w, 1 + i); return; }
    for (int i = 0; i < (int)sizeof CLES_N - 1; i++) if (CLES_N[i] == k && NOIRES[i]) { enfoncer(w, 101 + i); return; }
}
static void piano_battement(void) {
    if (!piano || !wm_alive(piano)) return;
    piano_t *p = piano->data;
    if (p->enfoncee && ticks - p->depuis > 25) { p->enfoncee = 0; wm_dirty(); }
}
static void piano_fermer(window_t *w) { snd_stop(); kfree(w->data); w->data = 0; piano = 0; }

window_t *app_piano(void) {
    static bool inactif;
    if (piano && wm_alive(piano)) { wm_focus(piano); return piano; }
    if (!inactif) { inactif = true; wm_add_idle(piano_battement); }
    window_t *w = wm_open("Piano", ICON_PIANO, 640, 280);
    w->data = kcalloc(sizeof(piano_t));
    w->paint = piano_peindre; w->mouse = piano_souris; w->key = piano_touche; w->on_close = piano_fermer;
    piano = w;
    return w;
}
