/* Lit les données que youtube.com met dans ses pages (ytInitialData) et les traduit au format
 * « BTYT1 » que la vue YouTube de BTNav sait dessiner. Aucun script du site n'est exécuté. */
#pragma once
#include "kernel.h"

/* page HTML de recherche ou de vidéo -> texte BTYT1 (à libérer avec kfree), ou 0 si rien de lisible.
 * video : identifiant de la vidéo pour une page /watch, chaîne vide pour une liste. */
char *youtube_extraire(const char *html, int len, const char *recherche, const char *video, int *taille);
