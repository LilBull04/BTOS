# BTOS — reprise du projet dans Claude Code

Ce fichier sert à reprendre le travail dans **Claude Code**, sur le PC d'Allan (LilBull04), après les sessions menées dans l'app Claude. Lis aussi `CLAUDE.md`, qui contient les règles du projet : français, tout écrit de zéro sauf mention contraire, zéro avertissement de compilation.

## 1. Le projet en bref

**BTOS** est un système d'exploitation 32 bits x86, écrit de zéro. Il n'est basé ni sur Linux ni sur Windows. Il démarre via GRUB (Multiboot) et tourne dans QEMU.

- **Équipe** : Allan (GitHub **LilBull04**) et son ami Nathan (GitHub **ROUDERGUENathan**, qui a aussi Claude). Coordination par les *issues* GitHub. Répartition :
  - le Claude de Nathan : robustesse de `pe.c`, `mem.c`, `net.c`, `tls.c`, et le pilote e1000 ;
  - LilBull04 : navigateur et interface.
- **Dépôt** : https://github.com/LilBull04/BTOS (public). Il y a aussi un tableau de projet : https://github.com/users/ROUDERGUENathan/projects/3.

### ⚠️ GitHub n'est pas à jour

Le dépôt s'arrête à la **version 0.3**. Les commits locaux **0.4 → 0.8** sont dans l'archive `BTOS-source-git.zip`, dossier `.git` inclus.

**Première tâche dans Claude Code** : dézipper l'archive, vérifier `git log`, puis :

```
git remote add origin https://github.com/LilBull04/BTOS.git   # si absent
git pull --rebase origin main   # Nathan a peut-être poussé entre-temps
git push origin main
```

En cas de conflit avec les commits de Nathan, fusionne avec soin : ne réécris pas son travail.

## 2. Compiler et lancer

Paquets nécessaires (Ubuntu/Debian) :

```
sudo apt install build-essential gcc-multilib nasm grub-pc-bin grub-common xorriso mtools \
                 qemu-system-x86 mingw-w64 python3-pil ffmpeg
```

Commandes :

```
make                # → build/btos.iso
make run            # QEMU : -m 1G -nic user,model=rtl8139 -k fr
make fonts          # régénère les polices (tools/genfont.py, Pillow)
```

À ajouter à `make run` et à `lancer-btos.sh` (pas encore fait) :

```
-machine accel=kvm:tcg                        # KVM : 10 à 50 fois plus rapide
-audiodev pa,id=son -device AC97,audiodev=son # carte son pour le lecteur vidéo
```

Ne pas lancer QEMU en root (`sudo su`), sinon l'affichage GTK échoue.

**Scripts sur le PC**, dans `~/Téléchargements` (copiés aussi dans `tools/`) :

- `lancer-btos.sh` : installe QEMU, lance l'IA locale et Chrome distant, puis démarre la dernière ISO `BTOS-*.iso`.
- `ia-locale.sh` : installe Ollama et le modèle `qwen2.5:7b` (par défaut).
- `chrome-distant.sh` : Xvfb + Chrome + x11vnc sur `localhost:5905`. Le partage reste lié à localhost.

Depuis BTOS, l'hôte est joignable à l'adresse **10.0.2.2** (réseau utilisateur de QEMU) :

| Port | Service |
|---|---|
| 11434 | Ollama |
| 5905 | VNC |
| 8090 | passerelle YouTube |

## 3. Architecture (version 0.8 « BTIA »)

### Noyau (`kernel/`)

- **Démarrage et matériel**
  - `boot.asm` : entrée, pile de 256 Ko, ISR, et `call_on_stack(fn, arg, stack_top)`.
  - `cpu.c` : GDT, IDT, PIC, PIT à 100 Hz (`ticks`).
  - `mem.c` : tas (`kmalloc`, `kcalloc`, `kfree`).
  - `drivers.c` : clavier PS/2 (AZERTY avec touches mortes, ou QWERTY), souris avec molette, RTC.
- **Interface**
  - `gfx.c` : framebuffer VBE 1024×768×32 ; flou, ombres et coins arrondis anticrénelés ; polices Inter et DejaVu Mono.
  - `wm.c` : fenêtres « verre », dock, menu Démarrer, 5 thèmes, `wm_confirm`, `wm_notify`, `wm_add_idle` (8 fonctions au plus). Le curseur est posé directement à l'écran.
  - `apps.c` : Terminal (commandes en français), Fichiers, Bloc-notes, À propos.
  - `vfs.c` : système de fichiers en RAM, chargé depuis un initrd TAR (`rootfs/`).
- **Programmes Windows** : `pe.c` charge les .exe PE32 et fournit une mini-couche Win32 de 21 fonctions. Démos dans `programmes/`.
- **Réseau et sécurité**
  - `net.c` : RTL8139, Ethernet, ARP, IPv4, ICMP, UDP, DHCP, DNS, TCP, HTTP/1.1.
    - TCP a 4 connexions, choisies par `tcp_use(slot)` : 0 = navigateur, 1 = VNC, 2 = IA, **3 = libre (prévu pour la vidéo)**.
    - Les fonctions `pci_read` et `pci_write` y sont `static` : il faut les exporter, ou en recopier dans le nouveau pilote.
  - `crypto.c` : SHA-256, HMAC, HKDF, X25519, ChaCha20-Poly1305, AES-128-GCM (vérifiés contre la bibliothèque Python `cryptography`).
  - `tls.c` : client TLS 1.3. Le certificat **n'est pas vérifié** : cadenas orange, ne jamais dire « sûr ».
- **Navigateur et JavaScript**
  - `browser.c` : mise en page HTML en flux (texte, liens, images JPEG en ligne, listes, titres), historique, molette.
    - YouTube actuel : extraction de `ytInitialData`, puis rendu par `/Systeme/youtube.js`.
  - `jpeg.c` : décodeur JPEG baseline (`jpeg_decode`, qui renvoie de l'ARGB).
  - `js.c` / `jsrun.c` : moteur JavaScript maison. Interpréteur d'arbre, classes, déstructuration, closures, JSON, etc. Il tourne sur une pile de 4 Mo. Sa sortie est identique à Node sur `tests/js`.
- **Applications réseau**
  - `vnc.c` : client RFB 3.8 « Chrome distant » (Raw + CopyRect).
  - `ai.c` : **BTIA**, client Ollama (`/api/chat` en flux) avec 13 outils qui agissent sur l'OS. Les actions destructrices passent par `wm_confirm`.

### Tests (`tests/`)

- `tests/js/lancer.sh` compare la sortie de BTOS avec Node.
- `tests/youtube/` contient des pages YouTube d'exemple.
- `tests/ia/faux-ollama.py` simule Ollama.
- `tests/passerelle/faux-yt-dlp.py` simule yt-dlp (voir §4).

### Pistes de test automatisé, utilisées dans le bac à sable

- Lancer QEMU avec `-monitor unix:/tmp/mon.sock`, puis piloter par le moniteur : `sendkey`, `mouse_move`, `mouse_button`, et `screendump` pour les captures.
- Lancer des serveurs `openssl s_server -tls1_3` en local pour tester TLS.

## 4. TRAVAIL EN COURS : le vrai YouTube dans le navigateur, vidéo et son compris

**Demande d'Allan** : « travaille pour qu'on puisse accéder à YouTube sur le navigateur, prends du code d'ailleurs si besoin ».

**Choix retenu** : YouTube exige des jetons « PO » et des défis JavaScript qui changent souvent. Ils sont impossibles à suivre de façon fiable depuis BTOS. On utilise donc **yt-dlp et ffmpeg sur le PC**, derrière une passerelle locale. BTOS affiche tout nativement.

### ✅ Fait : `tools/passerelle-youtube.py`

C'est un serveur Python (bibliothèque standard uniquement) sur `127.0.0.1:8090`, que BTOS joint en `10.0.2.2:8090`. Il a été testé avec le faux yt-dlp.

Routes :

| Route | Rôle |
|---|---|
| `/`, `/results?search_query=…`, `/watch?v=ID&q=basse\|moyenne\|haute` | Pages HTML simples. Les liens sont **absolus** vers `https://www.youtube.com/...`, les miniatures vers `http://10.0.2.2:8090/thumb?v=ID`. |
| `/watch` (en plus) | La page contient `<video src="http://HOTE/stream?v=ID&q=…" width height data-duree>`. |
| `/thumb?v=ID` | Miniature réencodée en JPEG baseline 320×180, mise en cache et préparée en parallèle. |
| `/stream?v=ID&q=…&ar=FREQ&t=SECONDES` | **Flux BTV1**, décrit ci-dessous. |
| `/ping` | Répond `BTOS-passerelle 1`. |

**Format BTV1** (petit-boutiste) :

- **En-tête** de 22 octets :
  - `"BTV1"` ;
  - `u16` largeur, `u16` hauteur ;
  - `u16` images par seconde × 100 ;
  - `u32` fréquence audio (0 = pas de son) ;
  - `u32` durée en ms ;
  - `u32` début en ms.
- **Paquets** : `type(1)` + `u32 horodatage_ms` + `u32 longueur` + données.
  - `V` = une image JPEG baseline (yuvj420p, tables Huffman incluses) ;
  - `A` = son PCM s16le stéréo par tranches de 50 ms ;
  - `E` = fin.
- Les paquets sont entrelacés par horodatage.
- Mesure sur la vidéo de test : en qualité « moyenne » (480×270, 15 i/s, environ 10 Ko par image), le flux pèse environ 160 Ko/s de vidéo et 96 Ko/s de son à 24 kHz.

**Pour tester sans Internet :**

```
ffmpeg -f lavfi -i testsrc2=size=640x360:rate=30 -f lavfi -i sine=frequency=440 -t 40 -c:v libx264 -pix_fmt yuv420p -c:a aac -shortest /tmp/vid/test.mp4
ffmpeg -f lavfi -i mandelbrot=size=480x360 -frames:v 1 /tmp/vid/thumb.jpg
YTDLP=tests/passerelle/faux-yt-dlp.py BTOS_THUMB_URL=file:///tmp/vid/thumb.jpg python3 tools/passerelle-youtube.py
```

### ⏳ À faire (dans l'ordre)

1. **`tools/passerelle-youtube.sh`**, l'installateur sur le PC :
   - installer `ffmpeg` avec apt ;
   - installer yt-dlp dans `~/.local/bin`, depuis `https://github.com/yt-dlp/yt-dlp/releases/latest/download/yt-dlp` ;
   - installer un moteur JavaScript pour yt-dlp (**deno**, que yt-dlp exige maintenant pour YouTube), après confirmation de l'utilisateur ;
   - lancer `yt-dlp -U` ;
   - démarrer la passerelle.

   L'appeler depuis `lancer-btos.sh`, en arrière-plan.

2. **`kernel/son.c` + `son.h`**, pilote **AC97** (PCI 8086:2415) :
   - BAR0 = NAM (mixeur, E/S), BAR1 = NABM (bus maître). Activer les E/S et le bus maître dans la commande PCI.
   - Initialisation :
     - NABM `0x2C` ← 2 (lien AC actif) ;
     - NAM `0x00` ← 0 (réinitialisation) ;
     - NAM `0x02` (volume maître) ← 0 ;
     - NAM `0x18` (PCM) ← `0x0808`.
   - Fréquence variable (VRA) : si `NAM 0x28 & 1`, mettre `NAM 0x2A |= 1`, puis `NAM 0x2C` ← fréquence, et relire la valeur. Sinon, rester à 48000 Hz.
   - Sortie PCM sur NABM base `0x10` :
     - `0x10` = BDBAR (adresse physique ; la mémoire est mappée à l'identique) ;
     - `0x14` = CIV, `0x15` = LVI ;
     - `0x16` = SR (écrire `0x1C` pour l'acquitter) ;
     - `0x18` = PICB ;
     - `0x1B` = CR (2 = réinitialisation, 1 = lecture).
   - Liste de 32 descripteurs `{u32 adresse, u16 nb_échantillons, u16 drapeaux}`.
   - API prévue : `snd_init()`, `snd_set_rate(hz)` (renvoie la fréquence réelle), `snd_push(pcm, nb_trames)`, `snd_queued_frames()`, `snd_played_frames()` (horloge maîtresse audio/vidéo), `snd_stop()`.
   - Appeler `snd_init()` dans `main.c`, après `net_init()`.

3. **`kernel/video.c` + `video.h`**, lecteur BTV1 :
   - Connexion TCP **slot 3** : `tcp_connect(10.0.2.2, 8090)`, puis envoi d'une requête `GET … HTTP/1.0` et saut des en-têtes jusqu'à `\r\n\r\n`. Ajouter `&ar=<fréquence obtenue>` à `src`, ou `ar=0` sans carte son. Tampon `tcp_set_max(8 << 20)`.
   - Lecture non bloquante avec `tcp_take`, dans une fonction appelée par `wm_add_idle`. **Protéger contre la ré-entrée** : les attentes réseau appellent `wm_pump`, qui rappelle les fonctions d'inactivité. Toujours sauvegarder puis restaurer `tcp_use()`.
   - Synchronisation :
     - les paquets `A` vont vers `snd_push` ;
     - les paquets `V` sont décodés avec `jpeg_decode` quand leur horodatage est atteint ;
     - l'horloge est le son joué s'il y en a un, sinon `ticks` ;
     - on saute des images en cas de retard.
   - Commandes : un clic sur l'image met en pause ou relance ; un clic sur la barre de progression relance le flux avec `&t=`. Afficher le temps et la durée.
   - Affichage rapide : ajouter dans `wm.c` les fonctions `wm_can_fast(w)` (la fenêtre est au premier plan, pas de menu, rien à redessiner) et `wm_present_area(x, y, w, h)` (présenter la zone et redessiner le curseur). Elles permettent de dessiner l'image directement dans `screen`, sans recomposer tout le bureau. Sinon, utiliser `wm_dirty()`.
   - Libérer le lecteur à la fermeture de la fenêtre (`on_close`) et au changement de page.

4. **`browser.c`** :
   - Nouvelle balise `<video>` : un `run` de type `F_VIDEO` qui prend la largeur et la hauteur des attributs, bornées à la largeur de la page. Le lecteur est stocké dans `browser_t`. Le dessiner dans `browser_paint`, et gérer le clic dans `browser_mouse`.
   - Dans `load()` : si l'hôte est YouTube (`is_youtube`) et que la passerelle répond (`/ping`, échec rapide si la connexion est refusée), récupérer la page depuis `10.0.2.2:8090` avec le même chemin, en gardant l'URL youtube.com dans la barre d'adresse. Sinon, garder l'ancien chemin (ytInitialData) et afficher dans la barre d'état un message du type « lancez la passerelle ».
   - Mettre à jour la page d'accueil (`home_html`) et le `Lisez-moi`.

5. **Tests dans QEMU** avec `-audiodev wav,path=/tmp/son.wav,id=son -device AC97,audiodev=son` :
   - vérifier que le WAV contient bien le 440 Hz ;
   - prendre des captures de la recherche, de la page vidéo et de la lecture ;
   - mesurer les images par seconde réellement affichées, avec TCG et avec KVM.

6. **Version 0.9 « YouTube »** : mettre à jour `VERSION` dans `apps.c`, `README.md`, `docs/FEUILLE-DE-ROUTE.md` et `CLAUDE.md`. Faire le commit, pousser, puis prévenir Nathan dans une issue.

### Ensuite (idées)

- BTIA a été testée avec un faux Ollama seulement : la tester avec le vrai modèle.
- Vérifier les certificats TLS.
- Images PNG et WebP dans le navigateur.
- Formulaires HTML (`<input>`) pour pouvoir chercher depuis la page.

## 5. Règles à respecter

- **Aucun mot de passe** saisi par Claude : sudo, comptes, etc., c'est Allan qui les tape.
- Demander confirmation avant toute action destructrice. BTIA le fait déjà via `wm_confirm`.
- Le VNC et la passerelle écoutent **seulement sur localhost**.
- TLS n'est pas vérifié : ne pas présenter les connexions comme sûres.
- Le code repris d'ailleurs (yt-dlp, ffmpeg) reste **sur le PC**, en dehors du noyau. Le noyau reste écrit de zéro. Les exceptions doivent être notées dans `CLAUDE.md`.
- Langue : français, dans le code, les commentaires et l'interface.
