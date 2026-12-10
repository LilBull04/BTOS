#pragma once
#include <stdint.h>
typedef struct { uint32_t off; uint8_t w, adv; int8_t x0; } glyph_t;
typedef struct { int height, ascent; const glyph_t *glyphs; const unsigned char *data; } font_t;
