/* BTOS — expressions régulières à la manière de JavaScript, écrites de zéro.
 * Gère : \p{L}, (?<nom>), (?<=), (?<!), . [..] [^..] \d \w \s \b, ^ $, ( ) (?: ) (?= ) (?! ), |, * + ? {n,m} (et leurs formes paresseuses),
 * les renvois \1, les options i et m. Pas de récursion profonde : les retours en arrière ont leur propre pile,
 * et le nombre d'essais est borné, pour qu'un motif pathologique ne fige jamais la machine. */
#pragma once
#ifdef JS_TEST                              /* essais sur PC */
#include <stdint.h>
#include <stdbool.h>
#include <string.h>
#else
#include "kernel.h"
#endif

#define RE_GROUPES 10                       /* le motif entier compte pour le premier */
enum { RE_I = 1, RE_M = 2, RE_S = 4 };

typedef struct regex regex_t;

/* motif compilé (gardé en mémoire tampon par le module) ; 0 si le motif n'est pas compris */
const regex_t *re_compiler(const char *motif, int len, int options);
/* cherche à partir de l'octet `depuis` (`colle` : seulement là) ; caps[2*g] et caps[2*g+1] en octets, -1 si absent */
bool re_chercher(const regex_t *r, const char *s, int n, int depuis, bool colle, int *caps);
int  re_groupes(const regex_t *r);           /* nombre de parenthèses capturantes, motif entier compris */
bool re_nom(const regex_t *r, int g, const char **nom, int *len);   /* nom du groupe (?<nom>...), s'il en a un */
