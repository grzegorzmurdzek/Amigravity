#ifndef MC_PREFS_MUI_H
#define MC_PREFS_MUI_H

#include <exec/types.h>
#include <intuition/intuition.h>
#include "config.h"
#include "item.h"
#include "subdock.h"

typedef struct McPrefsResult {
    BOOL closed;
    BOOL applied;
    BOOL saved_permanent;
    BOOL popkey_changed;
    BOOL preview_changed;
    BOOL quit;          /* "Quit" picked in the window's menu */
} McPrefsResult;

typedef struct McPrefsMui {
    BOOL is_open;
    McConfig *live_cfg;      /* the settings shown: of the main Dock or of an extra one */
    McConfig *main_cfg;
    McConfig backup_cfg;     /* of the main ones */
    int target;              /* 0 the main Dock, else an extra Dock's id */
    BOOL rebuilding;
    APTR cyc_target;
    APTR str_dkname;
    APTR cyc_dkdir;

    APTR app;
    APTR win;
    APTR chk_dock;
    APTR cyc_style;
    APTR cyc_pos;
    APTR cyc_align;
    APTR cyc_iconsz;
    APTR sld_padding;
    APTR chk_labels;
    APTR chk_labels_overlap;
    APTR chk_tooltip;
    APTR chk_fold;
    APTR chk_fast;
    APTR cyc_screens;
    APTR chk_clock;
    APTR sld_lift;          /* icons higher or lower on a skin */
    APTR chk_ops_refresh;
    APTR cyc_wins;
    APTR cyc_hover_prev;
    APTR chk_trans_icons;
    APTR chk_group;
    APTR cyc_vis;
    APTR cyc_slide;
    APTR cyc_run_icon;
    APTR chk_mcicon;
    APTR str_popkey;
    APTR cyc_mode;
    APTR chk_bar[3];        /* screen bar buttons, in MC_BAR_#? order */
    APTR sld_sboffset;
    APTR str_bar[3];
    APTR btn_bar[3];
    APTR cyc_bar_look;
    APTR cyc_bg;
    APTR cyc_frame;
    APTR sld_opacity;
    APTR sld_menu_opacity;
    APTR pop_color;
    APTR str_wallpaper;
    APTR btn_pick_wall;
    APTR btn_clear_wall;
    APTR cyc_lbl_mode;
    APTR pop_lbl_color;
    APTR chk_lbl_shadow;
    APTR pop_shadow_color;
    APTR cyc_pv_mode;
    APTR cyc_pv_style;
    APTR cyc_dot_style;
    APTR cyc_sep_style;
    APTR pop_dot_act;
    APTR pop_dot_run;
    APTR pop_pv_bg;
    APTR pop_pv_text;
    APTR pop_pv_hi;
    APTR cyc_preset;
    APTR btn_preset;
    APTR str_style;    /* name for "save as" */
    APTR cyc_highlight;
    APTR str_sep_image;
    APTR btn_pick_sep;
    APTR sld_tile_pad;
    APTR sld_spacing;
    APTR chk_plug[6];       /* one per installed screen bar plugin */
    APTR btn_sys;           /* "System": copies what the list shows */
    APTR lst_sys;
    APTR txt_sys;
    APTR chk_update;
    APTR btn_update;
    APTR btn_save;
    APTR btn_use;
    APTR btn_test;
    BOOL popkey_tested;     /* "Test" set the hotkey: Cancel must set it back */
    APTR btn_cancel;

    ULONG sig_mask;
} McPrefsMui;

void prefs_mui_init(McPrefsMui *pm, McConfig *cfg);
void prefs_mui_shutdown(McPrefsMui *pm);

BOOL prefs_mui_open(McPrefsMui *pm);
void prefs_mui_close(McPrefsMui *pm);

ULONG prefs_mui_sigmask(const McPrefsMui *pm);
struct Window *prefs_mui_get_window(const McPrefsMui *pm);

/* Drives MUI event loop when pm->sig_mask fires (or idle poll). */
void prefs_mui_handle(McPrefsMui *pm, ULONG recvd_sigs, McPrefsResult *out_res);

/* Modal-style MUI / ASL helpers for Dock group customization */
BOOL prefs_mui_pick_file(struct Screen *scr, const char *title, const char *initial_path,
                         BOOL reject_icons, const char *pattern,
                         char *out_path, ULONG max_len);
/* Name, icon, contents and background of a group. TRUE if the user accepted them. */
BOOL prefs_mui_edit_group(struct Screen *scr, McSubDock *sd);

/* The settings window of one Dock item. TRUE if the user accepted it. */
/* Version, author, licence and page. Returns when the user has closed it. */
void prefs_mui_about(void);
/* TRUE while the preferences exist: MUI then refuses a second application here. */
BOOL prefs_mui_app_exists(void);
/* Like EasyRequestArgs(), which needs a free signal, and MUI leaves the task none:
 * then MUI asks, over the Preferences window. */
LONG mc_easy_request(struct EasyStruct *es, APTR args);
BOOL prefs_mui_edit_item(struct Screen *scr, const char *name, char *path, ULONG path_max,
                         McItemExtra *x);

/* Shows the settings of an extra Dock (0: the main one), now or at the next opening. */
void prefs_mui_show_dock(McPrefsMui *pm, int id);
/* Docks were added or removed: an open window is built again. */
void prefs_mui_rebuild(McPrefsMui *pm);
/* The Ops icon was switched from a menu: keep an open window from undoing it. */
void prefs_mui_set_mcicon(McPrefsMui *pm, BOOL on);
/* The same for the screen bar and what is on it. */
void prefs_mui_sync_bar(McPrefsMui *pm);

#endif
