#ifndef MC_DOCK_PLUG_H
#define MC_DOCK_PLUG_H

/* The *.mcdock plugins a Dock has loaded (see sdk/mcdock.h). */

#include <exec/types.h>
#include <intuition/screens.h>
#include "icon_cache.h"

#define MC_MAX_DOCK_PLUGINS 8

typedef struct McDockPlug {
    char path[160];          /* as the Dock item names it */
    struct Library *lib;     /* NULL: it could not be loaded, or the built-in Ops */
    BOOL builtin_ops;        /* the Dock's own Ops icon, drawn like a plugin's */
    BOOL selected;           /* its picture for "Ops is open" */
    ULONG inst;
    UBYTE *rgba, *rgba_small;
    UWORD size;
    struct BitMap *bm, *bm_small;  /* for icons that are not blended */
} McDockPlug;

typedef struct McDockPlugs {
    McDockPlug slot[MC_MAX_DOCK_PLUGINS];
    int count;
    LONG last_sec;
} McDockPlugs;

BOOL dplug_is_plugin(const char *path);
/* Loads the plugin the first time; NULL if there is no such plugin. */
McDockPlug *dplug_get(McDockPlugs *t, const char *path);
/* The icon as it looks now, in the form the Dock draws icons from. */
void dplug_icon(McDockPlug *p, UWORD size, BOOL flat, struct Screen *scr, ULONG bg_pen,
                McCachedIcon *out);
ULONG dplug_click(McDockPlug *p);
void dplug_text(McDockPlug *p, char *buf, ULONG size);
/* TRUE once in a while, when a plugin wants to be drawn again. */
BOOL dplug_tick(McDockPlugs *t);
void dplug_free(McDockPlugs *t);
void dplug_free_icon(McDockPlug *p);

#endif
