/* BTOS — images : capture d'écran, lecture et dessin. */
#pragma once
#include "gfx.h"

bool image_enregistrer(const surface_t *s, const char *nom);   /* BMP dans /Images, sans écraser */
uint32_t *image_charger(const char *chemin, int *w, int *h);        /* à libérer avec kfree, ou 0 */
void image_dessiner(surface_t *s, rect_t r, const uint32_t *px, int w, int h, bool remplir);
