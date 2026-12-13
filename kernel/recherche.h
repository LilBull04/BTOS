/* résultats de Bing en page légère ; NULL si rien n'a été reconnu. À libérer avec kfree. */
#pragma once
char *recherche_bing(const char *html, int len, const char *chemin, int *outlen);
