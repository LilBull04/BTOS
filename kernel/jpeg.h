#pragma once
#include <stdint.h>
#include <stdbool.h>
/* Décode un JPEG baseline. Renvoie un tableau de pixels ARGB (à libérer avec kfree) ou NULL. */
uint32_t *jpeg_decode(const uint8_t *data, int len, int *w, int *h);
