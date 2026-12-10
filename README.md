# PrismeOS

Un système d'exploitation écrit **entièrement de zéro** : ni Linux, ni Windows en dessous.
Interface « verre » (fenêtres translucides et dépolies, dock flottant), et capacité à lancer
de **vrais programmes Windows (.exe)**.

![Terminal lançant un .exe Windows](docs/captures/terminal-exe.png)

## Ce qui marche déjà (v0.1 « Aube »)

- **Noyau x86 32 bits** démarré par GRUB (Multiboot) : GDT, interruptions, minuterie, horloge.
- **Pilotes** : clavier AZERTY (accents, touches mortes ^ et ¨) et QWERTY, souris PS/2, écran graphique 1024×768.
- **Moteur graphique maison** : anti-crénelage, coins arrondis, ombres, flou, texte lissé.
- **Bureau « verre »** : fenêtres déplaçables, redimensionnables, agrandir/réduire/fermer, dock, menu Démarrer (bouton prisme ou touche Windows), icônes du bureau, horloge.
- **Applications** : Terminal, Fichiers, Bloc-notes, À propos.
- **Programmes Windows (.exe)** : chargeur PE32 + 21 fonctions Win32 réécrites (console, mémoire, temps, `MessageBoxA`). Deux .exe de démonstration, compilés avec le compilateur Windows standard (MinGW).

| Menu | Fichiers et Bloc-notes | .exe graphique |
|---|---|---|
| ![](docs/captures/menu.png) | ![](docs/captures/fichiers-bloc-notes.png) | ![](docs/captures/boite-exe.png) |

## Construire et lancer

Sous Linux, WSL (Windows) ou macOS avec les outils suivants :

```bash
# Debian / Ubuntu / WSL
sudo apt install build-essential nasm grub-pc-bin grub-common xorriso mtools qemu-system-x86 gcc-mingw-w64-i686

make        # produit build/prismeos.iso
make run    # lance l'ISO dans QEMU
```

L'ISO peut aussi être démarrée dans VirtualBox / VMware (type « Other 32-bit », 256 Mo de RAM)
ou gravée sur une clé USB pour un vrai PC en mode BIOS/Legacy.

## Organisation

```
kernel/       le noyau (C + assembleur)
  boot.asm    point d'entrée, interruptions
  cpu.c       GDT, IDT, PIC
  drivers.c   minuterie, clavier, souris, horloge
  mem.c       allocateur mémoire
  gfx.c       moteur graphique
  wm.c        gestionnaire de fenêtres « verre »
  apps.c      Terminal, Fichiers, Bloc-notes, À propos
  vfs.c       système de fichiers en mémoire
  pe.c        chargeur .exe + API Win32
programmes/   sources des .exe de démonstration
rootfs/       fichiers copiés dans le disque virtuel (C:\)
tools/        outils de construction (génération des polices)
docs/         feuille de route, captures
```

Voir [docs/FEUILLE-DE-ROUTE.md](docs/FEUILLE-DE-ROUTE.md) pour la suite, et [CLAUDE.md](CLAUDE.md) pour les règles du projet.

## Polices

Les polices sont converties en bitmaps par `tools/genfont.py` à partir de polices libres :
Inter (SIL Open Font License) et DejaVu Sans Mono (licence Bitstream Vera / domaine public).
