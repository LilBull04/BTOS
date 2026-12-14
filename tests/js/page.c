/* Joue une page HTML comme le navigateur : DOM, scripts inclus dans l'ordre, puis le HTML obtenu.
 * Usage : page fichier.html [-v] */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include "js.h"
static void pr(void *u, const char *s, int n) { (void)u; fwrite(s, 1, n, stderr); }
static char ecrit[1 << 20]; static int ne;
static void wr(void *u, const char *s, int n) { (void)u; if (ne + n < (int)sizeof ecrit) { memcpy(ecrit + ne, s, n); ne += n; } }
int main(int c, char **v) {
    FILE *f = fopen(v[1], "rb"); fseek(f, 0, 2); long len = ftell(f); rewind(f);
    char *h = malloc(len + 1); if (fread(h, 1, len, f)) {} h[len] = 0; fclose(f);
    js_host_t host = {0}; host.print = pr; host.write = wr;
    js_t *j = js_new(96u << 20, &host);
    js_set_limit(j, 20000000);
    if (!js_dom_charger(j, h, len, "https://exemple.fr/dossier/page.html?a=1")) { printf("DOM : page trop grande ou illisible\n"); return 1; }
    int n = 0, ok = 0, bad = 0;
    if (getenv("JSMEM")) fprintf(stderr, "MEM apres DOM : %zu Ko\n", js_memoire(j) >> 10);
    for (long i = 0; i + 8 < len; i++) {
        if (h[i] != '<' || strncasecmp(h + i, "<script", 7) || ((h[i + 7] | 32) >= 'a' && (h[i + 7] | 32) <= 'z')) continue;
        long te = i; while (te < len && h[te] != '>') te++;
        long ce = te + 1; while (ce + 9 <= len && strncasecmp(h + ce, "</script", 8)) ce++;
        n++;
        char attrs[600]; snprintf(attrs, sizeof attrs, "%.*s", (int)(te - i < 590 ? te - i : 590), h + i);
        int executable = !strstr(attrs, "type=") || strstr(attrs, "javascript");
        char *ext = 0; long le = 0;
        if (c > 2 && strstr(attrs, " src=")) {          /* scripts externes déjà téléchargés : dossier/n.js */
            char p[600]; snprintf(p, sizeof p, "%s/%d.js", v[2], n);
            FILE *g = fopen(p, "rb");
            if (g) { fseek(g, 0, 2); le = ftell(g); rewind(g); ext = malloc(le + 1); if (fread(ext, 1, le, g)) {} ext[le] = 0; fclose(g); }
        }
        if (ext) {
            js_dom_script(j, n - 1); ne = 0;
            char err[200];
            if (js_run(j, ext, le, 0, 0, err, sizeof err)) ok++; else { bad++; fprintf(stderr, "script %d : %s\n", n, err); }
            if (ne) js_dom_ecrit(j, ecrit, ne);
            if (getenv("JSMEM")) fprintf(stderr, "MEM script %d (externe %ld) : %zu Ko\n", n, le, js_memoire(j) >> 10);
        } else if (executable && !strstr(attrs, " src=") && ce > te + 1) {
            js_dom_script(j, n - 1);
            ne = 0;
            char err[200];
            if (js_run(j, h + te + 1, ce - te - 1, 0, 0, err, sizeof err)) ok++;
            else { bad++; fprintf(stderr, "script %d : %s\n", n, err); }
            if (ne) js_dom_ecrit(j, ecrit, ne);
            if (getenv("JSMEM")) fprintf(stderr, "MEM script %d (%ld) : %zu Ko\n", n, ce - te - 1, js_memoire(j) >> 10);
        }
        i = ce;
    }
    int l = 0;
    char *r = js_dom_fin(j, &l);
    fprintf(stderr, "== %d scripts reussis, %d rates, page %s (%d octets -> %d)\n", ok, bad, r ? "modifiee" : "inchangee", (int)len, r ? l : (int)len);
    if (r) fwrite(r, 1, l, stdout);
    free(r);
    js_free(j);
    return 0;
}
