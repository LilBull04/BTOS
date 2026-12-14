/* BTOS — Écran distant : client du protocole RFB (VNC), écrit de zéro d'après la RFC 6143.
 * Affiche en direct l'écran d'un programme qui tourne sur un autre ordinateur (par exemple
 * Chrome sur le PC qui héberge BTOS) et lui renvoie la souris et le clavier.
 * Le rendu des pages est donc fait par l'autre ordinateur, pas par BTOS. */
#include "wm.h"
#include "net.h"

#define SLOT 1                       /* emplacement TCP réservé à l'écran distant */
#define BAR_H 30

enum { V_OFF, V_CONNECTING, V_RUN, V_ERROR };
enum { P_TYPE, P_UPDATE, P_RECT, P_RAW, P_COPY, P_SKIP, P_CUT, P_COLMAP };

typedef struct {
    window_t *win;
    char host[64]; int port;
    int state;
    int fw, fh; uint32_t *fb;
    char name[64], msg[200];
    /* analyse du flux */
    int ps, rects, rx, ry, rw, rh, row, enc;
    int skip;
    uint32_t last_req, frames;
    uint8_t buttons;
    int lastx, lasty;
} vnc_t;

static vnc_t V;

static int run_slot(int s) { return tcp_use(s); }

static bool send_bytes(const void *d, int n) {
    int prev = run_slot(SLOT);
    bool ok = tcp_alive() && tcp_send(d, n);
    run_slot(prev);
    return ok;
}

static void put16(uint8_t *p, int v) { p[0] = v >> 8; p[1] = v; }
static void put32(uint8_t *p, uint32_t v) { p[0] = v >> 24; p[1] = v >> 16; p[2] = v >> 8; p[3] = v; }
static int get16(const uint8_t *p) { return (p[0] << 8) | p[1]; }
static uint32_t get32(const uint8_t *p) { return (uint32_t)p[0] << 24 | p[1] << 16 | p[2] << 8 | p[3]; }

static void request_update(bool incremental) {
    uint8_t m[10] = { 3, incremental };
    put16(m + 2, 0); put16(m + 4, 0); put16(m + 6, V.fw); put16(m + 8, V.fh);
    send_bytes(m, 10);
    V.last_req = ticks;
}

static void fail(const char *m) {
    snprintf(V.msg, sizeof V.msg, "%s", m);
    V.state = V_ERROR;
    int prev = run_slot(SLOT); tcp_close(); run_slot(prev);
    wm_dirty();
}

/* poignée de main RFB (bloquante, l'interface reste fluide pendant l'attente) */
static void vnc_connect(void) {
    uint32_t ip;
    V.state = V_CONNECTING;
    snprintf(V.msg, sizeof V.msg, "Connexion à %s:%d...", V.host, V.port);
    wm_dirty(); wm_pump();
    if (!net.configured) { fail("Pas de connexion réseau."); return; }
    if (!dns_resolve(V.host, &ip)) { fail("Adresse introuvable."); return; }
    int prev = run_slot(SLOT);
    if (!tcp_connect(ip, V.port)) {
        run_slot(prev);
        fail("Aucun écran distant ne répond. Sur ton PC, lance d'abord le script tools/chrome-distant.sh (voir le README).");
        return;
    }
    tcp_set_max(16 << 20);
    uint8_t b[64];
    char err[160] = "";
    if (!tcp_read_exact(b, 12, 5000) || memcmp(b, "RFB ", 4)) { snprintf(err, sizeof err, "Ce serveur ne parle pas le protocole VNC."); goto bad; }
    bool v33 = b[10] == '3' && b[6] == '3' && b[7] == '.' && b[8] == '0' && b[9] == '0' && b[10] < '7';
    tcp_send(v33 ? "RFB 003.003\n" : "RFB 003.008\n", 12);
    if (v33) {
        if (!tcp_read_exact(b, 4, 5000) || get32(b) != 1) { snprintf(err, sizeof err, "Le serveur demande un mot de passe (pas encore pris en charge)."); goto bad; }
    } else {
        if (!tcp_read_exact(b, 1, 5000)) goto io;
        int n = b[0]; bool none = false;
        if (!n) { snprintf(err, sizeof err, "Le serveur refuse la connexion."); goto bad; }
        if (n > 32 || !tcp_read_exact(b + 1, n, 5000)) goto io;
        for (int i = 1; i <= n; i++) if (b[i] == 1) none = true;
        if (!none) { snprintf(err, sizeof err, "Le serveur demande un mot de passe (pas encore pris en charge)."); goto bad; }
        uint8_t one = 1; tcp_send(&one, 1);
        if (!tcp_read_exact(b, 4, 5000)) goto io;
        if (get32(b)) { snprintf(err, sizeof err, "Connexion refusée par le serveur."); goto bad; }
    }
    uint8_t shared = 1; tcp_send(&shared, 1);
    if (!tcp_read_exact(b, 24, 5000)) goto io;
    V.fw = get16(b); V.fh = get16(b + 2);
    int nl = get32(b + 20);
    if (V.fw <= 0 || V.fh <= 0 || V.fw > 2560 || V.fh > 1600) { snprintf(err, sizeof err, "Taille d'écran distant non prise en charge."); goto bad; }
    V.name[0] = 0;
    for (int i = 0; i < nl; i++) { uint8_t c; if (!tcp_read_exact(&c, 1, 5000)) goto io; if (i < 63) { V.name[i] = c; V.name[i + 1] = 0; } }
    if (V.fb) kfree(V.fb);
    V.fb = kcalloc(V.fw * V.fh * 4);
    if (!V.fb) { snprintf(err, sizeof err, "Mémoire insuffisante."); goto bad; }
    /* format de pixel : 32 bits, rouge << 16, vert << 8, bleu (comme l'écran de BTOS) */
    uint8_t pf[20] = { 0, 0, 0, 0, 32, 24, 0, 1, 0, 255, 0, 255, 0, 255, 16, 8, 0, 0, 0, 0 };
    tcp_send(pf, 20);
    uint8_t enc[12] = { 2, 0, 0, 2 };
    put32(enc + 4, 1);               /* CopyRect */
    put32(enc + 8, 0);               /* Raw */
    tcp_send(enc, 12);
    run_slot(prev);
    V.state = V_RUN; V.ps = P_TYPE; V.frames = 0;
    snprintf(V.msg, sizeof V.msg, "Connecté");
    request_update(false);
    if (wm_alive(V.win)) {                       /* la fenêtre prend la taille de l'écran distant */
        int ww = V.fw + 16, wh = V.fh + TITLE_H + 8 + BAR_H;
        if (ww > screen.w - 12) ww = screen.w - 12;
        if (wh > screen.h - 86) wh = screen.h - 86;
        V.win->w = ww; V.win->h = wh;
        V.win->x = (screen.w - ww) / 2; V.win->y = 8;
    }
    wm_dirty();
    return;
io:
    snprintf(err, sizeof err, "Connexion interrompue pendant la poignée de main.");
bad:
    run_slot(prev);
    fail(err);
}

/* lit ce qui est arrivé ; appelé à chaque tour de la boucle principale */
static void vnc_tick(void) {
    if (V.state != V_RUN || !wm_alive(V.win)) return;
    int prev = run_slot(SLOT);
    bool changed = false;
    uint8_t h[16];
    for (int guard = 0; guard < 4096; guard++) {
        if (V.ps == P_TYPE) {
            if (!tcp_take(h, 1)) break;
            switch (h[0]) {
            case 0: V.ps = P_UPDATE; break;
            case 1: V.ps = P_COLMAP; break;
            case 2: break;                                   /* sonnerie */
            case 3: V.ps = P_CUT; break;
            default: run_slot(prev); fail("Message inconnu reçu du serveur."); return;
            }
        } else if (V.ps == P_UPDATE) {
            if (!tcp_take(h, 3)) break;
            V.rects = get16(h + 1);
            V.ps = V.rects ? P_RECT : P_TYPE;
            if (!V.rects) { V.frames++; request_update(true); }
        } else if (V.ps == P_RECT) {
            if (!tcp_take(h, 12)) break;
            V.rx = get16(h); V.ry = get16(h + 2); V.rw = get16(h + 4); V.rh = get16(h + 6);
            V.enc = (int32_t)get32(h + 8);
            V.row = 0;
            if (V.enc == 0) V.ps = P_RAW;
            else if (V.enc == 1) V.ps = P_COPY;
            else { run_slot(prev); fail("Encodage d'image non demandé reçu du serveur."); return; }
        } else if (V.ps == P_RAW) {
            int rowb = V.rw * 4;
            bool progressed = false;
            while (V.row < V.rh && tcp_avail() >= rowb) {
                int y = V.ry + V.row;
                if (y < V.fh && V.rx < V.fw) {
                    int n = V.rx + V.rw > V.fw ? V.fw - V.rx : V.rw;
                    uint32_t tmp[1]; (void)tmp;
                    tcp_take((uint8_t *)(V.fb + y * V.fw + V.rx), n * 4);
                    if (n < V.rw) tcp_take(0, (V.rw - n) * 4);
                } else tcp_take(0, rowb);
                V.row++; progressed = true;
            }
            if (progressed) changed = true;
            if (V.row < V.rh) break;
            goto rect_done;
        } else if (V.ps == P_COPY) {
            if (!tcp_take(h, 4)) break;
            int sx = get16(h), sy = get16(h + 2);
            if (sx + V.rw <= V.fw && sy + V.rh <= V.fh && V.rx + V.rw <= V.fw && V.ry + V.rh <= V.fh) {
                uint32_t *tmp = kmalloc(V.rw * V.rh * 4);
                if (tmp) {
                    for (int y = 0; y < V.rh; y++) memcpy(tmp + y * V.rw, V.fb + (sy + y) * V.fw + sx, V.rw * 4);
                    for (int y = 0; y < V.rh; y++) memcpy(V.fb + (V.ry + y) * V.fw + V.rx, tmp + y * V.rw, V.rw * 4);
                    kfree(tmp);
                }
            }
            changed = true;
            goto rect_done;
        } else if (V.ps == P_COLMAP) {
            if (!tcp_take(h, 5)) break;
            V.skip = get16(h + 3) * 6; V.ps = P_SKIP;
        } else if (V.ps == P_CUT) {
            if (!tcp_take(h, 7)) break;
            V.skip = get32(h + 3); V.ps = P_SKIP;
        } else if (V.ps == P_SKIP) {
            int n = tcp_avail(); if (n > V.skip) n = V.skip;
            if (n) { tcp_take(0, n); V.skip -= n; }
            if (V.skip) break;
            V.ps = P_TYPE;
        }
        continue;
    rect_done:
        if (--V.rects > 0) V.ps = P_RECT;
        else { V.ps = P_TYPE; V.frames++; request_update(true); }
    }
    bool dead = tcp_closed_by_peer() && !tcp_avail();
    run_slot(prev);
    if (dead) { fail("L'écran distant a fermé la connexion."); return; }
    if (ticks - V.last_req > 300) request_update(true);          /* relance si rien ne vient */
    if (changed) wm_dirty();
}

/* ---------------------------------------------------------------- entrées */
static void send_pointer(int x, int y, uint8_t mask) {
    if (V.state != V_RUN) return;
    if (x < 0) x = 0;
    if (y < 0) y = 0;
    if (x >= V.fw) x = V.fw - 1;
    if (y >= V.fh) y = V.fh - 1;
    uint8_t m[6] = { 5, mask };
    put16(m + 2, x); put16(m + 4, y);
    send_bytes(m, 6);
    V.lastx = x; V.lasty = y;
}

static void send_key(uint32_t keysym) {
    if (V.state != V_RUN) return;
    uint8_t m[8] = { 4, 1, 0, 0 };
    put32(m + 4, keysym); send_bytes(m, 8);
    m[1] = 0; send_bytes(m, 8);
}

static uint32_t keysym(int k) {
    switch (k) {
    case '\n': return 0xff0d; case '\b': return 0xff08; case '\t': return 0xff09; case 27: return 0xff1b;
    case KEY_LEFT: return 0xff51; case KEY_UP: return 0xff52; case KEY_RIGHT: return 0xff53; case KEY_DOWN: return 0xff54;
    case KEY_HOME: return 0xff50; case KEY_END: return 0xff57; case KEY_DEL: return 0xffff;
    }
    if (k >= 32 && k < 256) return k;                       /* Latin-1 = code du caractère */
    return 0;
}

static rect_t btn_connect(rect_t c) { return (rect_t){ (c.w - 200) / 2, c.h / 2 + 70, 200, 40 }; }

static void r_mouse(window_t *w, int ev, int x, int y) {
    (void)w;
    if (V.state != V_RUN) {
        rect_t c = wm_client(w);
        rect_t b = btn_connect(c);
        if (ev == EV_DOWN && x >= b.x && y >= b.y && x < b.x + b.w && y < b.y + b.h && V.state != V_CONNECTING) vnc_connect();
        return;
    }
    y -= BAR_H;
    if (ev == EV_DROIT) { send_pointer(x, y, V.buttons | 4); send_pointer(x, y, V.buttons); return; }
    if (ev == EV_DOWN || ev == EV_DBLCLICK) V.buttons |= 1;
    if (ev == EV_UP) V.buttons &= ~1;
    send_pointer(x, y, V.buttons);
}

static bool r_hover(window_t *w, int x, int y) {
    (void)w;
    if (V.state == V_RUN && (x != V.lastx || y - BAR_H != V.lasty)) send_pointer(x, y - BAR_H, V.buttons);
    return false;
}

static void r_scroll(window_t *w, int dz) {
    (void)w;
    uint8_t b = dz > 0 ? 16 : 8;                             /* boutons 5 (bas) et 4 (haut) */
    for (int i = 0; i < (dz > 0 ? dz : -dz) && i < 5; i++) { send_pointer(V.lastx, V.lasty, V.buttons | b); send_pointer(V.lastx, V.lasty, V.buttons); }
}

static void r_key(window_t *w, int k) { (void)w; uint32_t s = keysym(k); if (s) send_key(s); }

/* ---------------------------------------------------------------- affichage */
static void r_paint(window_t *w, surface_t *s, rect_t c) {
    (void)w;
    fill_round(s, c.x, c.y, c.w, BAR_H - 4, 9, RGBA(255, 255, 255, 120));
    char info[200];
    if (V.state == V_RUN)
        snprintf(info, sizeof info, "Écran de %s (%s:%d) - %dx%d - rendu par l'ordinateur distant", V.name[0] ? V.name : "l'ordinateur distant", V.host, V.port, V.fw, V.fh);
    else snprintf(info, sizeof info, "Écran distant - %s", V.msg);
    surface_t clip = *s; set_clip(&clip, (rect_t){ c.x + 10, c.y, c.w - 20, BAR_H });
    draw_text(&clip, font_ui, c.x + 12, c.y + (BAR_H - 4 - font_ui->height) / 2, info, RGB(20, 24, 40));
    rect_t area = { c.x, c.y + BAR_H, c.w, c.h - BAR_H };
    if (V.state == V_RUN && V.fb) {
        int w2 = V.fw < area.w ? V.fw : area.w, h2 = V.fh < area.h ? V.fh : area.h;
        rect_t k = s->clip;
        for (int y = 0; y < h2; y++) {
            int ty = area.y + y;
            if (ty < k.y || ty >= k.y + k.h) continue;
            int x0 = area.x < k.x ? k.x - area.x : 0, x1 = area.x + w2 > k.x + k.w ? k.x + k.w - area.x : w2;
            if (x1 > x0) memcpy(&s->px[ty * s->w + area.x + x0], V.fb + y * V.fw + x0, (x1 - x0) * 4);
        }
        return;
    }
    fill_round(s, area.x, area.y, area.w, area.h, 12, RGBA(255, 255, 255, 200));
    int cy = area.y + area.h / 2 - 110;
    draw_text_center(s, font_big, (rect_t){ area.x, cy, area.w, 36 }, "Écran distant", RGB(20, 24, 40));
    const char *lines[] = {
        "Affiche dans BTOS l'écran d'un navigateur qui tourne sur ton PC :",
        "c'est lui qui affiche le vrai YouTube, BTOS montre son écran et lui envoie",
        "ta souris et ton clavier. Sur le PC, lance : tools/chrome-distant.sh",
        V.msg,
    };
    for (int i = 0; i < 4; i++)
        draw_text_center(s, font_ui, (rect_t){ area.x + 20, cy + 50 + i * 22, area.w - 40, 20 }, lines[i], i == 3 ? RGB(190, 60, 60) : RGBA(20, 24, 40, 200));
    rect_t b = btn_connect(c); b.x += c.x; b.y += c.y;
    fill_round(s, b.x, b.y, b.w, b.h, 10, V.state == V_CONNECTING ? RGBA(80, 120, 255, 120) : RGB(80, 120, 255));
    draw_text_center(s, font_bold, b, V.state == V_CONNECTING ? "Connexion..." : "Se connecter", RGB(255, 255, 255));
}

static void r_close(window_t *w) {
    (void)w;
    if (V.state == V_RUN || V.state == V_CONNECTING) { int prev = run_slot(SLOT); tcp_close(); run_slot(prev); }
    V.state = V_OFF;
    if (V.fb) { kfree(V.fb); V.fb = 0; }
    V.win = 0;
}

window_t *app_remote(const char *addr) {
    static bool hooked;
    if (!hooked) { wm_add_idle(vnc_tick); hooked = true; }
    if (V.win && wm_alive(V.win)) { wm_focus(V.win); return V.win; }
    memset(&V, 0, sizeof V);
    strcpy(V.host, "10.0.2.2"); V.port = 5905;                /* l'ordinateur hôte, vu depuis QEMU */
    if (addr && *addr) {
        int i = 0;
        while (addr[i] && addr[i] != ':' && i < 63) { V.host[i] = addr[i]; i++; }
        V.host[i] = 0;
        if (addr[i] == ':') { V.port = 0; for (const char *p = addr + i + 1; *p >= '0' && *p <= '9'; p++) V.port = V.port * 10 + *p - '0'; }
    }
    window_t *w = wm_open("Écran distant", ICON_REMOTE, 760, 520);
    V.win = w;
    w->paint = r_paint; w->mouse = r_mouse; w->key = r_key; w->scroll = r_scroll; w->hover = r_hover; w->on_close = r_close;
    strcpy(V.msg, "Prêt.");
    vnc_connect();
    return w;
}
