/* BTOS — lecteur vidéo « BTV1 » (flux préparé par la passerelle YouTube du PC, voir tools/passerelle-youtube.py) */
#pragma once
#include "gfx.h"

typedef struct video video_t;

/* url = adresse http du flux (ex. http://10.0.2.2:8090/stream?v=ID&q=moyenne), duree_s = durée connue (0 sinon).
 * Ne bloque pas : la connexion et la lecture se font dans la boucle principale. Un seul lecteur à la fois :
 * ouvrir un lecteur ferme le précédent. */
video_t *video_open(const char *url, int duree_s);
void video_close(video_t *v);
/* dessine le lecteur dans le rectangle (x, y, w, h) de s (respecte la zone de découpe de s) */
void video_draw(video_t *v, surface_t *s, int x, int y, int w, int h);
/* clic à la position (x, y) relative au lecteur de taille w × h : pause/lecture, ou déplacement sur la barre */
void video_click(video_t *v, int x, int y, int w, int h);
