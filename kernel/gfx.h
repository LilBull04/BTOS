/* BTOS — moteur graphique 2D (couleurs ARGB 32 bits) */
#pragma once
#include "kernel.h"
#include "font.h"

typedef struct { int x, y, w, h; } rect_t;
typedef struct { int w, h; uint32_t *px; rect_t clip; int nuit; /* apparence sombre pour une application claire */ } surface_t;

#define RGB(r, g, b)     (0xFF000000u | ((r) << 16) | ((g) << 8) | (b))
#define RGBA(r, g, b, a) (((uint32_t)(a) << 24) | ((r) << 16) | ((g) << 8) | (b))

extern surface_t screen;          /* tampon de composition (hors écran) */
extern const font_t *font_ui, *font_bold, *font_mono, *font_big, *font_h2;

void gfx_init(multiboot_info_t *mb);
void gfx_present(void);           /* copie le tampon vers l'écran réel */
void gfx_present_rect(int x, int y, int w, int h);
void gfx_present_zone(rect_t r);  /* gfx_present limité à une zone */
void gfx_limiter(rect_t r);       /* ne plus dessiner à l'écran en dehors de cette zone */
void gfx_liberer(void);
void gfx_fb_plot(int x, int y, uint32_t c);
/* changement de résolution (carte « BGA » de QEMU / Bochs / VirtualBox) ; faux si impossible */
bool gfx_can_set_mode(void);
bool gfx_set_mode(int w, int h);

surface_t *surface_new(int w, int h);
void surface_free(surface_t *s);
void set_clip(surface_t *s, rect_t r);
void reset_clip(surface_t *s);

uint32_t blend(uint32_t dst, uint32_t src, int a);
void fill_rect(surface_t *s, int x, int y, int w, int h, uint32_t c);           /* respecte l'alpha de c */
void fill_round(surface_t *s, int x, int y, int w, int h, int r, uint32_t c);
void fill_round_grad(surface_t *s, int x, int y, int w, int h, int r, uint32_t top, uint32_t bot);
void stroke_round(surface_t *s, int x, int y, int w, int h, int r, uint32_t c);
void fill_circle(surface_t *s, int cx, int cy, int r, uint32_t c);
void gradient_v(surface_t *s, int x, int y, int w, int h, uint32_t top, uint32_t bot);
void draw_line(surface_t *s, int x0, int y0, int x1, int y1, uint32_t c);
void blit(surface_t *dst, surface_t *src, int dx, int dy);
/* copie une zone de src (même coordonnées) à travers un masque arrondi : base du « verre » */
void blit_round_from(surface_t *dst, surface_t *src, int x, int y, int w, int h, int r);
void shadow(surface_t *s, int x, int y, int w, int h, int r, int size, int strength);
void blur(surface_t *s, int radius, int passes);

int  text_width(const font_t *f, const char *str);
void draw_text(surface_t *s, const font_t *f, int x, int y, const char *str, uint32_t c);
void draw_text_center(surface_t *s, const font_t *f, rect_t r, const char *str, uint32_t c);
int  utf8_next(const char **p);   /* décode un caractère UTF-8 (ou Latin-1 brut) */
