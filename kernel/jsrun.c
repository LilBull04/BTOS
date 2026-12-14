/* BTOS — exécution du moteur JavaScript dans le noyau :
 * le moteur est récursif, il tourne donc sur sa propre pile de 4 Mo. */
#include "kernel.h"
#include "js.h"
#include "jsrun.h"

extern void call_on_stack(void (*fn)(void *), void *arg, void *stack_top);

#define JS_STACK (4u << 20)
static uint8_t *stack;
static bool busy;

typedef struct { js_t *j; const char *src; int len; char *res; int rmax; char *err; int emax; bool ok; } run_t;

static void runner(void *p) {
    run_t *r = p;
    r->ok = js_run(r->j, r->src, r->len, r->res, r->rmax, r->err, r->emax);
}

bool kjs_run(js_t *j, const char *src, int len, char *res, int rmax, char *err, int emax) {
    if (busy) { snprintf(err, emax, "un autre script JavaScript est déjà en cours"); return false; }
    if (!stack) stack = kmalloc(JS_STACK);
    if (!stack) { snprintf(err, emax, "mémoire insuffisante pour JavaScript"); return false; }
    run_t r = { j, src, len, res, rmax, err, emax, false };
    busy = true;
    call_on_stack(runner, &r, stack + JS_STACK);
    busy = false;
    return r.ok;
}

/* pour les autres fonctions du moteur qui exécutent des scripts (chargement du DOM, clics...) */
void kjs_sur_pile(void (*f)(void *), void *arg) {
    if (!stack) stack = kmalloc(JS_STACK);
    if (busy || !stack) { f(arg); return; }
    busy = true;
    call_on_stack(f, arg, stack + JS_STACK);
    busy = false;
}
