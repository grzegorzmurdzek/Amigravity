#ifndef MCBAR_H
#define MCBAR_H

/*
 * Amigravity screen bar plugins (*.mcbar), API 1.
 *
 * A plugin is an ordinary Amiga shared library. Amigravity loads every
 * *.mcbar file found in PROGDIR:Plugins/, ordered by file name. To write one,
 * implement the functions below and link with sdk/mcbar_entry.S and
 * sdk/mcbar_lib.c, which provide the library boilerplate.
 *
 * All calls arrive on Amigravity's own task. Do not Wait() or block in
 * them, and remember there is no memory protection: a bug here takes the
 * host down.
 */

#include <exec/types.h>
#include <graphics/rastport.h>
#include <intuition/screens.h>

#define MCBAR_API_VERSION 1

/* Library vector offsets (negated), after Open/Close/Expunge/Reserved. */
#define MCBAR_LVO_QUERY    30  /* D0 = API version */
#define MCBAR_LVO_CREATE   36  /* A0 = info                    -> D0 = instance */
#define MCBAR_LVO_DISPOSE  42  /* A0 = instance */
#define MCBAR_LVO_WIDTH    48  /* A0 = instance, A1 = rastport -> D0 = pixels */
#define MCBAR_LVO_RENDER   54  /* A0 = instance, A1 = rastport, D0 = left edge */
#define MCBAR_LVO_TICK     60  /* A0 = instance                -> D0 != 0: redraw */
#define MCBAR_LVO_CLICK    66  /* A0 = instance, D0 = x in slot -> D0 != 0: redraw */

struct McBarInfo {
    UWORD struct_size;        /* sizeof(struct McBarInfo) of the host */
    UWORD api_version;
    struct Screen *screen;
    struct DrawInfo *dri;     /* may be NULL */
    UWORD height;             /* paint rows 0 .. height-1 only */
    UWORD pen_bg, pen_fg;     /* screen title bar colors */
    UWORD pen_shine, pen_shadow, pen_fill;
};

/* ---- implemented by each plugin ---------------------------------------- */

extern const char mcbar_name[];  /* must equal the file name, e.g. "clock.mcbar" */
extern const char mcbar_id[];    /* e.g. "clock.mcbar 1.0 (17.12.2026)\r\n" */

/* Called once when the library is loaded / expunged. Return 0 to refuse. */
ULONG mcbar_lib_init(void);
void  mcbar_lib_exit(void);

/* Return an instance handle, 0 on failure. info is valid only during the call. */
ULONG mcbar_create(const struct McBarInfo *info);
void  mcbar_dispose(ULONG inst);
/* Asked once after create; the width stays fixed for the instance's life. */
ULONG mcbar_width(ULONG inst, struct RastPort *rp);
/* The slot background is already cleared and the screen font selected. */
void  mcbar_render(ULONG inst, struct RastPort *rp, LONG left);
ULONG mcbar_tick(ULONG inst);             /* about once a second */
ULONG mcbar_click(ULONG inst, LONG x);    /* left mouse button */

#endif
