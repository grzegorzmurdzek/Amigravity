#ifndef MCDOCK_H
#define MCDOCK_H

/*
 * Amigravity Dock plugins (*.mcdock), API 1 and 2: live, clickable Dock icons.
 * API 2 (Amigravity 1.3) adds pictures that move and entries in the icon's menu:
 * link with sdk/mcdock_entry.S assembled with -DMCDOCK_API=2 and write the three
 * functions marked "API 2" as well. API 1 plugins work as before.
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

#define MCDOCK_API_VERSION 2   /* the newest one; the Dock takes 1 as well */

/* Library vector offsets (negated), after Open/Close/Expunge/Reserved. */
#define MCDOCK_LVO_QUERY    30  /* D0 = API version */
#define MCDOCK_LVO_CREATE   36  /*                              -> D0 = instance */
#define MCDOCK_LVO_DISPOSE  42  /* A0 = instance */
#define MCDOCK_LVO_DRAW     48  /* A0 = instance, A1 = canvas */
#define MCDOCK_LVO_TICK     54  /* A0 = instance                -> D0 != 0: redraw */
#define MCDOCK_LVO_CLICK    60  /* A0 = instance                -> D0 = MCDOCK_CLICK_* */
#define MCDOCK_LVO_TEXT     66  /* A0 = instance, A1 = buffer, D0 = its size */

/* API 2 only */
#define MCDOCK_LVO_LIVE     72  /* A0 = instance, A1 = frame    -> D0 = MCDOCK_LIVE_* + ms */
#define MCDOCK_LVO_MENU     78  /* A0 = instance, A1 = menu */
#define MCDOCK_LVO_PICK     84  /* A0 = instance, D0 = entry */

/* What a left click asks Amigravity to do. */
#define MCDOCK_CLICK_NONE    0
#define MCDOCK_CLICK_REDRAW  1  /* draw the icon again */
#define MCDOCK_CLICK_OPEN    2  /* open the program the user attached to the icon */
#define MCDOCK_CLICK_OPS     3  /* show or hide the window overview */

/* Name for a process a plugin starts for its window: the Dock then counts the window as
 * its own and puts no icon for it. (Amigravity 1.3.1 and later) */
#define MCDOCK_PROCESS_NAME  "Amigravity plugin"

struct McDockCanvas {
    UBYTE *rgba;   /* size*size pixels, bytes R G B A, premultiplied; all zero */
    UWORD size;    /* the Dock's icon size, about 18..64 */
};

/* API 2: what the Dock tells a plugin each time it asks for the next picture. */
struct Screen;
struct RastPort;
struct McDockFrame {
    struct Screen *screen;   /* the Dock's screen; NULL while the Dock is hidden */
    BOOL  in_front;          /* it is the front screen: the mouse position counts */
    WORD  mouse_x, mouse_y;  /* on that screen */
    WORD  icon_x, icon_y;    /* where the icon is on it */
    UWORD icon_size;         /* 0: the icon is not to be seen */
    UWORD ms;                /* since the last call, roughly */
    /* Pixels of the screen as bytes R G B. The rectangle must lie on the screen.
     * Arguments on the stack, as GCC does it. FALSE if they cannot be read. */
    ULONG (*read_rgb)(struct Screen *scr, UBYTE *rgb, LONG x, LONG y, LONG w, LONG h);
    /* The same the other way, into a window the plugin has opened. */
    void (*write_rgb)(struct RastPort *rp, const UBYTE *rgb, LONG x, LONG y, LONG w, LONG h);
};

/* mcdock_live() returns the time to the next call, at most 0xFFFF ms, plus this flag
 * when the icon is to be drawn again. A time of 0 lets the plugin sleep until it is
 * clicked or an entry of its menu is chosen; asleep it costs nothing. */
#define MCDOCK_LIVE_REDRAW 0x10000UL

#define MCDOCK_MENU_MAX 8
struct McDockMenu {
    UWORD count;
    struct {
        char  label[40];
        BOOL  check;         /* shown with a tick box... */
        BOOL  checked;       /* ...that is ticked */
    } item[MCDOCK_MENU_MAX];
};

/* ---- implemented by each plugin ---------------------------------------- */

extern const char mcdock_name[];  /* must equal the file name, e.g. "Clock.mcdock" */
extern const char mcdock_id[];    /* e.g. "Clock.mcdock 1.0 (19.12.2026)\r\n" */

/* Called once when the library is loaded / expunged. Return 0 to refuse. */
ULONG mcdock_lib_init(void);
void  mcdock_lib_exit(void);

ULONG mcdock_create(void);                          /* an instance, 0 on failure */
void  mcdock_dispose(ULONG inst);
void  mcdock_draw(ULONG inst, struct McDockCanvas *canvas);
ULONG mcdock_tick(ULONG inst);                      /* about once a second */
ULONG mcdock_click(ULONG inst);
void  mcdock_text(ULONG inst, char *buf, ULONG size);  /* for the hover bubble */

/* API 2: */
ULONG mcdock_live(ULONG inst, struct McDockFrame *frame);
void  mcdock_menu(ULONG inst, struct McDockMenu *menu);   /* fill it in; it comes cleared */
void  mcdock_pick(ULONG inst, ULONG entry);

/* TRUE when the user's first language is Polish (mcdock_lib.c). */
BOOL  mcdock_polish(void);
void *memset(void *d, int c, unsigned long n);
void *memcpy(void *d, const void *s, unsigned long n);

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
