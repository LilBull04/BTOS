/* BTOS — pilote de disques SATA en mode AHCI, écrit d'après la spécification publique d'Intel
 * (« Serial ATA AHCI 1.3.1 »). C'est le mode des disques de presque tous les PC récents.
 * Le contrôleur est un périphérique PCI (classe 01, sous-classe 06, interface 01) dont la mémoire
 * de registres (ABAR, BAR5) est lue directement : BTOS n'utilise pas la pagination, les adresses
 * physiques sont donc les mêmes que les adresses du noyau. Chaque port du contrôleur a une liste de
 * commandes ; on n'utilise que l'emplacement 0, en attendant la fin de chaque commande (pas d'IRQ).
 * Les transferts se font par DMA : le contrôleur lit ou écrit directement dans la mémoire. */
#include "disk.h"

/* ---------------------------------------------------------------- PCI */
static inline void outl_(uint16_t p, uint32_t v) { __asm__ volatile("outl %0,%1" :: "a"(v), "Nd"(p)); }
static inline uint32_t inl_(uint16_t p) { uint32_t v; __asm__ volatile("inl %1,%0" : "=a"(v) : "Nd"(p)); return v; }
static uint32_t pci_rd(int bus, int dev, int fn, int off) {
    outl_(0xCF8, 0x80000000u | (bus << 16) | (dev << 11) | (fn << 8) | (off & 0xFC));
    return inl_(0xCFC);
}
static void pci_wr(int bus, int dev, int fn, int off, uint32_t v) {
    outl_(0xCF8, 0x80000000u | (bus << 16) | (dev << 11) | (fn << 8) | (off & 0xFC));
    outl_(0xCFC, v);
}

/* ---------------------------------------------------------------- registres */
enum { CAP = 0x00, GHC = 0x04, PI = 0x0C, VS = 0x10, CAP2 = 0x24, BOHC = 0x28 };
enum { P_CLB = 0x00, P_CLBU = 0x04, P_FB = 0x08, P_FBU = 0x0C, P_IS = 0x10, P_IE = 0x14, P_CMD = 0x18,
       P_TFD = 0x20, P_SIG = 0x24, P_SSTS = 0x28, P_SERR = 0x30, P_CI = 0x38 };
enum { CMD_ST = 1, CMD_FRE = 1 << 4, CMD_FR = 1 << 14, CMD_CR = 1 << 15 };
#define SIG_ATA 0x00000101u

typedef struct {
    volatile uint8_t *regs;            /* registres du port */
    uint32_t *clb;                     /* liste de commandes (32 en-têtes de 32 octets) */
    uint8_t *fis;                      /* FIS reçus */
    uint8_t *table;                    /* table de la commande 0 (FIS + 1 descripteur PRD) */
    uint8_t *bounce;                   /* tampon si l'adresse fournie est impaire */
} ahci_port_t;

static inline uint32_t rd(volatile uint8_t *b, int off) { return *(volatile uint32_t *)(b + off); }
static inline void wr(volatile uint8_t *b, int off, uint32_t v) { *(volatile uint32_t *)(b + off) = v; }

/* mémoire alignée (jamais libérée : les ports restent actifs tant que BTOS tourne) */
static void *aligned(uint32_t size, uint32_t align) {
    uint8_t *p = kcalloc(size + align);
    return (void *)(((uintptr_t)p + align - 1) & ~(uintptr_t)(align - 1));
}

static bool port_stop(volatile uint8_t *p) {
    wr(p, P_CMD, rd(p, P_CMD) & ~CMD_ST);
    for (int i = 0; i < 1000000 && (rd(p, P_CMD) & CMD_CR); i++) {}
    wr(p, P_CMD, rd(p, P_CMD) & ~CMD_FRE);
    for (int i = 0; i < 1000000 && (rd(p, P_CMD) & CMD_FR); i++) {}
    return !(rd(p, P_CMD) & (CMD_CR | CMD_FR));
}

static bool wait_idle(volatile uint8_t *p) {
    for (int i = 0; i < 5000000; i++) if (!(rd(p, P_TFD) & 0x88)) return true;   /* BSY | DRQ */
    return false;
}

/* envoie une commande ATA (FIS « hôte vers disque ») et attend sa fin */
static bool issue(ahci_port_t *ap, uint8_t command, uint64_t lba, int count, void *buf, uint32_t bytes, bool write) {
    volatile uint8_t *p = ap->regs;
    if (!wait_idle(p)) return false;
    void *dma = buf;
    if (((uintptr_t)buf & 1) && bytes) {                       /* le DMA demande une adresse paire */
        dma = ap->bounce;
        if (write) memcpy(dma, buf, bytes);
    }
    uint32_t *h = ap->clb;                                      /* en-tête de la commande 0 */
    h[0] = 5 | (write ? 1 << 6 : 0) | ((bytes ? 1u : 0u) << 16); /* FIS de 5 mots, 1 descripteur */
    h[1] = 0;
    h[2] = (uint32_t)(uintptr_t)ap->table; h[3] = 0;
    uint8_t *t = ap->table;
    memset(t, 0, 0x90);
    t[0] = 0x27; t[1] = 0x80; t[2] = command;                   /* FIS H2D, bit « commande » */
    t[4] = lba; t[5] = lba >> 8; t[6] = lba >> 16; t[7] = 1 << 6;
    t[8] = lba >> 24; t[9] = lba >> 32; t[10] = lba >> 40;
    t[12] = count; t[13] = count >> 8;
    if (bytes) {
        uint32_t *prd = (uint32_t *)(t + 0x80);
        prd[0] = (uint32_t)(uintptr_t)dma; prd[1] = 0; prd[2] = 0;
        prd[3] = bytes - 1;
    }
    wr(p, P_IS, 0xFFFFFFFF);
    wr(p, P_CI, 1);
    bool ok = false;
    for (int i = 0; i < 20000000; i++) {
        if (rd(p, P_IS) & (1u << 30)) break;                    /* erreur de fichier de tâche */
        if (!(rd(p, P_CI) & 1)) { ok = true; break; }
    }
    if (ok && (rd(p, P_TFD) & 1)) ok = false;                   /* bit ERR */
    if (!ok) {                                                  /* on relance le port après une erreur */
        port_stop(p);
        wr(p, P_SERR, 0xFFFFFFFF); wr(p, P_IS, 0xFFFFFFFF);
        wr(p, P_CMD, rd(p, P_CMD) | CMD_FRE);
        wr(p, P_CMD, rd(p, P_CMD) | CMD_ST);
        return false;
    }
    if (dma != buf && !write) memcpy(buf, dma, bytes);
    return true;
}

bool ahci_rw(disk_t *d, uint64_t lba, int count, void *buf, bool write) {
    ahci_port_t *ap = d->port;
    if (!ap || count < 1 || count > 256 || lba + count > d->sectors) return false;
    if (!issue(ap, write ? 0x35 : 0x25, lba, count, buf, count * 512, write)) {   /* DMA EXT (compte sur 16 bits) */
        kprintf("AHCI : erreur %s secteur %u\n", write ? "d'ecriture" : "de lecture", (uint32_t)lba);
        return false;
    }
    if (write && !issue(ap, 0xEA, 0, 0, 0, 0, false)) return false;               /* vide le cache */
    return true;
}

static void add_port(volatile uint8_t *abar, int i, disk_t *out, int *n, int max) {
    volatile uint8_t *p = abar + 0x100 + i * 0x80;
    uint32_t ssts = rd(p, P_SSTS);
    if ((ssts & 0x0F) != 3 || ((ssts >> 8) & 0x0F) != 1) return;   /* rien de branché ou lien en veille */
    if (rd(p, P_SIG) != SIG_ATA) return;                          /* lecteur de CD (ATAPI) ou autre */
    if (!port_stop(p)) { kprintf("AHCI : port %d ne s'arrete pas\n", i); return; }
    ahci_port_t *ap = kcalloc(sizeof *ap);
    ap->regs = p;
    ap->clb = aligned(1024, 1024);
    ap->fis = aligned(256, 256);
    ap->table = aligned(256, 128);
    ap->bounce = aligned(256 * 512, 4096);
    wr(p, P_CLB, (uint32_t)(uintptr_t)ap->clb); wr(p, P_CLBU, 0);
    wr(p, P_FB, (uint32_t)(uintptr_t)ap->fis); wr(p, P_FBU, 0);
    wr(p, P_SERR, 0xFFFFFFFF);
    wr(p, P_IS, 0xFFFFFFFF);
    wr(p, P_IE, 0);                                               /* pas d'interruption */
    wr(p, P_CMD, rd(p, P_CMD) | CMD_FRE);
    wait_idle(p);
    wr(p, P_CMD, rd(p, P_CMD) | CMD_ST);
    uint16_t *id = aligned(512, 2);
    if (!issue(ap, 0xEC, 0, 0, id, 512, false)) { kprintf("AHCI : port %d ne repond pas (IDENTIFY)\n", i); return; }
    if (*n >= max) return;
    disk_t *d = &out[(*n)++];
    memset(d, 0, sizeof *d);
    d->kind = DISK_AHCI; d->port = ap; d->lba48 = true;
    for (int k = 0; k < 20; k++) { d->model[k * 2] = id[27 + k] >> 8; d->model[k * 2 + 1] = id[27 + k] & 0xFF; }
    for (int k = 39; k >= 0 && (d->model[k] == ' ' || !d->model[k]); k--) d->model[k] = 0;
    d->sectors = (uint64_t)id[100] | (uint64_t)id[101] << 16 | (uint64_t)id[102] << 32 | (uint64_t)id[103] << 48;
    if (!d->sectors) d->sectors = (uint32_t)id[60] | (uint32_t)id[61] << 16;
    if (!d->sectors) { (*n)--; return; }
    kprintf("Disque : %s, %u Mo (SATA, AHCI port %d)\n", d->model, (uint32_t)(d->sectors / 2048), i);
}

/* cherche les contrôleurs AHCI et ajoute leurs disques à out ; renvoie le nombre ajouté */
int ahci_init(disk_t *out, int max) {
    int n = 0;
    for (int bus = 0; bus < 256; bus++)
        for (int dev = 0; dev < 32; dev++)
            for (int fn = 0; fn < 8; fn++) {
                uint32_t idr = pci_rd(bus, dev, fn, 0);
                if ((idr & 0xFFFF) == 0xFFFF) { if (!fn) break; continue; }
                uint32_t cls = pci_rd(bus, dev, fn, 8);
                if ((cls >> 8) == 0x010601) {                       /* stockage / SATA / AHCI */
                    uint32_t bar = pci_rd(bus, dev, fn, 0x24) & ~0xFu;
                    if (!bar) continue;
                    pci_wr(bus, dev, fn, 4, pci_rd(bus, dev, fn, 4) | 0x6);   /* mémoire + DMA (bus master) */
                    volatile uint8_t *abar = (volatile uint8_t *)(uintptr_t)bar;
                    if ((rd(abar, CAP2) & 1) && (rd(abar, BOHC) & 1)) {   /* le BIOS rend la main au système */
                        wr(abar, BOHC, rd(abar, BOHC) | 2);
                        for (int i = 0; i < 2000000 && (rd(abar, BOHC) & 1); i++) {}
                    }
                    wr(abar, GHC, rd(abar, GHC) | (1u << 31));             /* mode AHCI */
                    uint32_t pi = rd(abar, PI), vs = rd(abar, VS);
                    kprintf("AHCI : controleur %x:%x version %u.%u, ports %x\n", idr & 0xFFFF, idr >> 16, vs >> 16, (vs >> 8) & 0xFF, pi);
                    for (int i = 0; i < 32; i++) if (pi & (1u << i)) add_port(abar, i, out, &n, max);
                }
                if (!fn && !(pci_rd(bus, dev, 0, 0x0C) & 0x800000)) break;  /* pas multifonction */
            }
    return n;
}
