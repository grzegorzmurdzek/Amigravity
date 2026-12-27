#ifndef MC_CONFIG_H
#define MC_CONFIG_H

#include <exec/types.h>
#include <workbench/startup.h>

#define MC_MODE_THUMBNAILS 0
#define MC_MODE_OVERVIEW   1

#define MC_DOCK_BOTTOM     0
#define MC_DOCK_RIGHT      1
#define MC_DOCK_LEFT       2

#define MC_DOCK_MACOS      0
#define MC_DOCK_TASKBAR    1

#define MC_ALIGN_CENTER    0
#define MC_ALIGN_START     1
#define MC_ALIGN_END       2

#define MC_BG_AUTO         0
#define MC_BG_TRANSPARENT  1
#define MC_BG_GRAY         2
#define MC_BG_DARK         3
#define MC_BG_CUSTOM       4
#define MC_BG_WALLPAPER    5
#define MC_BG_SKIN         6   /* a picture in thirds: end, tiled middle, end */

#define MC_FRAME_MACOS     0
#define MC_FRAME_AMIGA_3D  1
#define MC_FRAME_ROUND_3D  2
#define MC_FRAME_MUI_DBL   3
#define MC_FRAME_NONE      4

#define MC_SCRBAR_OFF      0
#define MC_SCRBAR_ONE      1
#define MC_SCRBAR_TWO      2   /* only while reading older settings */

/* the buttons on the screen bar */
#define MC_BAR_OPS         1
#define MC_BAR_THUMBS      2
#define MC_BAR_MAP         4

#define MC_HOVER_OFF       0
#define MC_HOVER_TASKBAR   1
#define MC_HOVER_BOTH      2

#define MC_PREVIEW_THUMBS  0
#define MC_PREVIEW_LIST    1

/* Running-program marks under the icons */
#define MC_DOT_ROUND   0
#define MC_DOT_SQUARE  1
#define MC_DOT_BAR     2
#define MC_DOT_NONE    3
/* Separator between pinned and running items */
#define MC_SEP_BEVEL   0
#define MC_SEP_LINE    1
#define MC_SEP_DOTS    2
#define MC_SEP_NONE    3
#define MC_SEP_AMIDOCK 4
#define MC_SEP_TOOLMAN 5
#define MC_SEP_IMAGE   6
#define MC_SEP_GRIP    7   /* a small grip of dots */
#define MC_SEP_FAINT   8   /* a short, faint line */
#define MC_SEP_GRIPLINE 9  /* the grip at the beginning, faint lines further on */
#define MC_SEP_COUNT   10

/* How the Dock marks the active program's icon. */
#define MC_HILITE_ROUND   0
#define MC_HILITE_SQUARE  1
#define MC_HILITE_NONE    2

#define MC_DOCK_VIS_NORMAL     0
#define MC_DOCK_VIS_EDGE_RAISE 1
#define MC_DOCK_VIS_ALWAYS_TOP 2
#define MC_DOCK_VIS_AUTOHIDE   3

/* Which open windows the Dock shows */
#define MC_WINS_ALL        0
#define MC_WINS_PINNED     1   /* only as running marks of pinned icons */
#define MC_WINS_NONE       2   /* a plain launcher */

#define MC_RUNICON_NONE    0
#define MC_RUNICON_RUNNING 1
#define MC_RUNICON_ACTIVE  2

/* How fast the auto-hidden Dock slides in and out */
#define MC_SLIDE_SLOW      0
#define MC_SLIDE_NORMAL    1
#define MC_SLIDE_FAST      2
#define MC_SLIDE_NONE      3

typedef struct McConfig {
    char popkey[64];
    LONG priority;
    BOOL popup;
    UBYTE mode;
    BOOL snapshots;
    BOOL ops_refresh;          /* Ops follows windows opening, closing and moving */
    BOOL show_backdrop;
    BOOL show_docks;
    char ignore_titles[128];
    BOOL dock_enabled;
    UBYTE dock_pos;
    UBYTE dock_align;
    UBYTE dock_style;
    UWORD dock_icon_size;
    UBYTE dock_padding;
    BOOL dock_mc_icon;
    BOOL dock_group;
    UBYTE dock_windows;    /* MC_WINS_* */
    BOOL edge_raise;
    UBYTE dock_visibility;
    UBYTE dock_slide;
    BOOL dock_show_labels;
    BOOL dock_hide_labels_overlap;
    BOOL dock_tooltip;
    BOOL dock_transparent_icons;
    UBYTE dock_bg_mode;
    UBYTE dock_frame_style;
    UBYTE dock_bg_opacity;
    UBYTE dock_run_icon;   /* MC_RUNICON_*: who shows the icon's second picture */
    UBYTE menu_opacity;    /* popup menus, percent; 100 = solid (RTG only) */
    UBYTE dock_bg_r;
    UBYTE dock_bg_g;
    UBYTE dock_bg_b;
    char dock_bg_image[160];
    BOOL dock_label_custom_color;
    UBYTE dock_label_r;
    UBYTE dock_label_g;
    UBYTE dock_label_b;
    BOOL dock_label_shadow;
    UBYTE dock_shadow_r;
    UBYTE dock_shadow_g;
    UBYTE dock_shadow_b;
    UBYTE screenbar_mode;      /* MC_SCRBAR_OFF or MC_SCRBAR_ONE: shown */
    UBYTE screenbar_icons;     /* MC_BAR_#? */
    UWORD screenbar_offset;
    UBYTE dock_hover_preview;
    UBYTE preview_style;
    BOOL preview_custom_color;
    UBYTE preview_bg_r, preview_bg_g, preview_bg_b;
    UBYTE preview_text_r, preview_text_g, preview_text_b;
    UBYTE preview_hi_r, preview_hi_g, preview_hi_b;
    UBYTE dock_dot_style;
    UBYTE dock_sep_style;
    UBYTE dock_highlight;
    char screenbar_hide[96];   /* plugins not shown, "clock,memory" */
    UBYTE dock_tile_pad;       /* room around an icon inside its tile, 0..12 */
    UBYTE dock_spacing;        /* extra room between neighbouring tiles, 0..24 */
    BOOL dock_fold;            /* a knob at the end that folds the icons away */
    BOOL fast_draw;            /* no steps of animations, coarse window pictures */
    BOOL update_auto;          /* looks for a newer version after the start */
    BOOL dock_launch_clock;    /* a clock on the icon while its program starts */
    BYTE dock_skin_lift;       /* skin: icons this many pixels higher, -16..16 */
    BOOL screenbar_plain;      /* own symbols even where gadgets are buttons */
    char bar_image[3][128];    /* own pictures, in MC_BAR_#? order, "" = none */
    char dock_sep_image[160];  /* picture for MC_SEP_IMAGE */
    UBYTE dot_act_r, dot_act_g, dot_act_b;
    UBYTE dot_run_r, dot_run_g, dot_run_b;
    BOOL all_screens;          /* not only the Workbench and public screens */
} McConfig;

void config_init_defaults(McConfig *cfg);
void config_load_from_wb(McConfig *cfg, struct WBStartup *wb);
void config_load_cli_icon(McConfig *cfg);
void config_load_from_cli(McConfig *cfg, char *preset, ULONG preset_max);
/* Lays the KEY=VALUE lines of a preset file over cfg. */
BOOL config_apply_preset(McConfig *cfg, const char *path);
BOOL config_load_prefs(McConfig *cfg);
BOOL config_save_prefs(const McConfig *cfg, BOOL permanent);
/* Keeps the Ops icon of the main Dock switched on across reboots, without making any
 * other setting that was only "used" permanent. */
void config_keep_mc_icon(const McConfig *cfg);
BOOL config_save_file(const McConfig *cfg, const char *path);
/* A style is the part of the settings that says how the Dock looks. */
BOOL config_save_style(const McConfig *cfg, const char *path);
void config_copy_style(McConfig *dst, const McConfig *src);

#endif
