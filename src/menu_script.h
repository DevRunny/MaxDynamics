#ifndef MAXDYNAMICS_MENU_SCRIPT_H
#define MAXDYNAMICS_MENU_SCRIPT_H

#include "menu_settings.h"
#define MENU_SCRIPT_ROOM 12288

#ifdef __cplusplus
extern "C" {
#endif

/* Sizes exclude any trailing NUL. Pass NULL, 0 to measure. An exact fit is
   valid, extra room gets a NUL. In-place insertion is supported. Returns
   zero and leaves dest alone on unsupported input or insufficient space. */
unsigned menu_script_insert(const char* source, unsigned size, char* dest, unsigned capacity);

#ifdef __cplusplus
}
#endif
#endif
