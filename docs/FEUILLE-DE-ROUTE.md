# Feuille de route PrismeOS

Indiquez votre prénom dans la colonne « Qui » quand vous prenez une tâche.

## v0.1 « Aube » — fait
- [x] Démarrage, interruptions, clavier, souris, horloge
- [x] Moteur graphique et bureau « verre »
- [x] Terminal, Fichiers, Bloc-notes, À propos
- [x] Chargeur .exe (PE32) + 21 fonctions Win32 (console, mémoire, temps, MessageBoxA)

## v0.2 — fondations
| Tâche | Qui | Notes |
|---|---|---|
| Pagination (mémoire virtuelle) | | prérequis pour isoler les programmes |
| Multitâche (plusieurs programmes en même temps) | | ordonnanceur + changement de contexte |
| Anneau 3 pour les .exe + appels système | | un .exe qui plante ne doit plus faire planter l'OS |
| Pilote disque (ATA/AHCI) + système de fichiers FAT32 | | sauvegarde réelle des fichiers, lecture de clés USB |
| Démarrage UEFI (PCs récents) | | aujourd'hui : BIOS/Legacy uniquement |

## v0.3 — vrais programmes Windows
| Tâche | Qui | Notes |
|---|---|---|
| user32 : `RegisterClass`, `CreateWindowEx`, boucle de messages | | permettra les vraies fenêtres Windows |
| gdi32 : dessin de base (`BeginPaint`, `TextOut`, `FillRect`…) | | branché sur gfx.c |
| msvcrt : `printf`, `malloc`, `fopen`… | | la plupart des .exe en ont besoin |
| Fichiers Win32 : `CreateFileA`, `ReadFile`… | | dépend du pilote disque |
| Chargement de DLL (`LoadLibrary`, `GetProcAddress`) | | |
| PE32+ (programmes 64 bits) | | nécessite le passage du noyau en 64 bits |

## Plus tard
- Réseau (carte e1000 de QEMU, TCP/IP)
- Son
- Fonds d'écran et thèmes, paramètres
- Navigateur web minimal
