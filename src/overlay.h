#ifndef MC_OVERLAY_H
#define MC_OVERLAY_H

#include <exec/types.h>
#include <exec/ports.h>
#include <intuition/intuition.h>
#include "config.h"
#include "win_mgr.h"

typedef struct McOverlay {
    BOOL is_open;
    struct Screen *scr;
    struct Window *win;
    struct DrawInfo *dri;
    McConfig *cfg;
    struct MsgPort *reply_port;

    BOOL front_screen_only;
    char filter[48];
    int filter_len;

    McWindowList all_wins;
    int filtered_idx[MC_MAX_WINDOWS];
    int filtered_count;
    int selected;
    int scroll_row;
    BOOL thumbs_due;           /* take pictures of new windows on the next tick */
    ULONG list_sig;            /* what the window list looked like when drawn */

    /* Remembered window geometry */
    BOOL has_geom;
    WORD win_x, win_y, win_w, win_h;

    /* Temporary bitmap for scaling thumbnails to card size */
    struct BitMap *scale_tmp_bm;
    UWORD scale_tmp_w, scale_tmp_h, scale_tmp_depth;
    struct BitMap *scale_tmp_friend;

    /* Native AmigaOS DrawInfo pens */
    UWORD pen_bg;
    UWORD pen_shine;
    UWORD pen_shadow;
    UWORD pen_text;
    UWORD pen_fill;
    UWORD pen_filltext;
    UWORD pen_hilight;

    /* Optional subtle well & active dot pens */
    LONG pen_well;
    LONG pen_active;
    LONG pen_input_bg;
    LONG pen_placeholder;
    BOOL well_allocated;
    BOOL active_allocated;
    BOOL input_bg_allocated;
    BOOL placeholder_allocated;
} McOverlay;

void overlay_init(McOverlay *ov, McConfig *cfg, struct MsgPort *reply_port);
void overlay_shutdown(McOverlay *ov);

BOOL overlay_open(McOverlay *ov);
void overlay_close(McOverlay *ov);
/* Once a second while open: redraws if the windows changed. */
void overlay_tick(McOverlay *ov);

/* Returns FALSE if overlay closed itself */
BOOL overlay_handle_events(McOverlay *ov, BOOL *out_dock_changed);

#endif
