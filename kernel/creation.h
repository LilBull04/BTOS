/* BTOS — sons simples et démarrage de l'horloge. */
#pragma once

void son_notes(const int *frequences, int ms_par_note);   /* liste terminée par 0 */
void horloge_demarrer(void);                              /* à appeler une fois au démarrage */
