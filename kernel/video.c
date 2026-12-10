/* BTOS — lecteur vidéo « BTV1 »
 *
 * La passerelle du PC (tools/passerelle-youtube.py) convertit la vidéo en un flux très simple :
 *   en-tête (22 octets) : "BTV1" largeur(u16) hauteur(u16) fps*100(u16) freq_audio(u32) duree_ms(u32) debut_ms(u32)
 *   paquets : type(1) horodatage_ms(u32) longueur(u32) données
 *             'V' = une image JPEG baseline, 'A' = PCM s16le stéréo, 'E' = fin
 * Le lecteur lit ce flux sans bloquer (connexion TCP n° 3), dans la boucle principale (wm_add_idle).
 * Horloge : le son réellement joué s'il y a une carte son, sinon la minuterie (ticks). */
#include "kernel.h"
#include "net.h"
#include "wm.h"
#include "jpeg.h"
#include "video.h"

#define SLOT 3
#define BAR_H 34

/* ---------------------------------------------------------------- son
 * Interface du pilote AC97 (kernel/son.c, écrit par Nathan). Tant que son pilote n'est pas là, ces versions
 * « faibles » répondent « pas de carte son » : le lecteur fonctionne alors sans le son. */
uint32_t snd_set_rate(uint32_t hz);
uint32_t snd_push(const int16_t *pcm, uint32_t trames);
uint32_t snd_queued_frames(void);
uint32_t snd_played_frames(void);
void     snd_stop(void);
__attribute__((weak)) uint32_t snd_set_rate(uint32_t hz) { (void)hz; return 0; }
__attribute__((weak)) uint32_t snd_push(const int16_t *pcm, uint32_t trames) { (void)pcm; return trames; }
__attribute__((weak)) uint32_t snd_queued_frames(void) { return 0; }
__attribute__((weak)) uint32_t snd_played_frames(void) { return 0; }
__attribute__((weak)) void     snd_stop(void) {}

/* ---------------------------------------------------------------- état */
enum { V_IDLE, V_CONNECT, V_HEADERS, V_HEAD, V_PLAY, V_END, V_PAUSE, V_ERROR };

struct video {
    char url[512];
    int state;
    bool dead, busy;
    uint32_t ip; uint16_t port; char path[440];
    int w, h, fps100;
    uint32_t rate, dur_ms, start_ms;
    uint32_t pos_ms;                    /* position affichée */
    /* paquet en cours */
    bool have_pkt; uint8_t ptype; uint32_t pts, plen;
    uint8_t *abuf; uint32_t aoff, alen, acap;   /* son en attente d'être accepté par la carte */
    /* horloge sans son */
    bool clock_run; uint32_t clock_t0, clock_base;
    uint32_t played_base;              /* trames déjà jouées au début de ce flux */
    /* image affichée */
    uint32_t *frame; int fw, fh;
    int shown, dropped;
    char msg[120];
    uint32_t hdr_match;                /* recherche de \r\n\r\n */
    uint32_t last_data;
    int bar_x, bar_w;                  /* barre de progression, relative au lecteur */
};

static video_t *cur;                    /* un seul lecteur à la fois */
static bool idle_on;

static void stream_close(video_t *v) {
    if (v->state >= V_CONNECT && v->state <= V_PLAY) {
        int old = tcp_use(SLOT);
        tcp_close();
        tcp_use(old);
    }
    if (v->rate) snd_stop();
    v->have_pkt = false;
    v->alen = v->aoff = 0;
}

static void video_free(video_t *v) {
    stream_close(v);
    if (v->frame) kfree(v->frame);
    if (v->abuf) kfree(v->abuf);
    kfree(v);
}

/* horloge de lecture en ms (position dans la vidéo) */
static uint32_t clock_ms(video_t *v) {
    if (v->rate) {
        uint32_t f = snd_played_frames() - v->played_base;
        return v->start_ms + (uint32_t)((uint64_t)f * 1000 / v->rate);
    }
    if (!v->clock_run) return v->clock_base;
    return v->clock_base + (ticks - v->clock_t0) * 10;
}

static uint16_t rd16(const uint8_t *p) { return p[0] | p[1] << 8; }
static uint32_t rd32(const uint8_t *p) { return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24; }

static void fail(video_t *v, const char *m) {
    stream_close(v);
    v->state = V_ERROR;
    snprintf(v->msg, sizeof v->msg, "%s", m);
    wm_dirty();
}

/* (re)démarre le flux à la position t_ms */
static void start_at(video_t *v, uint32_t t_ms) {
    stream_close(v);
    v->start_ms = v->pos_ms = t_ms;
    v->clock_run = false; v->clock_base = t_ms;
    v->hdr_match = 0;
    v->state = V_CONNECT;
    v->msg[0] = 0;
}

/* ---------------------------------------------------------------- lecture du flux */
static void do_connect(video_t *v) {
    uint32_t rate = snd_set_rate(24000);          /* 0 = pas de carte son */
    char req[700];
    snprintf(req, sizeof req, "GET %s&ar=%u&t=%u HTTP/1.0\r\nHost: passerelle\r\nUser-Agent: BTOS\r\n\r\n",
             v->path, rate, v->start_ms / 1000);
    v->busy = true;
    int old = tcp_use(SLOT);
    bool ok = tcp_connect(v->ip, v->port);         /* bloquant : la boucle tourne pendant l'attente */
    if (ok) { tcp_set_max(8 << 20); ok = tcp_send(req, strlen(req)); }
    tcp_use(old);
    v->busy = false;
    if (v->dead) return;
    if (!ok) { fail(v, "Passerelle injoignable : lancez tools/passerelle-youtube.sh sur le PC"); return; }
    v->rate = rate;
    v->played_base = snd_played_frames();
    v->state = V_HEADERS;
    v->last_data = ticks;
    snprintf(v->msg, sizeof v->msg, "Préparation de la vidéo par le PC...");
    wm_dirty();
}

/* traite ce qui est arrivé ; renvoie vrai s'il faut redessiner */
static bool pump(video_t *v) {
    bool redraw = false;
    int old = tcp_use(SLOT);
    uint8_t b[22];

    if (v->state == V_HEADERS) {                  /* saute les en-têtes HTTP */
        static const char fin[] = "\r\n\r\n";
        while (v->hdr_match < 4 && tcp_take(b, 1)) {
            if (b[0] == (uint8_t)fin[v->hdr_match]) v->hdr_match++;
            else v->hdr_match = b[0] == '\r' ? 1 : 0;
        }
        if (v->hdr_match == 4) v->state = V_HEAD;
    }
    if (v->state == V_HEAD && tcp_take(b, 22)) {
        if (memcmp(b, "BTV1", 4)) { tcp_use(old); fail(v, "La passerelle n'a pas envoyé de vidéo (voir son journal sur le PC)"); return true; }
        v->w = rd16(b + 4); v->h = rd16(b + 6); v->fps100 = rd16(b + 8);
        uint32_t r = rd32(b + 10), d = rd32(b + 14);
        v->start_ms = v->pos_ms = rd32(b + 18);
        v->clock_base = v->start_ms;
        if (d) v->dur_ms = d;
        if (!r) { if (v->rate) snd_stop(); v->rate = 0; }
        else if (r != v->rate) { tcp_use(old); fail(v, "Fréquence du son inattendue"); return true; }
        v->state = V_PLAY;
        v->msg[0] = 0;
        redraw = true;
    }
    if (v->state == V_PLAY) {
        for (int guard = 0; guard < 64; guard++) {
            /* son en attente : on le donne à la carte au fur et à mesure */
            if (v->aoff < v->alen) {
                uint32_t n = snd_push((const int16_t *)(v->abuf + v->aoff), (v->alen - v->aoff) / 4);
                v->aoff += n * 4;
                if (v->aoff < v->alen) break;
            }
            if (!v->have_pkt) {
                if (!tcp_take(b, 9)) break;
                /* les horodatages repartent de 0 au début de chaque flux (même après un « &t= ») */
                v->ptype = b[0]; v->pts = v->start_ms + rd32(b + 1); v->plen = rd32(b + 5);
                v->have_pkt = true;
                if (v->plen > (4u << 20)) { tcp_use(old); fail(v, "Flux vidéo invalide"); return true; }
            }
            if (v->ptype == 'E') { v->have_pkt = false; v->state = V_END; v->pos_ms = v->dur_ms ? v->dur_ms : v->pos_ms; redraw = true; break; }
            if (v->ptype == 'A') {
                if (v->rate && snd_queued_frames() > v->rate / 2) break;      /* une demi-seconde d'avance suffit */
                if ((uint32_t)tcp_avail() < v->plen) break;
                if (!v->rate) { tcp_take(0, v->plen); v->have_pkt = false; continue; }
                if (v->acap < v->plen) { if (v->abuf) kfree(v->abuf); v->acap = v->plen; v->abuf = kmalloc(v->acap); }
                tcp_take(v->abuf, v->plen);
                v->aoff = 0; v->alen = v->plen & ~3u;
                v->have_pkt = false;
                continue;
            }
            if (v->ptype == 'V') {
                if (!v->rate && !v->clock_run) { v->clock_run = true; v->clock_t0 = ticks; v->clock_base = v->pts; }
                uint32_t now = clock_ms(v);
                if (v->pts > now + 5) break;                        /* pas encore l'heure */
                if ((uint32_t)tcp_avail() < v->plen) break;         /* image pas encore arrivée */
                uint8_t *jp = kmalloc(v->plen);
                tcp_take(jp, v->plen);
                v->have_pkt = false;
                v->pos_ms = v->pts;
                if (v->pts + 250 < now) { v->dropped++; kfree(jp); continue; }   /* trop en retard : on saute */
                int fw, fh;
                uint32_t *px = jpeg_decode(jp, v->plen, &fw, &fh);
                kfree(jp);
                if (px) { if (v->frame) kfree(v->frame); v->frame = px; v->fw = fw; v->fh = fh; v->shown++; redraw = true; }
                break;                                              /* une image par tour de boucle */
            }
            /* type inconnu : on l'ignore */
            if ((uint32_t)tcp_avail() < v->plen) break;
            tcp_take(0, v->plen); v->have_pkt = false;
        }
        if (v->state == V_PLAY && !v->have_pkt && tcp_avail() == 0 && tcp_closed_by_peer()) {
            v->state = V_END; redraw = true;
        }
    }
    if (v->state == V_HEADERS || v->state == V_HEAD) {
        if (tcp_closed_by_peer() && tcp_avail() == 0) { tcp_use(old); fail(v, "La passerelle a fermé la connexion (voir son journal sur le PC)"); return true; }
        if ((ticks - v->last_data) > 100 * 120) { tcp_use(old); fail(v, "La passerelle ne répond pas"); return true; }
    }
    tcp_use(old);
    return redraw;
}

static void video_idle(void) {
    video_t *v = cur;
    if (!v || v->busy) return;
    if (v->dead) { cur = 0; video_free(v); return; }
    if (v->state == V_CONNECT) { do_connect(v); if (v->dead) { cur = 0; video_free(v); } return; }
    if (v->state >= V_HEADERS && v->state <= V_PLAY && pump(v)) wm_dirty();
}

/* ---------------------------------------------------------------- interface publique */
video_t *video_open(const char *url, int duree_s) {
    if (cur) video_close(cur);
    video_t *v = kcalloc(sizeof *v);
    strncpy(v->url, url, sizeof v->url - 1);
    v->dur_ms = duree_s > 0 ? (uint32_t)duree_s * 1000 : 0;
    /* http://hôte[:port]/chemin — l'hôte doit être une adresse IP (la passerelle : 10.0.2.2) */
    const char *p = url;
    if (!strncmp(p, "http://", 7)) p += 7;
    char host[64]; int n = 0;
    while (*p && *p != ':' && *p != '/' && n < 63) host[n++] = *p++;
    host[n] = 0;
    v->port = 80;
    if (*p == ':') { p++; v->port = 0; while (*p >= '0' && *p <= '9') v->port = v->port * 10 + (*p++ - '0'); }
    snprintf(v->path, sizeof v->path, "%s", *p ? p : "/");
    cur = v;
    if (!idle_on) { wm_add_idle(video_idle); idle_on = true; }
    if (!ip_parse(host, &v->ip)) { fail(v, "Adresse du flux vidéo invalide"); return v; }
    if (!strstr(v->path, "?")) {                 /* on ajoute ensuite « &ar=...&t=... » */
        int l = strlen(v->path);
        if (l < (int)sizeof v->path - 2) { v->path[l] = '?'; v->path[l + 1] = 0; }
    }
    start_at(v, 0);
    return v;
}

void video_close(video_t *v) {
    if (!v) return;
    if (v != cur) { video_free(v); return; }
    if (v->busy) { v->dead = true; return; }      /* la boucle le libérera après la connexion en cours */
    cur = 0;
    video_free(v);
}

static void fmt_time(char *out, int max, uint32_t ms) {
    uint32_t s = ms / 1000;
    if (s >= 3600) snprintf(out, max, "%u:%02u:%02u", s / 3600, s / 60 % 60, s % 60);
    else snprintf(out, max, "%u:%02u", s / 60, s % 60);
}

void video_draw(video_t *v, surface_t *s, int x, int y, int w, int h) {
    fill_round(s, x, y, w, h, 12, RGB(12, 14, 22));
    if (!v) return;
    int vh = h - BAR_H;
    /* image, mise à l'échelle en gardant les proportions */
    if (v->frame && v->fw > 0 && v->fh > 0) {
        int dw = w, dh = w * v->fh / v->fw;
        if (dh > vh) { dh = vh; dw = vh * v->fw / v->fh; }
        int ox = x + (w - dw) / 2, oy = y + (vh - dh) / 2;
        rect_t c = s->clip;
        int x0 = ox < c.x ? c.x : ox, y0 = oy < c.y ? c.y : oy;
        int x1 = ox + dw > c.x + c.w ? c.x + c.w : ox + dw;
        int y1 = oy + dh > c.y + c.h ? c.y + c.h : oy + dh;
        if (x0 < 0) x0 = 0;
        if (y0 < 0) y0 = 0;
        if (x1 > s->w) x1 = s->w;
        if (y1 > s->h) y1 = s->h;
        for (int yy = y0; yy < y1; yy++) {
            const uint32_t *src = v->frame + (yy - oy) * v->fh / dh * v->fw;
            uint32_t *dst = s->px + yy * s->w;
            int sx = (x0 - ox) * v->fw, step = v->fw;
            for (int xx = x0; xx < x1; xx++, sx += step) dst[xx] = src[sx / dw] | 0xFF000000u;
        }
    }
    /* messages et état */
    const char *m = v->msg[0] ? v->msg : 0;
    if (!m && v->state == V_END) m = "Fin de la vidéo - cliquez pour revoir";
    if (m) {
        int tw = text_width(font_bold, m);
        int bx = x + (w - tw) / 2 - 14, by = y + vh / 2 - 18;
        fill_round(s, bx, by, tw + 28, 36, 12, RGBA(255, 255, 255, 40));
        draw_text(s, font_bold, bx + 14, by + (36 - font_bold->height) / 2, m, v->state == V_ERROR ? RGB(255, 170, 150) : RGB(240, 242, 250));
    }
    if (v->state == V_PAUSE || v->state == V_END || (!v->frame && v->state != V_ERROR && !m)) {
        int cx = x + w / 2, cy = y + vh / 2 + (m ? 40 : 0);   /* bouton lecture */
        fill_circle(s, cx, cy, 30, RGBA(80, 120, 255, 210));
        for (int k = 0; k < 24; k++) { int hh = 24 - k; fill_rect(s, cx - 8 + k, cy - hh / 2, 1, hh, RGB(255, 255, 255)); }
    }
    /* barre de progression */
    int by = y + h - BAR_H;
    fill_rect(s, x + 10, by, w - 20, 1, RGBA(255, 255, 255, 30));
    char t1[16], t2[16], tt[40];
    uint32_t pos = v->state == V_PLAY ? clock_ms(v) : v->pos_ms;
    if (v->dur_ms && pos > v->dur_ms) pos = v->dur_ms;
    fmt_time(t1, sizeof t1, pos);
    fmt_time(t2, sizeof t2, v->dur_ms);
    snprintf(tt, sizeof tt, "%s / %s", t1, v->dur_ms ? t2 : "?");
    int tw = text_width(font_ui, tt);
    int bx = x + 16, bw = w - 32 - tw - 16;
    if (bw < 40) bw = 40;
    v->bar_x = 16; v->bar_w = bw;                    /* mémorisés pour video_click */
    fill_round(s, bx, by + 15, bw, 5, 2, RGBA(255, 255, 255, 60));
    if (v->dur_ms) {
        int fw = (int)((uint64_t)bw * pos / v->dur_ms);
        fill_round(s, bx, by + 15, fw < 5 ? 5 : fw, 5, 2, RGB(80, 120, 255));
        fill_circle(s, bx + fw, by + 17, 6, RGB(255, 255, 255));
    }
    draw_text(s, font_ui, x + w - 16 - tw, by + (BAR_H - font_ui->height) / 2, tt, RGB(230, 232, 245));
    /* rappel : c'est le PC qui prépare la vidéo */
    draw_text(s, font_ui, x + 12, y + 8, v->rate ? "Vidéo préparée par le PC (yt-dlp)" : "Vidéo préparée par le PC (yt-dlp) - sans son", RGBA(255, 255, 255, 110));
}

void video_click(video_t *v, int x, int y, int w, int h) {
    if (!v) return;
    if (y >= h - BAR_H && v->dur_ms) {               /* clic sur la barre : on se déplace */
        int bx = v->bar_x, bw = v->bar_w ? v->bar_w : w - 120;
        int rel = x - bx; if (rel < 0) rel = 0; if (rel > bw) rel = bw;
        uint32_t t = (uint32_t)((uint64_t)v->dur_ms * rel / bw);
        if (v->frame) { kfree(v->frame); v->frame = 0; }
        start_at(v, t);
        wm_dirty();
        return;
    }
    switch (v->state) {
    case V_PLAY: case V_HEADERS: case V_HEAD:
        v->pos_ms = v->state == V_PLAY ? clock_ms(v) : v->start_ms;
        stream_close(v);
        v->state = V_PAUSE;
        break;
    case V_PAUSE: start_at(v, v->pos_ms); break;
    case V_END: case V_ERROR: start_at(v, v->state == V_END ? 0 : v->pos_ms); break;
    }
    wm_dirty();
}
