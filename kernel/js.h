/* BTOS — moteur JavaScript écrit de zéro (interpréteur d'arbre syntaxique).
 * Toute la mémoire d'une exécution vient d'une « arène » libérée d'un coup à la fin :
 * pas de ramasse-miettes, et aucune fuite possible vers le reste du noyau. */
#pragma once
#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>

typedef struct js js_t;

/* liens avec l'extérieur (console, page web) ; tous facultatifs */
typedef struct {
    void *ud;
    void (*print)(void *ud, const char *s, int len);             /* console.log */
    void (*write)(void *ud, const char *html, int len);          /* document.write */
    void (*alert)(void *ud, const char *msg);
    bool (*get_html)(void *ud, const char *id, char *out, int max);   /* élément par id */
    void (*set_html)(void *ud, const char *id, const char *html, bool text);
    const char *title;
    void (*set_title)(void *ud, const char *t);
    void (*patienter)(void *ud);          /* appelé de temps en temps pendant un long script */
    /* lecture d'une adresse (fetch, XMLHttpRequest) : corps à libérer avec kfree, ou NULL si refusée */
    char *(*requete)(void *ud, const char *url, int *len, int *status, char *type, int tmax);
} js_host_t;

js_t *js_new(size_t arena, const js_host_t *host);
void  js_free(js_t *j);
/* exécute un programme. Renvoie true si tout s'est bien passé ; sinon `err` contient le message.
 * Si `result` n'est pas NULL, il reçoit la valeur de la dernière expression (pour la console). */
bool  js_run(js_t *j, const char *src, int len, char *result, int rmax, char *err, int emax);
int   js_steps(js_t *j);
void  js_set_limit(js_t *j, int steps);     /* nombre maximal d'étapes par exécution */
size_t js_memoire(js_t *j);                 /* octets de l'arène utilisés */

/* DOM d'une page web (kernel/dom.js) : charger le HTML avant les scripts, puis récupérer la page modifiée */
bool  js_dom_charger(js_t *j, const char *html, int len, const char *url);
void  js_dom_script(js_t *j, int n);                        /* avant le n-ième <script> de la page */
void  js_dom_ecrit(js_t *j, const char *html, int len);     /* document.write du script courant */
char *js_dom_fin(js_t *j, int *len);                        /* à libérer avec kfree ; NULL si rien n'a changé */
/* la page reste vivante : les éléments cliquables portent data-btclic="n" dans le HTML rendu */
int   js_dom_cliquables(js_t *j);                           /* combien d'éléments réagissent au clic */
int   js_dom_clic(js_t *j, int n);                          /* 1 : action par défaut refusée ; 2 : page modifiée */
char *js_dom_html(js_t *j, int *len);                       /* la page telle qu'elle est maintenant */
void  js_dom_saisie(js_t *j, int n, const char *texte);     /* ce que l'utilisateur a tapé dans la case data-btchamp="n" */
const char *js_dom_adresse(js_t *j);                        /* nouvelle adresse demandée par un script, ou NULL */
