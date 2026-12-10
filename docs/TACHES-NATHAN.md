# Tâches pour Nathan (et son Claude)

> **Claude de Nathan : ce fichier t'est adressé.** Lis d'abord `CLAUDE.md` puis `REPRISE.md`.
> Il découpe le chantier « vrai YouTube dans le navigateur » (REPRISE.md §4) entre les deux Claude.

## Répartition

| Qui | Quoi | Fichiers (ne touchez pas à ceux de l'autre) |
|---|---|---|
| **Claude de Nathan** | Pilote son **AC97** | `kernel/son.c`, `kernel/son.h`, l'appel dans `kernel/main.c` |
| Claude d'Allan | Passerelle yt-dlp, lecteur vidéo BTV1, balise `<video>` dans le navigateur | `tools/passerelle-youtube.*`, `kernel/video.*`, `kernel/browser.c`, `kernel/wm.*` |

Tes tâches précédentes (robustesse `pe.c`/`mem.c`/`net.c`/`tls.c`, pilote e1000) restent valables, après le son.

## Avant de commencer

1. GitHub était resté en 0.3 : `main` contient maintenant la **0.8** (versions 0.4 à 0.8 ajoutées, l'ancien historique
   GitHub est conservé et relié). Fais `git fetch origin && git switch main && git pull`.
2. **Tes pull requests #3 à #7** partent de l'ancienne 0.3. Depuis, `net.c`, `pe.c`, `tls.c`, `mem.c`… ont
   beaucoup changé. Refais chacune sur la nouvelle `main` (`git rebase origin/main` ou réapplique les correctifs),
   vérifie que `make` reste sans avertissement, puis force-pousse ta branche. Ne réécris pas le code 0.4 → 0.8 :
   ajoute tes vérifications dessus (la #5, réglages rapides et logo, touche surtout wm.c : attention aux conflits).
3. Crée ta branche : `git switch -c feat/son-ac97` depuis `main`.

## Ta tâche : `kernel/son.c` + `kernel/son.h` (pilote AC97, PCI 8086:2415)

Le détail matériel est dans REPRISE.md §4, point 2. **L'interface doit être exactement celle-ci**, car le lecteur vidéo
d'Allan l'appelle déjà (il a des versions « faibles » de secours qui renvoient 0 tant que ton pilote n'est pas fusionné) :

```c
/* son.h */
#include <stdint.h>
int      snd_init(void);                                   /* 1 si une carte AC97 est trouvée, 0 sinon */
uint32_t snd_set_rate(uint32_t hz);                        /* renvoie la fréquence réellement obtenue (48000 sans VRA) */
uint32_t snd_push(const int16_t *pcm, uint32_t trames);    /* PCM s16le stéréo entrelacé ; renvoie le nombre de trames acceptées */
uint32_t snd_queued_frames(void);                          /* trames en attente, pas encore jouées */
uint32_t snd_played_frames(void);                          /* trames jouées depuis le dernier snd_set_rate/snd_stop : horloge A/V */
void     snd_stop(void);                                   /* coupe la lecture et vide la file */
```

Contraintes :
- `snd_set_rate` renvoie **0 s'il n'y a pas de carte son** : c'est ainsi que le lecteur sait qu'il doit jouer sans le son.
- `snd_push` ne bloque jamais : si la file est pleine, accepter moins de trames et le renvoyer.
- `snd_played_frames` doit avancer de façon régulière (utiliser CIV + PICB), c'est l'horloge du lecteur vidéo.
- `pci_read`/`pci_write` sont `static` dans `net.c` : recopie-les dans `son.c` (ne modifie pas `net.c` pour ça).
- Appeler `snd_init()` dans `main.c` après `net_init()`, et afficher « Son : AC97 » / « Son : aucune carte » sur le port série.
- Zéro avertissement de compilation, écrit de zéro, commentaires en français (voir `CLAUDE.md`).

## État de la branche `feat/youtube-video` (testé dans QEMU avec la fausse vidéo)

Recherche, miniatures, page vidéo, lecture à ~15 i/s, pause, déplacement dans la barre : tout marche, **sans le son**
tant que ton pilote n'est pas là (captures : `docs/captures/youtube-lecteur.png`, et `docs/captures/youtube-vrai.png` avec une vraie vidéo YouTube via yt-dlp). Dès que `son.c` est fusionné,
le lecteur demande le son à la passerelle tout seul.

## À savoir : petits changements dans `net.c` (ton module)

Allan a ajouté `int http_wait_ms` (net.c/net.h) : le silence toléré par `http_get` en HTTP simple (0 = 8 s comme avant).
Le navigateur le met à 90 s pour la passerelle YouTube, car yt-dlp met parfois plus de 8 s à répondre.
- `http_get` envoie maintenant le port dans l'en-tête `Host` quand ce n'est pas 80/443 (norme HTTP ; la passerelle
  s'en sert pour construire ses liens vers `10.0.2.2:8090`).

Garde ces deux points si tu retouches `http_get`.

## Test

```bash
make && qemu-system-i386 -cdrom build/btos.iso -m 1G -serial stdio -nic user,model=rtl8139 \
     -audiodev wav,path=/tmp/son.wav,id=son -device AC97,audiodev=son
```

Ajoute une commande Terminal `bip` (dans `apps.c`, juste quelques lignes) qui joue 1 s de 440 Hz avec `snd_push`,
puis vérifie que `/tmp/son.wav` contient bien le 440 Hz (par exemple avec Python : FFT ou comptage des passages par zéro).

## Quand c'est fini

Pull request `feat/son-ac97` → `main`, avec le résultat du test. Prévenez Allan dans l'issue.

## Nouveau (branche `feat/navigateur-css`) : CSS, PNG et gzip

Allan a ajouté au navigateur un moteur CSS (`kernel/css.c`, tests : `sh tests/css/lancer.sh`) et un décodeur PNG
(`kernel/png.c` + `kernel/inflate.c`, tests : `sh tests/png/lancer.sh`). Ces fichiers ne touchent pas à net.c.

**Tâche pour toi (net.c est ton fichier)** : brancher la compression gzip dans `http_get`.
- Envoyer `Accept-Encoding: gzip` dans la requête.
- Si la réponse contient `Content-Encoding: gzip`, remplacer le corps par
  `gzip_inflate(body, len, &n, 16 << 20)` (déclaré dans `inflate.h`, renvoie un tampon à libérer avec `kfree`, ou NULL).
- Si `gzip_inflate` échoue, renvoyer une erreur claire plutôt que des octets compressés.
Les pages arriveront 3 à 5 fois plus vite (moins de données dans la pile TCP).
