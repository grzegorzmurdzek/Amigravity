#ifndef MCDOCK_H
#define MCDOCK_H

/*
 * Amigravity Dock plugins (*.mcdock), API 1: live, clickable Dock icons.
 *
 * A plugin is an ordinary Amiga shared library. It lives in PROGDIR:Plugins/
 * and is added to a Dock with "Dodaj wtyczke..." (or dropped on it). To write
 * one, implement the functions below and link with sdk/mcdock_entry.S,
 * sdk/mcdock_lib.c and sdk/mcdock_draw.c; see plugins/dock/ for examples.
 *
 * The icon is a buffer of pixels, so a plugin needs no graphics library: draw
 * with the md_*() helpers or write the bytes yourself.
 *
 * All calls arrive on Amigravity's own task. Do not Wait() or block in them,
 * and remember there is no memory protection: a bug here takes the host down.
 */

#include <exec/types.h>

#define MCDOCK_API_VERSION 1

/* Library vector offsets (negated), after Open/Close/Expunge/Reserved. */
#define MCDOCK_LVO_QUERY    30  /* D0 = API version */
#define MCDOCK_LVO_CREATE   36  /*                              -> D0 = instance */
#define MCDOCK_LVO_DISPOSE  42  /* A0 = instance */
#define MCDOCK_LVO_DRAW     48  /* A0 = instance, A1 = canvas */
#define MCDOCK_LVO_TICK     54  /* A0 = instance                -> D0 != 0: redraw */
#define MCDOCK_LVO_CLICK    60  /* A0 = instance                -> D0 = MCDOCK_CLICK_* */
#define MCDOCK_LVO_TEXT     66  /* A0 = instance, A1 = buffer, D0 = its size */

/* What a left click asks Amigravity to do. */
#define MCDOCK_CLICK_NONE    0
#define MCDOCK_CLICK_REDRAW  1  /* draw the icon again */
#define MCDOCK_CLICK_OPEN    2  /* open the program the user attached to the icon */
#define MCDOCK_CLICK_OPS     3  /* show or hide the window overview */

struct McDockCanvas {
    UBYTE *rgba;   /* size*size pixels, bytes R G B A, premultiplied; all zero */
    UWORD size;    /* the Dock's icon size, about 18..64 */
};

/* ---- implemented by each plugin ---------------------------------------- */

extern const char mcdock_name[];  /* must equal the file name, e.g. "Zegar.mcdock" */
extern const char mcdock_id[];    /* e.g. "Zegar.mcdock 1.0 (19.12.2026)\r\n" */

/* Called once when the library is loaded / expunged. Return 0 to refuse. */
ULONG mcdock_lib_init(void);
void  mcdock_lib_exit(void);

ULONG mcdock_create(void);                          /* an instance, 0 on failure */
void  mcdock_dispose(ULONG inst);
void  mcdock_draw(ULONG inst, struct McDockCanvas *canvas);
ULONG mcdock_tick(ULONG inst);                      /* about once a second */
ULONG mcdock_click(ULONG inst);
void  mcdock_text(ULONG inst, char *buf, ULONG size);  /* for the hover bubble */

/* ---- drawing (mcdock_draw.c) ------------------------------------------- */

/* Coordinates are in 1/256 of the icon, whatever its size; colours are
 * 0xAARRGGBB. Shapes are smoothed and painted over what is there. */
void md_round_rect(struct McDockCanvas *c, LONG x0, LONG y0, LONG x1, LONG y1,
                   LONG r, ULONG argb);
void md_circle(struct McDockCanvas *c, LONG cx, LONG cy, LONG r, ULONG argb);
void md_line(struct McDockCanvas *c, LONG x0, LONG y0, LONG x1, LONG y1,
             LONG width, ULONG argb);
/* Centred on cx, cy; 0-9, A-Z, ':', '-', '.' and space. */
void md_text(struct McDockCanvas *c, LONG cx, LONG cy, LONG height, const char *text,
             ULONG argb);

#endif
