#ifndef MC_SCREENBAR_H
#define MC_SCREENBAR_H

#include <exec/types.h>
#include <intuition/intuition.h>
#include "config.h"
#include "popup_menu.h"

#define MC_MAX_BAR_PLUGINS 6
#define MC_SYSBTN_W 40
#define MC_SYSBTN_H 28

typedef struct McBarSlot {
    struct Library *lib;   /* loaded *.mcbar */
    ULONG inst;            /* 0 while the bar is closed */
    WORD x;
    WORD w;                /* 0 = not shown */
    char name[32];
} McBarSlot;

typedef struct McScreenBar {
    BOOL is_open;
    struct Screen *scr;
    struct Window *win;
    struct DrawInfo *dri;
    McConfig *cfg;

    UBYTE last_icons;
    UWORD last_offset;
    BOOL last_plain;
    char last_image[3][128];
    UBYTE pictures;        /* MC_BAR_#? with a picture of the user's */
    int hover_btn;

    UWORD pen_bar_bg;
    UWORD pen_bar_fg;
    UWORD pen_shine;
    UWORD pen_shadow;
    UWORD pen_fill;
    LONG pen_accent;
    BOOL accent_alloc;

    /* The screen's own depth gadget without its symbol, as RGB: the look of the
     * buttons where gadgets are drawn as closed buttons (VisualPrefs). */
    UWORD pen_trim;
    WORD sys_w;            /* 0 = classic icons */
    WORD sys_h;
    WORD sys_y;
    UBYTE sys_rgb[MC_SYSBTN_W * MC_SYSBTN_H * 3];

    McPopupMenu popup;

    McBarSlot plug[MC_MAX_BAR_PLUGINS];
    int plug_count;
    BOOL plug_loaded;
    char last_hide[96];    /* cfg->screenbar_hide the plugins were loaded with */
    WORD plug_total;       /* width of all plugin slots */
    LONG plug_last_sec;
} McScreenBar;

typedef struct McScreenBarActions {
    BOOL open_mc;
    BYTE force_mode; /* -1 = use cfg->mode, 0 = Expose, 1 = Overview */
    BOOL toggle_dock;
    BOOL open_prefs;
    BOOL about;
    BOOL quit_app;
    BOOL toggle_bar;     /* hide the screen bar icons */
    BYTE toggle_plugin;  /* -1 = none */
} McScreenBarActions;

void screenbar_init(McScreenBar *sb, McConfig *cfg);
void screenbar_shutdown(McScreenBar *sb);
/* A right click caught over the inactive bar. */
void screenbar_handle_rmb(McScreenBar *sb);
/* Shows or hides one plugin, by editing cfg->screenbar_hide. */
void screenbar_toggle_plugin(McScreenBar *sb, int idx);

BOOL screenbar_open(McScreenBar *sb);
void screenbar_close(McScreenBar *sb);
void screenbar_reapply(McScreenBar *sb);
void screenbar_tick(McScreenBar *sb, struct Window *ov_win, struct Window *prefs_win);

void screenbar_handle_events(McScreenBar *sb, McScreenBarActions *out_act);
void screenbar_handle_popup_events(McScreenBar *sb, McScreenBarActions *out_act);

#endif
