#pragma once
#include <stdint.h>
/* Décode une image PNG (tous les types de couleur, 1 à 16 bits, entrelacée ou non).
 * Renvoie des pixels ARGB, alpha compris (à libérer avec kfree), ou NULL. */
uint32_t *png_decode(const uint8_t *data, int len, int *w, int *h);
