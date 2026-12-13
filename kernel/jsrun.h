#pragma once
#include "js.h"
/* comme js_run, mais sur une pile dédiée (à utiliser dans le noyau) */
bool kjs_run(js_t *j, const char *src, int len, char *res, int rmax, char *err, int emax);
void kjs_sur_pile(void (*f)(void *), void *arg);
