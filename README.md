# BTOS

Un système d'exploitation écrit **entièrement de zéro** : ni Linux, ni Windows en dessous.
Interface « verre » (fenêtres translucides et dépolies, dock flottant), et capacité à lancer
de **vrais programmes Windows (.exe)**.

![Terminal lançant un .exe Windows](docs/captures/terminal-exe.png)

## Ce qui marche déjà (v0.2 « Brise »)

- **Noyau x86 32 bits** démarré par GRUB (Multiboot) : GDT, interruptions, minuterie, horloge.
- **Pilotes** : clavier AZERTY (accents, touches mortes ^ et ¨) et QWERTY, souris PS/2, écran graphique 1024×768.
- **Moteur graphique maison** : anti-crénelage, coins arrondis, ombres, flou, texte lissé.
- **Bureau « verre »** : fenêtres déplaçables, redimensionnables, agrandir/réduire/fermer, dock, menu Démarrer (bouton prisme ou touche Windows), icônes du bureau, horloge.
- **Réseau maison** : pilote de carte Realtek RTL8139, pile TCP/IP écrite de zéro (Ethernet, ARP, IPv4, ICMP, UDP, DHCP, DNS, TCP, HTTP/1.1). Commandes `reseau` et `ping` (latence à la milliseconde, utile pour les jeux en ligne).
- **Navigateur web BTOS** : écrit de zéro, thème verre, barre d'adresse (adresse ou recherche), liens, historique, molette, titres, listes, texte préformaté, accents.
- **Fluidité** : le curseur est dessiné directement à l'écran, un mouvement de souris ne recompose plus tout le bureau.
- **Applications** : Terminal, Fichiers, Navigateur, Bloc-notes, À propos.
- **Programmes Windows (.exe)** : chargeur PE32 + 21 fonctions Win32 réécrites (console, mémoire, temps, `MessageBoxA`). Deux .exe de démonstration, compilés avec le compilateur Windows standard (MinGW).

| Navigateur | Ping | Fichiers et Bloc-notes | .exe graphique |
|---|---|---|---|
| ![](docs/captures/navigateur.png) | ![](docs/captures/ping.png) | ![](docs/captures/fichiers-bloc-notes.png) | ![](docs/captures/boite-exe.png) |

## Limites actuelles (à lire)

- **Pas encore de HTTPS** : la plupart des grands sites (YouTube, Google…) exigent une connexion chiffrée (TLS).
  Le navigateur affiche alors une page d'explication. Prochaine étape : écrire TLS 1.3.
- **Pas de JavaScript, d'images ni de vidéo** dans le navigateur pour l'instant.
- **Jeux en ligne** : les jeux Windows ont besoin de DirectX/OpenGL, de pilotes de carte graphique et de
  centaines de fonctions Win32 qui n'existent pas encore. Le réseau et la mesure de latence sont la première brique.
- Carte réseau prise en charge : Realtek RTL8139 (proposée par QEMU). Les cartes Intel (e1000, utilisée par VirtualBox) et les cartes récentes viendront ensuite.

## Construire et lancer

Sous Linux, WSL (Windows) ou macOS avec les outils suivants :

```bash
# Debian / Ubuntu / WSL
sudo apt install build-essential nasm grub-pc-bin grub-common xorriso mtools qemu-system-x86 gcc-mingw-w64-i686

make        # produit build/btos.iso
make run    # lance l'ISO dans QEMU
```

L'ISO peut aussi être démarrée dans VirtualBox / VMware (type « Other 32-bit », 256 Mo de RAM)
ou gravée sur une clé USB pour un vrai PC en mode BIOS/Legacy.
Pour avoir Internet dans BTOS, utilisez QEMU (`make run`) : VirtualBox ne propose pas encore de carte compatible.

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
  net.c       pilote réseau + pile TCP/IP + HTTP
  browser.c   navigateur web
programmes/   sources des .exe de démonstration
rootfs/       fichiers copiés dans le disque virtuel (C:\)
tools/        outils de construction (génération des polices)
docs/         feuille de route, captures
```

Voir [docs/FEUILLE-DE-ROUTE.md](docs/FEUILLE-DE-ROUTE.md) pour la suite, et [CLAUDE.md](CLAUDE.md) pour les règles du projet.

## Polices

Les polices sont converties en bitmaps par `tools/genfont.py` à partir de polices libres :
Inter (SIL Open Font License) et DejaVu Sans Mono (licence Bitstream Vera / domaine public).
