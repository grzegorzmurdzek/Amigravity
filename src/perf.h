#ifndef PERF_H
#define PERF_H

#include <exec/types.h>
#include "config.h"

struct Device;

enum {
    PERF_MENU,          /* a pop-up menu, from the click to the last pixel */
    PERF_MENU_GLASS,    /* of that: what shows through the menu */
    PERF_DOCK,          /* the whole Dock drawn off screen */
    PERF_ITEMS,         /* only the icons in it that changed */
    PERF_CHANGE,        /* the Dock brought to a new set of icons or a new backdrop */
    PERF_STEP,          /* one step of that */
    PERF_THUMB,         /* the picture of a window */
    PERF_TICK,          /* everything done on a timer tick */
    PERF_COUNT
};

void perf_init(struct Device *timer, const McConfig *cfg);
void perf_exit(void);
ULONG perf_now(void);                   /* for perf_ms() and perf_end() */
ULONG perf_ms(ULONG since);
ULONG perf_end(int what, ULONG since);  /* notes the time and returns it in ms */
void perf_times(char *out, ULONG size); /* adds a line for each kind of time */
void perf_tick(void);                   /* writes the times now and then, if asked to */

/* TRUE: leave out what is only nice to look at. Asked for in the Preferences, or
 * this Amiga turned out to need too long for the Dock. */
BOOL perf_quick(void);
BOOL perf_quick_thumbs(void);

#endif
