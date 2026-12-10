/* Tests de fat.c sur PC : disque virtuel dans un fichier, puis vérification par fsck.fat et mtools (lancer.sh). */
#include "disk.h"

static FILE *img;
bool disk_read(disk_t *d, uint64_t lba, int n, void *b) { (void)d; fseek(img, lba * 512, 0); return fread(b, 512, n, img) == (size_t)n; }
bool disk_write(disk_t *d, uint64_t lba, int n, const void *b) { (void)d; if (lba + n > d->sectors) return false; fseek(img, lba * 512, 0); return fwrite(b, 512, n, img) == (size_t)n; }

static int fails;
#define CHECK(c, m) do { if (!(c)) { fails++; printf("ÉCHEC : %s\n", m); } } while (0)

static void lister(const char *path, bool dir, const uint8_t *data, uint32_t size, void *u) {
    (void)data; (*(int *)u)++;
    printf("  %s %s (%u)\n", dir ? "[d]" : "   ", path, size);
}

int main(int argc, char **argv) {
    (void)argc;
    img = fopen(argv[1], "r+b");
    disk_t d = { .sectors = 64 * 2048 };
    CHECK(fat_format(&d, 2048, d.sectors - 2048), "formatage");
    fat_t *f = fat_mount(&d, 2048);
    CHECK(f, "montage");
    const char *txt = "Bonjour depuis BTOS !\n";
    CHECK(fat_write(f, "/Lisez-moi.txt", txt, strlen(txt)), "écriture simple");
    CHECK(fat_mkdir(f, "/Documents/Photos de vacances"), "dossiers imbriqués");
    CHECK(fat_write(f, "/Documents/Été à la plage.txt", "soleil", 6), "nom accentué");
    CHECK(fat_write(f, "/Documents/un nom de fichier vraiment très long pour tester les noms longs.md", "x", 1), "nom long");
    uint8_t *big = malloc(300000);
    for (int i = 0; i < 300000; i++) big[i] = (i * 7 + i / 513) & 255;
    CHECK(fat_write(f, "/Documents/gros.bin", big, 300000), "gros fichier");
    CHECK(fat_write(f, "/Documents/gros.bin", big, 1000), "réécriture plus petite");
    CHECK(fat_write(f, "/vide.txt", "", 0), "fichier vide");
    for (int i = 0; i < 120; i++) { char n[64]; snprintf(n, sizeof n, "/Beaucoup/fichier numéro %03d.txt", i); CHECK(fat_write(f, n, n, strlen(n)), "beaucoup de fichiers"); }
    CHECK(fat_write(f, "/Temp/a/b/c.txt", "c", 1), "dossier à supprimer");
    CHECK(fat_remove(f, "/Temp"), "suppression récursive");
    CHECK(fat_remove(f, "/Beaucoup/fichier numéro 007.txt"), "suppression d'un fichier");
    uint32_t sz; uint8_t *r;
    r = fat_read(f, "/documents/ÉTÉ À LA PLAGE.TXT", &sz);
    CHECK(!r, "casse ASCII seulement (les accents comptent) : attendu introuvable");
    r = fat_read(f, "/DOCUMENTS/Été à la plage.txt", &sz);
    CHECK(r && sz == 6 && !memcmp(r, "soleil", 6), "relecture accentuée, casse ignorée"); free(r);
    r = fat_read(f, "/Documents/gros.bin", &sz);
    CHECK(r && sz == 1000 && !memcmp(r, big, 1000), "relecture du gros fichier réécrit"); free(r);
    CHECK(fat_write(f, "/Documents/gros2.bin", big, 300000), "deuxième gros fichier");
    r = fat_read(f, "/Documents/gros2.bin", &sz);
    CHECK(r && sz == 300000 && !memcmp(r, big, 300000), "relecture 300 Ko"); free(r);
    CHECK(!fat_read(f, "/Temp/a/b/c.txt", &sz), "fichier supprimé introuvable");
    /* suppression d'un gros dossier aux noms longs (plus de 64 entrées, noms de plus de 127 caractères) */
    for (int i = 0; i < 90; i++) {
        char nm[300]; snprintf(nm, sizeof nm, "/Gros dossier/%03d %s.txt", i,
            "un nom vraiment très très long qui dépasse largement les cent vingt-sept caractères pour vérifier la suppression complète");
        CHECK(fat_write(f, nm, "z", 1), "écriture nom très long");
    }
    CHECK(fat_write(f, "/Gros dossier/Sous/encore/plus/bas.txt", "b", 1), "sous-dossiers profonds");
    CHECK(fat_remove(f, "/Gros dossier"), "suppression du gros dossier");
    CHECK(!fat_read(f, "/Gros dossier/Sous/encore/plus/bas.txt", &sz), "gros dossier bien supprimé");
    /* disque plein : la réécriture échoue mais l'ancien contenu reste intact */
    CHECK(fat_write(f, "/garde.txt", "ancien contenu", 14), "fichier à protéger");
    uint32_t huge = 80u << 20;
    uint8_t *h = calloc(1, huge);
    CHECK(!fat_write(f, "/garde.txt", h, huge), "réécriture trop grosse refusée");
    r = fat_read(f, "/garde.txt", &sz);
    CHECK(r && sz == 14 && !memcmp(r, "ancien contenu", 14), "ancien contenu intact après échec"); free(r);
    CHECK(!fat_write(f, "/trop gros.bin", h, huge), "nouveau fichier trop gros refusé");
    CHECK(!fat_read(f, "/trop gros.bin", &sz), "pas d'entrée pour le fichier refusé");
    free(h);
    CHECK(fat_write(f, "/après plein.txt", "ok", 2), "écriture possible après l'échec (place rendue)");
    CHECK(fat_remove(f, "/après plein.txt") && fat_remove(f, "/garde.txt"), "nettoyage");
    fat_unmount(f);
    f = fat_mount(&d, 2048);
    int n = 0; fat_walk(f, lister, &n, 0);
    CHECK(n == 1 + 4 + 1 + 1 + 1 + 119 + 1, "nombre d'entrées après remontage");
    fat_unmount(f);
    fclose(img);
    free(big);
    printf("%s (%d entrées)\n", fails ? "Des tests ont échoué." : "Tous les tests de fat.c sont réussis.", n);
    return fails != 0;
}
