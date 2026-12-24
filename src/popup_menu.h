#ifndef MC_POPUP_MENU_H
#define MC_POPUP_MENU_H

#include <exec/types.h>
#include <intuition/intuition.h>
#include "config.h"
#include "../sdk/mcdock.h"

#define MC_MAX_PM_ITEMS 28

typedef enum McPopupAction {
    PM_ACT_NONE = 0,
    PM_ACT_OPEN_MC,
    PM_ACT_TOGGLE_STYLE,
    PM_ACT_TOGGLE_POS,
    PM_ACT_TOGGLE_GROUP,
    PM_ACT_TOGGLE_EDGE,
    PM_ACT_TOGGLE_LABELS,
    PM_ACT_TOGGLE_TOOLTIP,
    PM_ACT_ADD_SUBDOCK,
    PM_ACT_REFRESH_BG,
    PM_ACT_OPEN_PREFS,
    PM_ACT_HIDE_DOCK,
    PM_ACT_QUIT_APP,
    PM_ACT_ITEM_FRONT,
    PM_ACT_ITEM_BACK,
    PM_ACT_ITEM_INFO,
    PM_ACT_ITEM_MOVE,
    PM_ACT_ITEM_PIN_UNPIN,
    PM_ACT_SUBDOCK_EDIT,   /* the group's settings window, from its icon */
    PM_ACT_SUB_LAUNCH,     /* an icon inside an open group... */
    PM_ACT_SUB_REMOVE,
    PM_ACT_SUB_EDIT,       /* ...and the group itself */
    PM_ACT_SUB_CLOSE,
    PM_ACT_CX_SHOW,
    PM_ACT_CX_HIDE,
    PM_ACT_CX_TOGGLE,
    PM_ACT_CX_KILL,
    PM_ACT_SB_EXPOSE,
    PM_ACT_SB_OVERVIEW,
    PM_ACT_SB_TOGGLE_DOCK,
    PM_ACT_ITEM_ICONIFY,
    PM_ACT_ITEM_QUIT,
    PM_ACT_FOLDER_MODE,
    PM_ACT_ITEM_GROUP,     /* this program's windows: always one entry */
    PM_ACT_ITEM_SPLIT,     /* ...or never */
    PM_ACT_TOGGLE_BAR,     /* the screen bar icons on or off */
    PM_ACT_TOGGLE_MC_ICON, /* the Ops icon of the main Dock on or off */
    PM_ACT_ITEM_CUSTOM,    /* the item's own menu entry */
    PM_ACT_ITEM_EDIT,      /* the item's settings window */
    PM_ACT_ADD_PROGRAM,
    PM_ACT_ADD_PLUGIN,
    PM_ACT_ADD_SEPARATOR,
    PM_ACT_NEW_DOCK,
    PM_ACT_EDIT_DOCK,
    PM_ACT_MOVE_DOCK,
    PM_ACT_REMOVE_DOCK,
    PM_ACT_RESTORE_DOCK,
    PM_ACT_ABOUT,
    PM_ACT_PLUG_FIRST,     /* a Dock plugin's own entries */
    PM_ACT_PLUG_LAST = PM_ACT_PLUG_FIRST + 9,
    PM_ACT_SB_PLUGIN       /* + index of the plugin; keep last */
} McPopupAction;

typedef struct McPopupEntry {
    char label[56];
    UBYTE action;
    BOOL is_sep;
    BOOL is_checkable;
    BOOL checked;
} McPopupEntry;

typedef struct McPopupMenu {
    BOOL is_open;
    struct Screen *scr;
    struct Window *win;
    struct DrawInfo *dri;

    char title[48];
    McPopupEntry items[MC_MAX_PM_ITEMS];
    int count;
    int hover_idx;
    int target_dock_idx;

    WORD hdr_h;
    WORD row_h;
    WORD sep_h;
    int cols;
    int col_split[3];  /* start index of each column (col_split[0]=0, col_split[cols]=count) */
    WORD col_w;
    UWORD pen_bg;
    UWORD pen_shine;
    UWORD pen_shadow;
    UWORD pen_text;
    UWORD pen_fill;
    UWORD pen_filltext;

    /* translucent menus: the screen under the menu mixed with the two menu colours */
    UBYTE *glass_bg;
    UBYTE *glass_hi;
    WORD glass_w, glass_h;
} McPopupMenu;

typedef struct McPopupContext {
    BOOL has_item;
    int dock_idx;
    BOOL is_mc_icon;
    BOOL is_subdock;
    BOOL is_separator;
    BOOL in_group;         /* the menu of an open group */
    BOOL item_pinned;
    BOOL item_running;
    BOOL item_hidden;      /* iconified from the Dock */
    BOOL item_can_iconify;
    BOOL item_can_quit;
    BOOL item_is_wb;       /* Workbench drawer windows */
    BOOL item_can_pin;
    BOOL item_is_folder;   /* pinned drawer or volume */
    BOOL item_folder_list; /* shown as a list instead of opened in Workbench */
    BOOL item_has_info;
    BOOL item_is_cx;
    BOOL item_has_windows;  /* offer the grouping choice */
    BYTE item_group_rule;   /* -1 follows the preferences, 0 never, 1 always */
    BOOL item_cx_active;
    BOOL item_cx_show_hide;
    BOOL dock_removed;     /* a removed Dock can be brought back */
    BOOL is_screenbar;
    UBYTE active_mode;
    BOOL dock_enabled;
    int bar_plug_count;            /* screen bar plugins installed */
    const char *bar_plug_name[6];  /* their file names */
    BOOL bar_plug_on[6];
    const char *item_name;
    const char *item_action;       /* the item's own entry, or NULL */
    BOOL item_can_edit;
    const struct McDockMenu *item_plug;  /* a plugin's entries, or NULL */
    BOOL dock_extra;               /* the menu of an extra Dock's background */
    const char *dock_title;        /* its name */
} McPopupContext;

void popup_menu_init(McPopupMenu *pm);
void popup_menu_shutdown(McPopupMenu *pm);

BOOL popup_menu_open(McPopupMenu *pm, struct Screen *scr, WORD sx, WORD sy,
                     const McConfig *cfg, const McPopupContext *ctx);
void popup_menu_close(McPopupMenu *pm);

/* Returns PM_ACT_NONE if still open/cancelled without selection, or chosen action.
 * If an action was selected, closes popup cleanly and sets *out_dock_idx. */
UBYTE popup_menu_handle_events(McPopupMenu *pm, int *out_dock_idx);

#endif
