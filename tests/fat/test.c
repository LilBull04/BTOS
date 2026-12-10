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
    fat_unmount(f);
    f = fat_mount(&d, 2048);
    int n = 0; fat_walk(f, lister, &n);
    CHECK(n == 1 + 4 + 1 + 1 + 1 + 119 + 1, "nombre d'entrées après remontage");
    fat_unmount(f);
    fclose(img);
    printf("%s (%d entrées)\n", fails ? "Des tests ont échoué." : "Tous les tests de fat.c sont réussis.", n);
    return fails != 0;
}
