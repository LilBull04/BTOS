/* BTOS — Assistant IA : discute avec un modèle d'IA qui tourne en local sur le PC hôte
 * grâce à Ollama (http://10.0.2.2:11434 vu depuis QEMU). Rien ne part sur Internet.
 * Écrit de zéro : requête HTTP POST, réponse « chunked » lue en continu, lignes JSON. */
#include "wm.h"
#include "net.h"

#define SLOT 2
#define AI_HOST "10.0.2.2"
#define AI_PORT 11434
#define MAXMSG 200
#define BAR_H 46
#define INPUT_H 52

static const char *SYSTEM_PROMPT =
    "Tu es l'assistant intégré à BTOS, un système d'exploitation écrit de zéro par deux amis. "
    "Tu tournes en local sur leur PC. Réponds en français, clairement, sauf si on te parle une autre langue.";

/* ================================================================ outils JSON */
static int json_escape(const char *s, char *out, int max) {
    int k = 0;
    for (; *s && k < max - 8; s++) {
        uint8_t c = *s;
        if (c == '"' || c == '\\') { out[k++] = '\\'; out[k++] = c; }
        else if (c == '\n') { out[k++] = '\\'; out[k++] = 'n'; }
        else if (c == '\r') { out[k++] = '\\'; out[k++] = 'r'; }
        else if (c == '\t') { out[k++] = '\\'; out[k++] = 't'; }
        else if (c < 32) k += snprintf(out + k, max - k, "\\u%04x", c);
        else out[k++] = c;
    }
    out[k] = 0;
    return k;
}

static int hexd(int c) { c |= 32; return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : 0; }
static void put_cp(char *o, int *k, int max, int cp) {
    if (*k > max - 5) return;
    if (cp < 0x80) o[(*k)++] = cp;
    else if (cp < 0x800) { o[(*k)++] = 0xC0 | (cp >> 6); o[(*k)++] = 0x80 | (cp & 63); }
    else if (cp < 0x10000) { o[(*k)++] = 0xE0 | (cp >> 12); o[(*k)++] = 0x80 | ((cp >> 6) & 63); o[(*k)++] = 0x80 | (cp & 63); }
    else { o[(*k)++] = 0xF0 | (cp >> 18); o[(*k)++] = 0x80 | ((cp >> 12) & 63); o[(*k)++] = 0x80 | ((cp >> 6) & 63); o[(*k)++] = 0x80 | (cp & 63); }
}

/* valeur texte d'une clé JSON (première occurrence après `from`) ; renvoie la position de fin ou -1 */
static int json_str(const char *s, int len, int from, const char *key, char *out, int max) {
    char pat[40]; int pl = snprintf(pat, sizeof pat, "\"%s\":", key);
    for (int i = from; i + pl < len; i++) {
        if (strncmp(s + i, pat, pl)) continue;
        int p = i + pl;
        while (p < len && s[p] == ' ') p++;
        if (p >= len || s[p] != '"') continue;
        p++;
        int k = 0;
        while (p < len && s[p] != '"') {
            if (s[p] == '\\' && p + 1 < len) {
                char e = s[++p];
                if (e == 'n') { if (k < max - 1) out[k++] = '\n'; }
                else if (e == 't') { if (k < max - 1) out[k++] = '\t'; }
                else if (e == 'r') { }
                else if (e == 'u' && p + 4 < len) {
                    int cp = hexd(s[p + 1]) << 12 | hexd(s[p + 2]) << 8 | hexd(s[p + 3]) << 4 | hexd(s[p + 4]);
                    p += 4;
                    if (cp >= 0xD800 && cp < 0xDC00 && p + 6 < len && s[p + 1] == '\\' && s[p + 2] == 'u') {
                        int lo = hexd(s[p + 3]) << 12 | hexd(s[p + 4]) << 8 | hexd(s[p + 5]) << 4 | hexd(s[p + 6]);
                        cp = 0x10000 + ((cp - 0xD800) << 10) + (lo - 0xDC00); p += 6;
                    }
                    put_cp(out, &k, max, cp);
                } else if (k < max - 1) out[k++] = e;
                p++;
                continue;
            }
            if (k < max - 1) out[k++] = s[p];
            p++;
        }
        out[k] = 0;
        return p;
    }
    return -1;
}

/* ================================================================ client HTTP vers Ollama */
typedef bool (*line_cb)(void *ud, const char *line, int len);    /* false = arrêter */

/* envoie une requête et appelle `cb` pour chaque ligne du corps. Renvoie le code HTTP (0 = échec de connexion). */
static int ai_request(const char *method, const char *path, const char *body, line_cb cb, void *ud, char *err, int emax) {
    uint32_t ip;
    if (!net.configured) { snprintf(err, emax, "pas de connexion réseau"); return 0; }
    ip_parse(AI_HOST, &ip);
    int prev = tcp_use(SLOT);
    int status = 0;
    if (!tcp_connect(ip, AI_PORT)) { tcp_use(prev); snprintf(err, emax, "IA locale introuvable"); return 0; }
    int bl = body ? strlen(body) : 0;
    char hdr[300];
    int hl = snprintf(hdr, sizeof hdr, "%s %s HTTP/1.1\r\nHost: localhost:%d\r\nContent-Type: application/json\r\n"
                      "Content-Length: %d\r\nConnection: close\r\n\r\n", method, path, AI_PORT, bl);
    if (!tcp_send(hdr, hl) || (bl && !tcp_send(body, bl))) { tcp_close(); tcp_use(prev); snprintf(err, emax, "connexion interrompue"); return 0; }

    /* lecture : en-têtes, puis corps (éventuellement « chunked »), découpé en lignes */
    int cap = 8192, n = 0; char *line = kmalloc(cap);
    char hbuf[2048]; int hn = 0; bool in_body = false, chunked = false;
    int chunk_left = -1; char szbuf[16]; int szn = 0; int crlf_skip = 0;
    uint8_t buf[2048];
    bool go = true;
    while (go) {
        tcp_use(SLOT);
        int k = tcp_read(buf, sizeof buf, 180000);          /* un modèle peut mettre du temps à se charger */
        if (k <= 0) break;
        for (int i = 0; i < k && go; i++) {
            uint8_t c = buf[i];
            if (!in_body) {
                if (hn < (int)sizeof hbuf - 1) hbuf[hn++] = c;
                if (hn >= 4 && !memcmp(hbuf + hn - 4, "\r\n\r\n", 4)) {
                    hbuf[hn] = 0;
                    in_body = true;
                    if (hn > 12) status = (hbuf[9] - '0') * 100 + (hbuf[10] - '0') * 10 + (hbuf[11] - '0');
                    for (int j = 0; j + 26 < hn; j++) if (!strnicmp(hbuf + j, "transfer-encoding: chunked", 26)) chunked = true;
                }
                continue;
            }
            if (chunked) {
                if (crlf_skip) { crlf_skip--; continue; }
                if (chunk_left <= 0) {                        /* lecture de la taille du morceau */
                    if (c == '\r') continue;
                    if (c != '\n') { if (szn < 15) szbuf[szn++] = c; continue; }
                    int v = 0; for (int j = 0; j < szn; j++) { if (szbuf[j] == ';') break; v = v * 16 + hexd(szbuf[j]); }
                    szn = 0;
                    if (v == 0) { go = false; break; }
                    chunk_left = v;
                    continue;
                }
                chunk_left--;
                if (!chunk_left) crlf_skip = 2;
            }
            if (c == '\n') {
                line[n] = 0;
                tcp_use(prev);
                if (n && !cb(ud, line, n)) go = false;
                tcp_use(SLOT);
                n = 0;
            } else {
                if (n + 2 > cap) { int nc = cap * 2; char *nl = kmalloc(nc); memcpy(nl, line, n); kfree(line); line = nl; cap = nc; }
                line[n++] = c;
            }
        }
    }
    if (n) { line[n] = 0; tcp_use(prev); cb(ud, line, n); }
    kfree(line);
    tcp_use(SLOT); tcp_close(); tcp_use(prev);
    if (!status) snprintf(err, emax, "pas de réponse de l'IA locale");
    return status;
}

/* ================================================================ conversation */
enum { R_USER, R_AI, R_INFO };
typedef struct { int role; char *text; int len, cap; } msg_t;

typedef struct {
    window_t *win;
    msg_t m[MAXMSG]; int n;
    char input[2048]; int ilen;
    bool busy, stop;
    char models[16][64]; int nmodels, sel;
    int scroll;                    /* décalage depuis le bas, en pixels */
    char status[120];
    int content_h;
} chat_t;

static chat_t C;

static void msg_add(int role, const char *t) {
    if (C.n == MAXMSG) {                                /* on oublie les plus anciens */
        kfree(C.m[0].text);
        memmove(C.m, C.m + 1, (MAXMSG - 1) * sizeof(msg_t));
        C.n--;
    }
    msg_t *m = &C.m[C.n++];
    m->role = role;
    m->len = strlen(t); m->cap = m->len + 256;
    m->text = kmalloc(m->cap);
    memcpy(m->text, t, m->len + 1);
    C.scroll = 0;
    wm_dirty();
}

static void msg_append(msg_t *m, const char *t) {
    int l = strlen(t);
    if (m->len + l + 1 > m->cap) {
        int nc = (m->len + l + 1) * 2;
        char *nt = kmalloc(nc); memcpy(nt, m->text, m->len + 1); kfree(m->text);
        m->text = nt; m->cap = nc;
    }
    memcpy(m->text + m->len, t, l + 1); m->len += l;
}

static bool models_cb(void *ud, const char *line, int len) {
    (void)ud;
    int p = 0; char name[64];
    while ((p = json_str(line, len, p, "name", name, sizeof name)) >= 0 && C.nmodels < 16) {
        bool dup = false;
        for (int i = 0; i < C.nmodels; i++) if (!strcmp(C.models[i], name)) dup = true;
        if (!dup) strcpy(C.models[C.nmodels++], name);
    }
    return true;
}

static bool ai_connect_models(void) {
    char err[120] = "";
    C.nmodels = 0;
    snprintf(C.status, sizeof C.status, "Connexion à l'IA locale...");
    wm_dirty(); wm_pump();
    int st = ai_request("GET", "/api/tags", 0, models_cb, 0, err, sizeof err);
    if (st != 200) {
        snprintf(C.status, sizeof C.status, "IA locale introuvable");
        return false;
    }
    if (!C.nmodels) { snprintf(C.status, sizeof C.status, "Aucun modèle installé"); return false; }
    if (C.sel >= C.nmodels) C.sel = 0;
    snprintf(C.status, sizeof C.status, "IA locale prête");
    return true;
}

typedef struct { msg_t *target; window_t *term; bool any; char err[200]; } stream_t;

static bool chat_cb(void *ud, const char *line, int len) {
    stream_t *s = ud;
    char piece[4096];
    if (json_str(line, len, 0, "error", piece, sizeof piece) >= 0) { snprintf(s->err, sizeof s->err, "%s", piece); return false; }
    int p = 0;
    for (int i = 0; i + 10 < len; i++) if (!strncmp(line + i, "\"message\"", 9)) { p = i; break; }
    if (json_str(line, len, p, "content", piece, sizeof piece) >= 0 && piece[0]) {
        s->any = true;
        if (s->target && (!C.win || wm_alive(C.win))) { msg_append(s->target, piece); wm_dirty(); }
        if (s->term && wm_alive(s->term)) term_write(s->term, piece, strlen(piece));
    }
    if (C.stop) return false;
    return !strstr(line, "\"done\":true");
}

/* construit le corps JSON de /api/chat avec tout l'historique */
static char *build_body(const char *model, const char *single_question) {
    int cap = 4096; for (int i = 0; i < C.n; i++) cap += C.m[i].len * 2 + 64;
    if (single_question) cap += strlen(single_question) * 2;
    char *b = kmalloc(cap); int k = 0;
    char *tmp = kmalloc(cap);
    json_escape(model, tmp, cap);
    k += snprintf(b + k, cap - k, "{\"model\":\"%s\",\"stream\":true,\"messages\":[", tmp);
    json_escape(SYSTEM_PROMPT, tmp, cap);
    k += snprintf(b + k, cap - k, "{\"role\":\"system\",\"content\":\"%s\"}", tmp);
    if (single_question) {
        json_escape(single_question, tmp, cap);
        k += snprintf(b + k, cap - k, ",{\"role\":\"user\",\"content\":\"%s\"}", tmp);
    } else
        for (int i = 0; i < C.n; i++) {
            if (C.m[i].role == R_INFO || !C.m[i].len) continue;
            json_escape(C.m[i].text, tmp, cap);
            k += snprintf(b + k, cap - k, ",{\"role\":\"%s\",\"content\":\"%s\"}", C.m[i].role == R_USER ? "user" : "assistant", tmp);
        }
    k += snprintf(b + k, cap - k, "]}");
    kfree(tmp);
    return b;
}

static void chat_send(void) {
    if (C.busy || !C.ilen) return;
    if (!C.nmodels && !ai_connect_models()) {
        msg_add(R_INFO, "L'IA locale ne répond pas. Sur ton PC, lance : sh tools/ia-locale.sh (puis réessaie).");
        return;
    }
    char q[2048]; strcpy(q, C.input);
    C.ilen = 0; C.input[0] = 0;
    msg_add(R_USER, q);
    msg_add(R_AI, "");
    msg_t *target = &C.m[C.n - 1];
    int idx = C.n - 1;
    C.busy = true; C.stop = false;
    snprintf(C.status, sizeof C.status, "%s réfléchit...", C.models[C.sel]);
    char *body = build_body(C.models[C.sel], 0);
    stream_t s = { target, 0, false, "" };
    char err[120] = "";
    int st = ai_request("POST", "/api/chat", body, chat_cb, &s, err, sizeof err);
    kfree(body);
    C.busy = false;
    if (!C.win || !wm_alive(C.win)) return;
    target = idx < C.n ? &C.m[idx] : 0;
    if (s.err[0]) { char m[300]; snprintf(m, sizeof m, "Erreur de l'IA : %s", s.err); msg_add(R_INFO, m); }
    else if (st != 200 && !s.any) { char m[200]; snprintf(m, sizeof m, "Échec : %s (code %d)", err[0] ? err : "réponse invalide", st); msg_add(R_INFO, m); }
    if (target && !target->len && !s.any) { target->role = R_INFO; msg_append(target, "(pas de réponse)"); }
    snprintf(C.status, sizeof C.status, C.stop ? "Réponse arrêtée" : "IA locale prête");
    wm_dirty();
}

/* ================================================================ affichage */
/* découpe le texte en lignes de largeur max ; dessine si `s` n'est pas NULL ; renvoie la hauteur */
static int wrap(surface_t *s, const font_t *f, int x, int y, int maxw, const char *t, uint32_t col, int *outw) {
    int lh = f->height + 3, h = 0, widest = 0;
    char line[1024]; int ln = 0, lw = 0;
    const char *p = t;
    while (1) {
        /* mot suivant */
        const char *wstart = p; int ww = 0;
        while (*p && *p != ' ' && *p != '\n') {
            const char *q = p; int cp = utf8_next(&q);
            if (cp == '*' && q[0] == '*') { p = q + 1; continue; }      /* gras markdown : on retire ** */
            ww += f->glyphs[(cp < 32 || cp > 255 ? '?' : cp) - 32].adv;
            p = q;
        }
        int wlen = p - wstart;
        int spw = f->glyphs[0].adv;
        if (ln && lw + spw + ww > maxw) {                    /* retour à la ligne */
            line[ln] = 0;
            if (s) draw_text(s, f, x, y + h, line, col);
            if (lw > widest) widest = lw;
            h += lh; ln = 0; lw = 0;
        }
        if (ln) { line[ln++] = ' '; lw += spw; }
        for (int i = 0; i < wlen && ln < 1000; i++) {
            if (wstart[i] == '*' && wstart[i + 1] == '*') { i++; continue; }
            line[ln++] = wstart[i];
        }
        lw += ww;
        if (!*p || *p == '\n') {
            line[ln] = 0;
            if (s) draw_text(s, f, x, y + h, line, col);
            if (lw > widest) widest = lw;
            h += lh; ln = 0; lw = 0;
            if (!*p) break;
        }
        p++;
    }
    if (outw) *outw = widest;
    return h;
}

static rect_t btn_model(rect_t c) { (void)c; return (rect_t){ 10, 8, 250, 30 }; }
static rect_t btn_new(rect_t c) { return (rect_t){ c.w - 190, 8, 180, 30 }; }

static void chat_paint(window_t *w, surface_t *s, rect_t c) {
    (void)w;
    /* barre du haut */
    fill_round(s, c.x, c.y, c.w, BAR_H - 6, 10, RGBA(255, 255, 255, 120));
    rect_t bm = btn_model(c); bm.x += c.x; bm.y += c.y;
    fill_round(s, bm.x, bm.y, bm.w, bm.h, 9, RGBA(255, 255, 255, 180));
    char mt[100];
    snprintf(mt, sizeof mt, "Modèle : %s", C.nmodels ? C.models[C.sel] : "(aucun)");
    surface_t cl = *s; set_clip(&cl, (rect_t){ bm.x + 8, bm.y, bm.w - 16, bm.h });
    draw_text(&cl, font_ui, bm.x + 12, bm.y + (bm.h - font_ui->height) / 2, mt, RGB(20, 24, 40));
    rect_t bn = btn_new(c); bn.x += c.x; bn.y += c.y;
    fill_round(s, bn.x, bn.y, bn.w, bn.h, 9, RGBA(255, 255, 255, 180));
    draw_text_center(s, font_ui, bn, "Nouvelle discussion", RGB(20, 24, 40));
    bool ok = !strcmp(C.status, "IA locale prête") || C.busy;
    fill_circle(s, bm.x + bm.w + 18, c.y + BAR_H / 2 - 3, 5, ok ? RGB(60, 200, 120) : RGB(230, 150, 40));
    cl = *s; set_clip(&cl, (rect_t){ bm.x + bm.w + 28, c.y, bn.x - bm.x - bm.w - 34, BAR_H });
    draw_text(&cl, font_ui, bm.x + bm.w + 30, c.y + (BAR_H - 6 - font_ui->height) / 2, C.status, RGBA(20, 24, 40, 190));

    /* messages */
    rect_t area = { c.x, c.y + BAR_H, c.w, c.h - BAR_H - INPUT_H - 6 };
    fill_round(s, area.x, area.y, area.w, area.h, 12, RGBA(255, 255, 255, 150));
    int maxw = area.w * 72 / 100 - 28;
    int total = 16;
    for (int i = 0; i < C.n; i++) total += wrap(0, font_ui, 0, 0, C.m[i].role == R_INFO ? area.w - 80 : maxw, C.m[i].len ? C.m[i].text : "...", 0, 0) + 30;
    C.content_h = total;
    int maxscroll = total - area.h; if (maxscroll < 0) maxscroll = 0;
    if (C.scroll > maxscroll) C.scroll = maxscroll;
    if (C.scroll < 0) C.scroll = 0;
    int y = area.y + 12 - (total - area.h > 0 ? total - area.h - C.scroll : 0);
    surface_t pc = *s; set_clip(&pc, (rect_t){ area.x + 2, area.y + 2, area.w - 4, area.h - 4 });
    if (!C.n) {
        draw_text_center(&pc, font_big, (rect_t){ area.x, area.y + area.h / 2 - 60, area.w, 36 }, "Assistant IA", RGB(20, 24, 40));
        draw_text_center(&pc, font_ui, (rect_t){ area.x, area.y + area.h / 2 - 14, area.w, 20 }, "Une IA qui tourne en local sur ton PC (Ollama) : rien ne part sur Internet.", RGBA(20, 24, 40, 180));
        draw_text_center(&pc, font_ui, (rect_t){ area.x, area.y + area.h / 2 + 10, area.w, 20 }, "Pose ta question ci-dessous, puis appuie sur Entrée.", RGBA(20, 24, 40, 180));
    }
    for (int i = 0; i < C.n; i++) {
        msg_t *m = &C.m[i];
        const char *t = m->len ? m->text : "...";
        int tw;
        int mw = m->role == R_INFO ? area.w - 80 : maxw;
        int th = wrap(0, font_ui, 0, 0, mw, t, 0, &tw);
        int bw = tw + 28, bh = th + 16;
        int bx = m->role == R_USER ? area.x + area.w - bw - 14 : m->role == R_AI ? area.x + 14 : area.x + (area.w - bw) / 2;
        if (y + bh >= area.y - 40 && y <= area.y + area.h) {
            uint32_t bg = m->role == R_USER ? RGB(80, 120, 255) : m->role == R_AI ? RGBA(255, 255, 255, 235) : RGBA(255, 200, 120, 120);
            uint32_t fg = m->role == R_USER ? RGB(255, 255, 255) : RGB(20, 24, 40);
            fill_round(&pc, bx, y, bw, bh, 12, bg);
            if (m->role == R_AI) stroke_round(&pc, bx, y, bw, bh, 12, RGBA(20, 24, 40, 30));
            wrap(&pc, font_ui, bx + 14, y + 8, mw, t, fg, 0);
        }
        y += bh + 14;
    }
    if (maxscroll > 0) {
        int thh = area.h * area.h / total; if (thh < 24) thh = 24;
        int ty = area.y + 4 + (area.h - 8 - thh) * (maxscroll - C.scroll) / maxscroll;
        fill_round(s, area.x + area.w - 9, ty, 5, thh, 2, RGBA(20, 24, 40, 70));
    }

    /* zone de saisie */
    rect_t in = { c.x, c.y + c.h - INPUT_H, c.w, INPUT_H };
    fill_round(s, in.x, in.y, in.w, in.h, 14, RGBA(255, 255, 255, 230));
    stroke_round(s, in.x, in.y, in.w, in.h, 14, w == wm_focused() ? RGB(80, 120, 255) : RGBA(20, 24, 40, 40));
    surface_t ic = *s; set_clip(&ic, (rect_t){ in.x + 14, in.y, in.w - 120, in.h });
    const char *shown = C.input;
    while (text_width(font_ui, shown) > in.w - 150 && *shown) utf8_next(&shown);   /* on montre la fin */
    if (C.ilen) draw_text(&ic, font_ui, in.x + 16, in.y + (in.h - font_ui->height) / 2, shown, RGB(20, 24, 40));
    else draw_text(&ic, font_ui, in.x + 16, in.y + (in.h - font_ui->height) / 2, C.busy ? "L'IA écrit... (Échap pour arrêter)" : "Écris ton message...", RGBA(20, 24, 40, 110));
    if (w == wm_focused() && !C.busy) fill_rect(&ic, in.x + 17 + (C.ilen ? text_width(font_ui, shown) : 0), in.y + 16, 2, in.h - 32, RGB(80, 120, 255));
    rect_t send = { in.x + in.w - 96, in.y + 9, 84, in.h - 18 };
    fill_round(s, send.x, send.y, send.w, send.h, 10, C.busy ? RGBA(80, 120, 255, 110) : RGB(80, 120, 255));
    draw_text_center(s, font_bold, send, C.busy ? "..." : "Envoyer", RGB(255, 255, 255));
}

static int utf8_prev_i(const char *s, int i) { if (i <= 0) return 0; i--; while (i > 0 && ((uint8_t)s[i] & 0xC0) == 0x80) i--; return i; }

static void chat_key(window_t *w, int k) {
    (void)w;
    if (k == 27 && C.busy) { C.stop = true; return; }
    if (C.busy) return;
    if (k == '\n') { chat_send(); return; }
    if (k == '\b') { C.ilen = utf8_prev_i(C.input, C.ilen); C.input[C.ilen] = 0; return; }
    if (k == KEY_UP) { C.scroll += 40; return; }
    if (k == KEY_DOWN) { C.scroll -= 40; return; }
    if (k >= 32 && k < 256 && C.ilen < (int)sizeof C.input - 4) {
        if (k < 0x80) C.input[C.ilen++] = k;
        else { C.input[C.ilen++] = 0xC0 | (k >> 6); C.input[C.ilen++] = 0x80 | (k & 63); }
        C.input[C.ilen] = 0;
    }
}

static void chat_mouse(window_t *w, int ev, int x, int y) {
    if (ev != EV_DOWN) return;
    rect_t c = wm_client(w);
    rect_t bm = btn_model(c), bn = btn_new(c);
    if (x >= bm.x && y >= bm.y && x < bm.x + bm.w && y < bm.y + bm.h && !C.busy) {
        if (!C.nmodels) ai_connect_models();
        else C.sel = (C.sel + 1) % C.nmodels;
        return;
    }
    if (x >= bn.x && y >= bn.y && x < bn.x + bn.w && y < bn.y + bn.h && !C.busy) {
        for (int i = 0; i < C.n; i++) kfree(C.m[i].text);
        C.n = 0; C.scroll = 0;
        return;
    }
    if (y > c.h - INPUT_H && x > c.w - 100) chat_send();
}

static void chat_scroll(window_t *w, int dz) { (void)w; C.scroll -= dz * 60; }

static void chat_close(window_t *w) {
    (void)w;
    C.stop = true;
    if (!C.busy) for (int i = 0; i < C.n; i++) kfree(C.m[i].text);
    if (!C.busy) C.n = 0;
    C.win = 0;
}

window_t *app_ai(void) {
    if (C.win && wm_alive(C.win)) { wm_focus(C.win); return C.win; }
    if (C.busy) return 0;
    memset(&C, 0, sizeof C);
    window_t *w = wm_open("Assistant IA", ICON_AI, 660, 560);
    C.win = w;
    w->paint = chat_paint; w->key = chat_key; w->mouse = chat_mouse; w->scroll = chat_scroll; w->on_close = chat_close;
    if (!ai_connect_models())
        msg_add(R_INFO, "L'IA locale ne répond pas encore. Sur ton PC, lance : sh tools/ia-locale.sh  (elle installe et démarre Ollama), puis clique sur « Modèle » pour réessayer.");
    return w;
}

/* commande « ia question » du Terminal : réponse écrite directement dans le terminal */
void ai_ask_terminal(window_t *term, const char *question) {
    if (C.busy) { term_write(term, "L'IA est déjà occupée.\n", 23); return; }
    if (!C.nmodels && !ai_connect_models()) { const char *m = "IA locale introuvable : lance tools/ia-locale.sh sur ton PC.\n"; term_write(term, m, strlen(m)); return; }
    char *body = build_body(C.models[C.sel], question);
    stream_t s = { 0, term, false, "" };
    char err[120] = "";
    C.busy = true; C.stop = false;
    int st = ai_request("POST", "/api/chat", body, chat_cb, &s, err, sizeof err);
    C.busy = false;
    kfree(body);
    if (!wm_alive(term)) return;
    if (s.err[0]) { term_write(term, "Erreur : ", 9); term_write(term, s.err, strlen(s.err)); }
    else if (!s.any) { char m[160]; snprintf(m, sizeof m, "Pas de réponse (%s, code %d)", err, st); term_write(term, m, strlen(m)); }
    term_write(term, "\n", 1);
}
