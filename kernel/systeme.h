/* BTOS — préférences du système (réglages enregistrés) et fonds d'écran. */
#pragma once
#include "gfx.h"

typedef struct {
    bool sombre;            /* apparence sombre dans tout le système */
    bool transparence;      /* effet de verre (le couper rend BTOS plus rapide) */
    bool loupe;             /* le dock grossit sous le pointeur */
    bool masquer;           /* le dock se cache tout seul */
    bool aimant;            /* les fenêtres s'alignent sur les bords */
    bool icones;            /* icônes sur le bureau */
    bool h24;               /* horloge sur 24 heures */
    bool nuit;              /* moins de bleu */
    bool widgets;           /* horloge, agenda et mémoire posés sur le bureau */
    int moteur;             /* recherche de BTNav : 0 DuckDuckGo, 1 FrogFind, 2 Wikipédia */
    int epingles;           /* applications gardées dans le dock (un bit par application) */
    bool auto_theme;        /* sombre de 19 h à 7 h */
    bool auto_nuit;         /* mode nuit de 21 h à 7 h */
    bool silence;           /* « Ne pas déranger » : les notifications vont seulement dans le calendrier */
    bool economiseur;       /* écran de veille animé après 3 minutes sans rien faire */
    bool plein_ecran;       /* agrandir une fenêtre lui donne tout l'écran */
    bool animations;        /* ouverture, fermeture, réduction, dock */
    int veille;             /* verrouillage après N minutes sans rien faire (0 : jamais) */
    bool azerty;
    int accent;             /* 0..NB_ACCENTS-1 */
    int fond;               /* 0..NB_FONDS-1 */
    int dock;               /* 0 petit, 1 moyen, 2 grand */
    int luminosite;         /* 30..100 % */
    int fuseau;             /* décalage en heures par rapport à UTC */
    char code[65];          /* empreinte SHA-256 (hexadécimale) du code de session, vide : aucun */
    char image[128];        /* image choisie comme fond (fond == NB_FONDS) */
} prefs_t;
extern prefs_t P;

#define NB_ACCENTS 6
extern const uint32_t ACCENTS[NB_ACCENTS];
extern const char *const NOMS_ACCENTS[NB_ACCENTS];
uint32_t accent(void);

/* couleurs du thème en cours */
typedef struct { uint32_t fond, panneau, carte, solide, texte, doux, ligne; } theme_t;
const theme_t *theme_ui(void);

bool code_bon(const char *saisi);             /* vrai aussi s'il n'y a pas de code */
void code_definir(const char *nouveau);       /* vide : retire le code */
void presse_copier(const char *t, int n);      /* presse-papiers commun à toutes les applications */
const char *presse_texte(void);

void prefs_reinitialiser(void);    /* réglages d'origine ; le code de session reste */
void prefs_lire(void);              /* au démarrage */
void prefs_enregistrer(void);       /* et applique (clavier, fuseau) */

#define VERSION "0.11 « Racines »"

#define NB_FONDS 10
extern const char *const NOMS_FONDS[NB_FONDS + 1];
void fond_dessiner(surface_t *s, int n);       /* n'importe quelle taille (aussi pour les vignettes) */
