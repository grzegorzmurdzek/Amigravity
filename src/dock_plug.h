#ifndef MC_DOCK_PLUG_H
#define MC_DOCK_PLUG_H

/* The *.mcdock plugins a Dock has loaded (see sdk/mcdock.h). */

#include <exec/types.h>
#include <intuition/screens.h>
#include "icon_cache.h"
#include "../sdk/mcdock.h"

#define MC_MAX_DOCK_PLUGINS 16
#define MC_PLUG_PENS (16 + 125)   /* greys, and five steps of red, green and blue */

typedef struct McDockPlug {
    char path[160];          /* as the Dock item names it */
    struct Library *lib;     /* NULL: it could not be loaded, or the built-in Ops */
    BOOL builtin_ops;        /* the Dock's own Ops icon, drawn like a plugin's */
    BOOL selected;           /* its picture for "Ops is open" */
    BOOL drawn_selected;     /* which of the two rgba holds */
    ULONG inst;
    UWORD api;
    ULONG ink;               /* the colour of writing on this Dock, 0xFFRRGGBB */
    /* API 2: the moving picture. under: the Dock behind the icon, without it, so that
     * only the icon has to be drawn again. */
    UWORD wait_ms;           /* to the next call, 0: asleep */
    UWORD since_ms;
    BOOL dirty;              /* wants to be drawn */
    BOOL live_flat;          /* drawn as a plain opaque bitmap */
    BOOL live_ok;            /* under and the position are right */
    WORD live_x, live_y;     /* in the Dock window */
    UWORD live_sz;
    UBYTE *under;            /* two pictures of live_cap pixels: behind, and the result */
    ULONG under_cap;
    UBYTE *rgba, *rgba_small;
    ULONG pictures;          /* how many were drawn: another one looks different */
    BOOL drawn, drawn_small; /* the two pictures are as the plugin looks now */
    BOOL pens_ok;            /* so are bm and bm_small, on a screen with a palette */
    struct McDockPlugs *owner;
    UWORD size;
    struct BitMap *bm, *bm_small;  /* for icons that are not blended */
} McDockPlug;

typedef struct McDockPlugs {
    McDockPlug slot[MC_MAX_DOCK_PLUGINS];
    int count;
    LONG last_sec;
    ULONG ink;
    /* The colours the pictures use on a screen with a palette: shared pens, plus 1. */
    UWORD pen[MC_PLUG_PENS];
} McDockPlugs;

BOOL dplug_is_plugin(const char *path);
/* FALSE for our own plugins that never open a program when clicked. */
BOOL dplug_opens_program(const char *path);
/* Loads the plugin the first time; NULL if there is no such plugin. */
McDockPlug *dplug_get(McDockPlugs *t, const char *path);
/* The icon as it looks now, in the form the Dock draws icons from. */
void dplug_icon(McDockPlug *p, UWORD size, BOOL flat, struct Screen *scr, ULONG bg_pen,
                McCachedIcon *out);
ULONG dplug_click(McDockPlug *p);
void dplug_text(McDockPlug *p, char *buf, ULONG size);
/* API 2. The menu's entries; count stays 0 without any. */
void dplug_menu(McDockPlug *p, struct McDockMenu *menu);
void dplug_pick(McDockPlug *p, ULONG entry);
/* API 3. The colour for plugins that write straight on the Dock. */
void dplug_set_ink(McDockPlugs *t, ULONG argb);
/* Whether it takes dropped icons, and the drop itself. */
BOOL dplug_takes(McDockPlug *p);
BOOL dplug_is_trash(McDockPlug *p);     /* icons of the Dock dragged to it leave the Dock */
/* Lets go of a plugin the Dock shows no more. */
void dplug_unload(McDockPlugs *t, int i);
void dplug_drop(McDockPlug *p, const struct WBArg *args, LONG count);
/* What the plugin would like opened now; FALSE: nothing (more). */
BOOL dplug_open(McDockPlug *p, char *buf, ULONG size);
/* TRUE while some plugin wants to be asked for its next picture. */
/* How long until one of them wants its next call, in ms. */
ULONG dplug_next_ms(const McDockPlugs *t);
BOOL dplug_awake(const McDockPlugs *t);
/* Asks those whose time has come; marks the ones to draw as dirty. win_x, win_y: the
 * Dock window on the screen. */
void dplug_live(McDockPlugs *t, ULONG ms, struct McDockFrame *f, WORD win_x, WORD win_y);
/* Draws the picture again and returns it, size live_sz. */
const UBYTE *dplug_redraw(McDockPlug *p);
/* TRUE once in a while, when a plugin wants to be drawn again. */
BOOL dplug_tick(McDockPlugs *t);
/* Before the screen goes. */
void dplug_free_pens(McDockPlugs *t, struct ColorMap *cm);
void dplug_free(McDockPlugs *t);
void dplug_free_icon(McDockPlug *p);

#endif
