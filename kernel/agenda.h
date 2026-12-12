/* BTOS — événements de l'Agenda, affichés aussi sur le bureau. */
#pragma once
#include "kernel.h"

uint32_t agenda_jours(int an, int mois);                    /* bit 0 = le 1er du mois */
const char *agenda_premier(int an, int mois, int jour);     /* premier événement de ce jour, ou 0 */
