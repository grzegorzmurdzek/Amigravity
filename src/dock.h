#ifndef MC_DOCK_H
#define MC_DOCK_H

#include <exec/types.h>
#include <exec/ports.h>
#include <intuition/intuition.h>
#include <graphics/rastport.h>
#include <utility/hooks.h>
#include <workbench/workbench.h>
#include "config.h"
#include "win_mgr.h"
#include "popup_menu.h"
#include "item.h"
#include "subdock.h"
#include "dock_plug.h"

#define MC_MAX_EXTRA_DOCKS 4   /* besides the main one */
#define MAX_DOCK_HITS 96
#define MC_MAX_PINNED 32
#define MC_MAX_SUBDOCKS 8
#define MC_FL_SCAN 64      /* entries read from a folder shown as a list */
#define MC_FL_VISIBLE 20   /* rows shown before "more" */
#define MC_MAX_BROKERS 32
#define MC_MAX_HOVER_CARDS 12   /* rows of the title list */
#define MC_MAX_THUMB_CARDS 5    /* thumbnails are wider */
/* Preview hover delays, in 100 ms ticks */
#define MC_TT_CLOSE_TICKS  8   /* cursor away before the preview closes */
#define MC_TT_SWITCH_TICKS 4   /* rest on another icon before switching */
#define MC_MAX_DOCK_ITEMS (MC_MAX_PINNED + MC_MAX_WINDOWS + 2)

typedef struct DockHit {
    WORD x0, y0, x1, y1;
    UBYTE kind;
    WORD index;
} DockHit;

typedef struct SubHit {
    WORD x0, y0, x1, y1;
    WORD sub_idx;
} SubHit;

typedef struct McPinnedApp {
    char path[160];
    char name[48];
    BOOL is_volume_or_drawer;
    BOOL is_mc_icon;
    BOOL is_subdock;
    UBYTE subdock_id;
    BOOL folder_list;   /* a drawer or volume listed in a popup, not opened in Workbench */
    BOOL is_plugin;     /* path names a *.mcdock */
    BOOL is_separator;  /* the user's line between two groups of icons */
    McItemExtra x;      /* the user's own settings for this item */
} McPinnedApp;

typedef struct McBackFillCache {
    struct Hook     hook; /* Must remain first field */
    struct BitMap  *bm;
    struct RastPort rp;
    UWORD           w;
    UWORD           h;
    volatile BOOL   ready;
} McBackFillCache;

typedef struct McDockBroker {
    char name[24];
    char title[40];
    struct Task *task;
    BOOL active;
    BOOL show_hide;
} McDockBroker;

#define MC_MAX_GROUP_RULES 32

/* A program whose windows are always, or never, shown as one Dock entry. */
typedef struct McGroupRule {
    char key[64];      /* the program, as build_group_key() names it */
    BOOL group;
} McGroupRule;

typedef struct McDockGroup {
    BOOL is_pinned;
    int pinned_idx;
    BOOL is_mc_icon;
    BOOL is_subdock;
    BOOL is_separator;
    UBYTE subdock_id;
    int rep_idx;
    UBYTE win_indices[MC_MAX_WINDOWS];
    int count;
    BOOL is_active;
    BOOL is_commodity;
    BOOL cx_running;
    BOOL cx_active;
    BOOL cx_show_hide;
    char cx_name[24];
    char key[64];
    char display_name[48];
    char pin_path[160];
} McDockGroup;

typedef struct McDock {
    BOOL is_open;
    struct Screen *scr;
    struct Window *win;
    struct DrawInfo *dri;
    McConfig *cfg;
    struct MsgPort *app_port;
    struct AppWindow *app_win;
    struct Window *edge_win;       /* thin strip at the screen edge while the Dock is hidden */
    struct AppWindow *edge_app;    /* so icons can still be dropped on it */
    int edge_age;

    McPinnedApp pinned[MC_MAX_PINNED];
    int pinned_count;
    McSubDock subdocks[MC_MAX_SUBDOCKS];
    McDockBroker brokers[MC_MAX_BROKERS];
    int broker_count;
    ULONG last_cx_sig;

    McWindowList wins;
    McDockGroup groups[MC_MAX_DOCK_ITEMS];
    McGroupRule rules[MC_MAX_GROUP_RULES];
    int rule_count;
    UBYTE menu_sub_id;             /* group the menu of one of its icons was opened for */
    char menu_key[64];             /* program the item menu was opened for */
    int group_count;
    ULONG last_sig;
    ULONG last_overlap_sig;
    BOOL labels_auto_hidden;    /* hidden while the Dock overlaps a Workbench window */
    int bg_recapture_ticks;

    /* Palette pens (for non-RTG / text / indicators) */
    UWORD pen_bg;
    UWORD pen_shine;
    UWORD pen_shadow;
    UWORD pen_text;
    UWORD pen_fill;
    UWORD pen_filltext;
    LONG pen_active;
    LONG pen_dot;
    LONG pen_unpin;
    LONG pen_launch;
    LONG pen_label;
    LONG pen_shadow_lbl;
    BOOL active_allocated;
    BOOL dot_allocated;
    BOOL unpin_allocated;
    BOOL launch_allocated;
    BOOL label_pen_alloc;
    BOOL shadow_lbl_alloc;

    /* Hover preview / tooltip colors (system pens unless the user picks own) */
    ULONG pen_pv_bg;
    ULONG pen_pv_text;
    ULONG pen_pv_hi;
    ULONG pen_pv_hitext;
    BOOL pv_bg_alloc;
    BOOL pv_text_alloc;
    BOOL pv_hi_alloc;

    /* Wallpaper background cache (DataTypes) */
    char wall_loaded_path[160];
    struct Screen *wall_loaded_scr;
    UBYTE *wall_src_rgb;
    UWORD wall_src_w, wall_src_h;
    UBYTE wall_avg_lum;
    struct BitMap *wall_src_bm;
    BOOL wall_load_failed;

    char skin_path[160];        /* the skin picture, as ARGB */
    UBYTE *skin_argb;
    UWORD skin_w, skin_h;
    UWORD *skin_strip;          /* the skin at the height of the Dock, see skin_px() */
    WORD strip_h;
    LONG strip_cap, strip_mid;
    UBYTE skin_lum;             /* how light it is, for the labels */

    char sep_loaded_path[160];  /* the separator picture, as ARGB */
    UBYTE *sep_argb;
    UWORD sep_w, sep_h;

    /* RTG background capture & glass compositing */
    UBYTE *bg_raw_rgb;
    ULONG bg_raw_cap;
    WORD bg_x, bg_y, bg_w, bg_h;
    BOOL bg_valid;
    UBYTE *work_rgb;
    ULONG work_rgb_cap;
    McBackFillCache bf;

    /* The empty panel, and how the items in bf look: only what changed is drawn again */
    UBYTE *base_rgb;
    ULONG base_cap;
    struct BitMap *base_bm;     /* the same on a planar screen */
    WORD base_w, base_h;
    ULONG base_key;
    BOOL base_ok;
    ULONG drawn_key;
    ULONG drawn_look[MC_MAX_DOCK_ITEMS];
    BOOL drawn_ok;
    WORD dirty_x0, dirty_x1;    /* the columns the last drawing changed */
    BOOL win_marked;            /* the window shows more than bf, or less */

    /* Interactive icon reordering (LMB drag OR context-menu Move mode) */
    BOOL lmb_down;
    BOOL drag_active;
    WORD drag_start_x;
    WORD drag_start_y;
    int trash_pidx;          /* the trashcan the dragged icon is over, or -1 */
    int drag_pinned_idx;
    BOOL move_pick_active;
    int move_pinned_idx;
    BOOL move_dirty;
    UWORD *move_ptr_chip;

    /* Visual drop-position indicator when dragging an icon from Workbench */
    int drop_mark_idx;          /* -1 = hidden, 0..pinned_count = insert slot */
    WORD drop_mark_pos;         /* pixel coordinate of marker line */
    BOOL drop_mark_drawn;       /* drawn directly to screen bitmap while layers locked */
    WORD drop_mark_drawn_pos;   /* coordinate currently drawn directly on screen */
    WORD drop_mark_old_pos;     /* where it was before; the dragger may put pieces back */
    UBYTE drop_mark_old_ticks;  /* wipe that place this many times more */
    UBYTE drop_busy_ticks;      /* ticks in a row with the layers locked: an icon drag */
    BOOL drop_mark_dirty;       /* drawn past the layers: repaint the Dock after the drag */

    /* Launch animation (AmigaOS busy clock + pulsing frame) */
    BOOL ops_open;              /* the Ops overview is showing */

    /* 0 is the main Dock; the others are launchers placed anywhere */
    UBYTE dock_id;
    const char *title;          /* an extra Dock's name, for its menu */
    WORD free_x, free_y;        /* where an extra Dock was put */
    BOOL win_drag;              /* its background is being dragged */
    BOOL win_follow;            /* "Move Dock": follows the mouse until a click */
    WORD grab_x, grab_y;
    BOOL moved;                 /* free_x/free_y changed, not saved yet */
    BOOL folded;                /* only the knob is shown */
    BOOL knob_first;            /* the knob is at the left or top end */
    WORD fold_dx, fold_dy;      /* folded window minus the unfolded one */
    WORD fold_gap;              /* how much shorter folding made it */
    BOOL knob_down;             /* pressed: a click folds, holding moves */
    WORD knob_ticks;            /* until it counts as held */

    McDockPlugs plugs;
    UWORD live_ms;          /* since the whole Dock was drawn for a moving picture */
    McDockPlug ops_icon;    /* the built-in Ops picture */

    DockHit dhits[MAX_DOCK_HITS];
    int num_dhits;
    SubHit shits[MC_MAX_SUB_ITEMS];
    int num_shits;
    BOOL launching_active;
    int launching_pinned_idx;
    int launching_ticks;
    UBYTE launch_phase;

    /* Hover tooltip / Windows-style window thumbnail preview */
    struct Window *tt_win;
    int tt_dock_idx;
    WORD tt_last_mx;
    WORD tt_last_my;
    BOOL tt_is_preview;
    BOOL tt_is_list;       /* preview shows titles only */
    int tt_leave_ticks;
    int tt_switch_idx;     /* item under the cursor while another preview is open */
    int tt_switch_ticks;
    int tt_card_count;
    int tt_hover_card;
    int autohide_leave_ticks;

    /* Slide animation of the auto-hidden Dock */
    BOOL slide_next;            /* animate the next dock_open() */
    struct BitMap *under_bm;    /* screen under the Dock window */
    WORD under_w, under_h;
    ULONG under_sig;            /* windows there when it was taken */
    struct BitMap *tt_scale_bm;
    UWORD tt_scale_w, tt_scale_h;
    struct {
        WORD x0, y0, x1, y1;
        struct Window *win;
        int win_idx;
    } tt_cards[MC_MAX_HOVER_CARDS];

    /* Floating sub-dock popup window + background & wallpaper cache */
    BOOL sub_open;
    /* Folder list popup */
    struct Window *fl_win;
    BOOL fl_open;
    int fl_pin;
    int fh_idx;          /* icon the quick hover poll last saw the cursor on */
    int fl_suppress_pin;
    int fl_hover;
    int fl_count;
    int fl_total;
    int fl_vis;
    BOOL fl_more;
    WORD fl_row_h;
    char fl_dir[160];
    struct { char name[48]; BOOL is_dir; } fl_entries[MC_FL_SCAN];
    UBYTE sub_open_id;
    WORD sub_anchor_x;
    WORD sub_anchor_y;
    struct Window *sub_win;
    struct AppWindow *sub_app_win;
    UBYTE *sub_bg_raw_rgb;
    ULONG sub_bg_raw_cap;
    WORD sub_bg_x, sub_bg_y, sub_bg_w, sub_bg_h;
    BOOL sub_bg_valid;
    char sub_wall_path[160];
    struct Screen *sub_wall_scr;
    UBYTE *sub_wall_rgb;
    UWORD sub_wall_w, sub_wall_h;
    UBYTE sub_wall_avg_lum;
    struct BitMap *sub_wall_bm;
    BOOL sub_wall_failed;
    McBackFillCache sub_bf;

    /* Right-click floating popup menu */
    McPopupMenu popup;
    char menu_port[32];    /* MUI port of the item the menu is open for */
} McDock;

typedef struct McDockActions {
    BOOL toggle_mc;
    BOOL open_prefs;
    BOOL about;
    BOOL quit_app;
    BOOL toggle_bar;   /* screen bar icons on or off */
    BOOL toggle_mc_icon; /* the Ops icon in the main Dock on or off */
    BOOL new_dock;
    BOOL restore_dock; /* the one removed last */
    BOOL remove_dock;  /* the Dock the menu was opened on */
    BOOL edit_dock;
    UBYTE edit_dock_id;   /* which extra Dock the two above are about */
    UBYTE remove_dock_id;
} McDockActions;

/* id 0 is the main Dock; x and y place any other. */
void dock_init(McDock *dk, McConfig *cfg, struct MsgPort *app_port, UBYTE id, WORD x, WORD y);
void dock_shutdown(McDock *dk);
/* For the preferences: the plugins (file names in PROGDIR:Plugins) a Dock shows. */
McDock *dock_by_id(int id);
BOOL dock_has_plugin(const McDock *dk, const char *file);
void dock_set_plugin(McDock *dk, const char *file, BOOL on);
/* Whether a Dock is folded is kept apart from the preferences. */
void dock_set_folded(McDock *dk, BOOL folded);
void dock_forget_folded(int id);

BOOL dock_open(McDock *dk);
void dock_close(McDock *dk);
void dock_refresh_if_changed(McDock *dk, BOOL force);
/* Marks the Ops icon like a running, active program while the overview is showing. */
void dock_set_ops_open(McDock *dk, BOOL open);
void dock_reapply_layout_and_bg(McDock *dk, BOOL recapture_bg);
/* The Workbench backdrop is new: what shows through the Dock must be taken again. */
void dock_backdrop_changed(McDock *dk);

/* Periodic 10Hz tick: edge-raise, hover tooltip, and AmigaOS launch indicator */
void dock_tick(McDock *dk, struct Window *ov_win, struct Window *prefs_win);
/* Quick hover poll between ticks, so a tooltip shows up without waiting for the next tick. */
BOOL dock_wants_fast_poll(const McDock *dk);
void dock_fast_hover(McDock *dk);
/* Plugins with moving pictures (API 2). */
/* The pointer is on the Dock or close enough to be there soon. */
BOOL dock_pointer_near(const McDock *dk);
/* Nothing is open, moving or being counted down. */
BOOL dock_calm(const McDock *dk);
ULONG dock_live_next_ms(const McDock *dk);
BOOL dock_wants_live(const McDock *dk);
void dock_live(McDock *dk, ULONG ms);

BOOL dock_handle_events(McDock *dk, McDockActions *out_actions);
BOOL dock_handle_popup_events(McDock *dk, McDockActions *out_actions);
/* A right click caught over the inactive Dock (see rmb_trap.h). */
void dock_handle_rmb(McDock *dk);
void dock_handle_tooltip_events(McDock *dk);
void dock_handle_subdock_events(McDock *dk);
void dock_handle_folder_events(McDock *dk);
void dock_handle_app_messages(McDock *dk);

/* Ops as a plugin, for the other Docks; the main one has it built in. */
#define MC_OPS_PLUGIN "Ops.mcdock"

#endif
