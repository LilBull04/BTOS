/* BTOS — opérations sur les fichiers, partagées avec la visionneuse. */
#pragma once
#include "vfs.h"

bool est_image(const char *nom);
int  icone_fichier(const vfs_file_t *f);
void nom_libre(const char *dossier, const char *nom, char *out, int max);
bool copier_vers(const char *source, const char *destination);
void jeter(const char *chemin);                  /* vers la corbeille (définitif si déjà dedans) */
