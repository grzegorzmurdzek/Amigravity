#ifndef SYSINFO_H
#define SYSINFO_H

#include <exec/types.h>
#include "config.h"

#define SYSINFO_MAX 2400

/* This Amiga, its libraries, the settings and the times. One buffer for all calls. */
const char *sysinfo_text(const McConfig *cfg);
/* To the clipboard, as text. */
BOOL sysinfo_copy(const char *text);

#endif
