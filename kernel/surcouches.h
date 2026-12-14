/* BTOS — tout ce qui s'affiche par-dessus le bureau : menu principal, recherche, menu du clic
 * droit, changement de fenêtre (Alt+Tab), calendrier et notifications. */
#pragma once
#include "gfx.h"
struct window;

void sur_dessiner(surface_t *s);
bool sur_clic(int x, int y);                  /* vrai si le clic est pris */
void sur_droit(int x, int y);                 /* clic droit sur le bureau */
void sur_droit_fichier(int x, int y, const char *chemin);   /* clic droit sur un fichier du bureau */
void sur_droit_dock(int x, int y, int rang, bool epingle, const char *cible, struct window *fenetre);
bool sur_touche(int k);                       /* vrai si la touche est prise */
bool sur_survol(int x, int y);                /* vrai s'il faut redessiner */
void sur_menu_basculer(void);
void sur_calendrier_basculer(rect_t ancre);
bool sur_ouverte(void);                       /* quelque chose recouvre le bureau */
void sur_fermer(void);
