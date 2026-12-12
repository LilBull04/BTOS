/* BTOS — calcul (partagé par la Calculatrice et la recherche système). */
#pragma once
#include "kernel.h"

bool calculer(const char *expression, char *resultat, int max);   /* faux si l'expression n'en est pas une */
