#pragma once
#include "wm.h"
/* Lance un .exe Windows. `out` = terminal qui sert de console (NULL : en créer un si besoin). */
int  pe_run(const char *path, window_t *out);
bool pe_running(void);
int  pe_export_count(void);
