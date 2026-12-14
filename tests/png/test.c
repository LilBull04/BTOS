/* Tests du décodeur PNG/DEFLATE de BTOS : compare chaque image à sa version brute produite par Pillow. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include "png.h"
#include "inflate.h"

static uint8_t *lire(const char *f, int *n) {
    FILE *fp = fopen(f, "rb"); if (!fp) return 0;
    fseek(fp, 0, 2); *n = ftell(fp); rewind(fp);
    uint8_t *b = malloc(*n); if (fread(b, 1, *n, fp) != (size_t)*n) { fclose(fp); free(b); return 0; }
    fclose(fp); return b;
}

int main(int argc, char **argv) {
    int fails = 0;
    for (int i = 1; i < argc; i++) {
        char raw[300]; snprintf(raw, sizeof raw, "%s.rgba", argv[i]);
        int n, rn, w, h;
        uint8_t *d = lire(argv[i], &n), *r = lire(raw, &rn);
        if (!strstr(argv[i], ".png")) {                 /* fichier .gz : test de gzip_inflate */
            int ol; uint8_t *o = gzip_inflate(d, n, &ol, 1 << 26);
            int ok = o && ol == rn && !memcmp(o, r, rn);
            printf("%-28s %s\n", argv[i], ok ? "ok" : "ÉCHEC"); fails += !ok; free(o); free(d); free(r); continue;
        }
        uint32_t *px = png_decode(d, n, &w, &h);
        int bad = !px || rn != w * h * 4;
        for (int k = 0; !bad && k < w * h; k++) {
            uint32_t c = px[k];
            uint8_t a = c >> 24, R = c >> 16, G = c >> 8, B = c;
            const uint8_t *e = r + k * 4;
            if (a != e[3] || (a && (R != e[0] || G != e[1] || B != e[2]))) {
                printf("  pixel %d : %02x%02x%02x/%02x au lieu de %02x%02x%02x/%02x\n", k, R, G, B, a, e[0], e[1], e[2], e[3]);
                bad = 1;
            }
        }
        printf("%-28s %s (%dx%d)\n", argv[i], bad ? "ÉCHEC" : "ok", w, h);
        fails += bad;
        free(px); free(d); free(r);
    }
    printf("%s\n", fails ? "Des tests ont échoué." : "Tous les tests sont réussis.");
    return fails != 0;
}
