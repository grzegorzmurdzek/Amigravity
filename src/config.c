#include "config.h"
#include "amiga_rt.h"

#include <proto/exec.h>
#include <proto/dos.h>
#include <proto/icon.h>
#include <workbench/icon.h>
#include <workbench/workbench.h>

extern struct Library *IconBase;

static BOOL parse_bool(CONST_STRPTR val, BOOL def_val) {
    if (!val) return def_val;
    if (rt_stricmp((const char *)val, "YES") == 0 ||
        rt_stricmp((const char *)val, "TRUE") == 0 ||
        rt_stricmp((const char *)val, "ON") == 0 ||
        rt_stricmp((const char *)val, "1") == 0) {
        return TRUE;
    }
    if (rt_stricmp((const char *)val, "NO") == 0 ||
        rt_stricmp((const char *)val, "FALSE") == 0 ||
        rt_stricmp((const char *)val, "OFF") == 0 ||
        rt_stricmp((const char *)val, "0") == 0) {
        return FALSE;
    }
    return def_val;
}

static UBYTE parse_mode(CONST_STRPTR val, UBYTE def_mode) {
    if (!val) return def_mode;
    if (rt_stricmp((const char *)val, "OVERVIEW") == 0 ||
        rt_stricmp((const char *)val, "2") == 0 ||
        rt_stricmp((const char *)val, "MAP") == 0) {
        return MC_MODE_OVERVIEW;
    }
    if (rt_stricmp((const char *)val, "THUMBNAILS") == 0 ||
        rt_stricmp((const char *)val, "EXPOSE") == 0 ||
        rt_stricmp((const char *)val, "1") == 0) {
        return MC_MODE_THUMBNAILS;
    }
    return def_mode;
}

static UBYTE parse_dock_pos(CONST_STRPTR val, UBYTE def_pos) {
    if (!val) return def_pos;
    if (rt_stricmp((const char *)val, "RIGHT") == 0 ||
        rt_stricmp((const char *)val, "PRAWY") == 0 ||
        rt_stricmp((const char *)val, "PRAWO") == 0) {
        return MC_DOCK_RIGHT;
    }
    if (rt_stricmp((const char *)val, "LEFT") == 0 ||
        rt_stricmp((const char *)val, "LEWY") == 0 ||
        rt_stricmp((const char *)val, "LEWO") == 0 ||
        rt_stricmp((const char *)val, "LEWA") == 0) {
        return MC_DOCK_LEFT;
    }
    if (rt_stricmp((const char *)val, "BOTTOM") == 0 ||
        rt_stricmp((const char *)val, "DOL") == 0) {
        return MC_DOCK_BOTTOM;
    }
    return def_pos;
}

static UBYTE parse_dock_style(CONST_STRPTR val, UBYTE def_style) {
    if (!val) return def_style;
    if (rt_stricmp((const char *)val, "TASKBAR") == 0 ||
        rt_stricmp((const char *)val, "KDE") == 0 ||
        rt_stricmp((const char *)val, "WINDOWS") == 0 ||
        rt_stricmp((const char *)val, "PASEK") == 0) {
        return MC_DOCK_TASKBAR;
    }
    if (rt_stricmp((const char *)val, "MACOS") == 0 ||
        rt_stricmp((const char *)val, "ICONS") == 0 ||
        rt_stricmp((const char *)val, "IKONY") == 0) {
        return MC_DOCK_MACOS;
    }
    return def_style;
}

static UBYTE parse_bg_mode(CONST_STRPTR val, UBYTE def_bg) {
    if (!val) return def_bg;
    if (rt_stricmp((const char *)val, "AUTO") == 0) return MC_BG_AUTO;
    if (rt_stricmp((const char *)val, "TRANSPARENT") == 0 ||
        rt_stricmp((const char *)val, "PRZEZROCZYSTE") == 0 ||
        rt_stricmp((const char *)val, "GLASS") == 0) return MC_BG_TRANSPARENT;
    if (rt_stricmp((const char *)val, "GRAY") == 0 ||
        rt_stricmp((const char *)val, "SZARE") == 0) return MC_BG_GRAY;
    if (rt_stricmp((const char *)val, "DARK") == 0 ||
        rt_stricmp((const char *)val, "CIEMNE") == 0) return MC_BG_DARK;
    if (rt_stricmp((const char *)val, "CUSTOM") == 0 ||
        rt_stricmp((const char *)val, "WLASNE") == 0 ||
        rt_stricmp((const char *)val, "COLOR") == 0) return MC_BG_CUSTOM;
    if (rt_stricmp((const char *)val, "WALLPAPER") == 0 ||
        rt_stricmp((const char *)val, "TAPETA") == 0 ||
        rt_stricmp((const char *)val, "IMAGE") == 0) return MC_BG_WALLPAPER;
    if (rt_stricmp((const char *)val, "SKIN") == 0 ||
        rt_stricmp((const char *)val, "SKORKA") == 0) return MC_BG_SKIN;
    return def_bg;
}

static UBYTE parse_frame_style(CONST_STRPTR val, UBYTE def_f) {
    if (!val) return def_f;
    if (rt_stricmp((const char *)val, "MACOS") == 0 ||
        rt_stricmp((const char *)val, "ROUND") == 0) return MC_FRAME_MACOS;
    if (rt_stricmp((const char *)val, "AMIGA3D") == 0 ||
        rt_stricmp((const char *)val, "AMIGA") == 0 ||
        rt_stricmp((const char *)val, "CLASSIC") == 0) return MC_FRAME_AMIGA_3D;
    if (rt_stricmp((const char *)val, "ROUND3D") == 0 ||
        rt_stricmp((const char *)val, "BEVEL") == 0) return MC_FRAME_ROUND_3D;
    if (rt_stricmp((const char *)val, "DOUBLE") == 0 ||
        rt_stricmp((const char *)val, "MUI") == 0 ||
        rt_stricmp((const char *)val, "MAGICWB") == 0) return MC_FRAME_MUI_DBL;
    if (rt_stricmp((const char *)val, "NONE") == 0 ||
        rt_stricmp((const char *)val, "BRAK") == 0) return MC_FRAME_NONE;
    return def_f;
}

static UBYTE parse_dock_align(CONST_STRPTR val, UBYTE def_al) {
    if (!val) return def_al;
    if (rt_stricmp((const char *)val, "START") == 0 ||
        rt_stricmp((const char *)val, "LEFT") == 0 ||
        rt_stricmp((const char *)val, "TOP") == 0 ||
        rt_stricmp((const char *)val, "LEWO") == 0 ||
        rt_stricmp((const char *)val, "GORA") == 0) return MC_ALIGN_START;
    if (rt_stricmp((const char *)val, "END") == 0 ||
        rt_stricmp((const char *)val, "RIGHT") == 0 ||
        rt_stricmp((const char *)val, "BOTTOM") == 0 ||
        rt_stricmp((const char *)val, "PRAWO") == 0 ||
        rt_stricmp((const char *)val, "DOL") == 0) return MC_ALIGN_END;
    if (rt_stricmp((const char *)val, "CENTER") == 0 ||
        rt_stricmp((const char *)val, "SRODEK") == 0) return MC_ALIGN_CENTER;
    return def_al;
}

static UWORD clamp_icon_size(LONG sz) {
    if (sz <= 20) return 20;
    if (sz >= 64) return 64;
    return (UWORD)sz;
}

static UBYTE clamp_dock_padding(LONG pad) {
    if (pad < 0) return 0;
    if (pad > 24) return 24;
    return (UBYTE)pad;
}

/* SCREENBAR=OFF|ONE|TWO. The buttons follow from ONE and TWO, unless a later
 * SCREENBAR_ICONS names them. */
static void set_scrbar(McConfig *cfg, UBYTE mode) {
    if (mode == MC_SCRBAR_ONE) cfg->screenbar_icons = MC_BAR_OPS;
    if (mode == MC_SCRBAR_TWO) cfg->screenbar_icons = MC_BAR_THUMBS | MC_BAR_MAP;
    cfg->screenbar_mode = (mode == MC_SCRBAR_OFF) ? MC_SCRBAR_OFF : MC_SCRBAR_ONE;
}

static const char *const bar_icon_names[3] = { "ops", "thumbs", "map" };

static UBYTE parse_bar_icons(const char *list) {
    UBYTE icons = 0;
    while (*list) {
        const char *end = list;
        int i;
        while (*end && *end != ',') end++;
        for (i = 0; i < 3; i++) {
            ULONG len = rt_strlen(bar_icon_names[i]);
            if ((ULONG)(end - list) == len && rt_strnicmp(list, bar_icon_names[i], len) == 0) icons |= (UBYTE)(1 << i);
        }
        list = *end ? end + 1 : end;
    }
    return icons;
}

static UBYTE parse_scrbar_mode(CONST_STRPTR val, UBYTE def_sb) {
    if (!val) return def_sb;
    if (rt_stricmp((const char *)val, "OFF") == 0 ||
        rt_stricmp((const char *)val, "NO") == 0 ||
        rt_stricmp((const char *)val, "0") == 0 ||
        rt_stricmp((const char *)val, "BRAK") == 0) return MC_SCRBAR_OFF;
    if (rt_stricmp((const char *)val, "ONE") == 0 ||
        rt_stricmp((const char *)val, "1") == 0 ||
        rt_stricmp((const char *)val, "SINGLE") == 0) return MC_SCRBAR_ONE;
    if (rt_stricmp((const char *)val, "TWO") == 0 ||
        rt_stricmp((const char *)val, "2") == 0 ||
        rt_stricmp((const char *)val, "BOTH") == 0) return MC_SCRBAR_TWO;
    return def_sb;
}

static UWORD clamp_scrbar_offset(LONG off) {
    if (off < 0) return 0;
    if (off > 300) return 300;
    return (UWORD)off;
}

static UBYTE parse_hover_preview(CONST_STRPTR val, UBYTE def_hp) {
    if (!val) return def_hp;
    if (rt_stricmp((const char *)val, "OFF") == 0 ||
        rt_stricmp((const char *)val, "NO") == 0 ||
        rt_stricmp((const char *)val, "0") == 0) return MC_HOVER_OFF;
    if (rt_stricmp((const char *)val, "TASKBAR") == 0 ||
        rt_stricmp((const char *)val, "PASEK") == 0 ||
        rt_stricmp((const char *)val, "1") == 0) return MC_HOVER_TASKBAR;
    if (rt_stricmp((const char *)val, "BOTH") == 0 ||
        rt_stricmp((const char *)val, "ALL") == 0 ||
        rt_stricmp((const char *)val, "YES") == 0 ||
        rt_stricmp((const char *)val, "2") == 0) return MC_HOVER_BOTH;
    return def_hp;
}

static const char *const slide_names[4] = { "SLOW", "NORMAL", "FAST", "NONE" };

static UBYTE parse_dock_slide(CONST_STRPTR val, UBYTE def_slide) {
    int i;
    for (i = 0; i < 4; i++) {
        if (rt_stricmp((const char *)val, slide_names[i]) == 0) return (UBYTE)i;
    }
    return def_slide;
}

static UBYTE parse_dock_visibility(CONST_STRPTR val, UBYTE def_vis) {
    if (!val) return def_vis;
    if (rt_stricmp((const char *)val, "NORMAL") == 0 ||
        rt_stricmp((const char *)val, "0") == 0) return MC_DOCK_VIS_NORMAL;
    if (rt_stricmp((const char *)val, "EDGE") == 0 ||
        rt_stricmp((const char *)val, "RAISE") == 0 ||
        rt_stricmp((const char *)val, "1") == 0) return MC_DOCK_VIS_EDGE_RAISE;
    if (rt_stricmp((const char *)val, "TOP") == 0 ||
        rt_stricmp((const char *)val, "ONTOP") == 0 ||
        rt_stricmp((const char *)val, "ALWAYS") == 0 ||
        rt_stricmp((const char *)val, "2") == 0) return MC_DOCK_VIS_ALWAYS_TOP;
    if (rt_stricmp((const char *)val, "AUTOHIDE") == 0 ||
        rt_stricmp((const char *)val, "HIDE") == 0 ||
        rt_stricmp((const char *)val, "3") == 0) return MC_DOCK_VIS_AUTOHIDE;
    return def_vis;
}

static UBYTE parse_name_idx(const char *val, const char *const *names, UBYTE n, UBYTE def) {
    UBYTE i;
    for (i = 0; i < n; i++) {
        if (rt_stricmp(val, names[i]) == 0) return i;
    }
    return def;
}

static const char *const dot_names[4] = { "ROUND", "SQUARE", "BAR", "NONE" };
static const char *const sep_names[MC_SEP_COUNT] = { "BEVEL", "LINE", "DOTS", "NONE", "AMIDOCK", "TOOLMANAGER", "IMAGE",
    "GRIP", "FAINT", "GRIPLINE" };
static const char *const hilite_names[3] = { "ROUND", "SQUARE", "NONE" };

static void parse_hex_rgb(const char *s, UBYTE *r, UBYTE *g, UBYTE *b) {
    ULONG val = 0;
    int digits = 0;
    if (!s) return;
    if (s[0] == '#') s++;
    else if (s[0] == '0' && (s[1] == 'x' || s[1] == 'X')) s += 2;
    while (*s && digits < 6) {
        char c = *s++;
        ULONG n;
        if (c >= '0' && c <= '9') n = (ULONG)(c - '0');
        else if (c >= 'a' && c <= 'f') n = (ULONG)(c - 'a' + 10);
        else if (c >= 'A' && c <= 'F') n = (ULONG)(c - 'A' + 10);
        else break;
        val = (val << 4) | n;
        digits++;
    }
    if (digits == 6) {
        *r = (UBYTE)((val >> 16) & 0xFF);
        *g = (UBYTE)((val >> 8) & 0xFF);
        *b = (UBYTE)(val & 0xFF);
    }
}

static void parse_hex_color(const char *s, McConfig *cfg) {
    parse_hex_rgb(s, &cfg->dock_bg_r, &cfg->dock_bg_g, &cfg->dock_bg_b);
}

static void format_hex_color(char *dst, UBYTE r, UBYTE g, UBYTE b) {
    static const char hex[] = "0123456789ABCDEF";
    dst[0] = hex[(r >> 4) & 0xF];
    dst[1] = hex[r & 0xF];
    dst[2] = hex[(g >> 4) & 0xF];
    dst[3] = hex[g & 0xF];
    dst[4] = hex[(b >> 4) & 0xF];
    dst[5] = hex[b & 0xF];
    dst[6] = '\0';
}

void config_init_defaults(McConfig *cfg);

static void apply_kv(McConfig *cfg, const char *key, const char *val) {
    if (rt_stricmp(key, "PRESET_RESET") == 0) config_init_defaults(cfg); /* first line of a preset */
    else if (rt_stricmp(key, "CX_POPKEY") == 0 && val[0]) rt_strncpy(cfg->popkey, val, sizeof(cfg->popkey));
    else if (rt_stricmp(key, "DOCK") == 0) cfg->dock_enabled = parse_bool((CONST_STRPTR)val, cfg->dock_enabled);
    else if (rt_stricmp(key, "DOCK_POS") == 0) cfg->dock_pos = parse_dock_pos((CONST_STRPTR)val, cfg->dock_pos);
    else if (rt_stricmp(key, "DOCK_ALIGN") == 0) cfg->dock_align = parse_dock_align((CONST_STRPTR)val, cfg->dock_align);
    else if (rt_stricmp(key, "DOCK_STYLE") == 0) cfg->dock_style = parse_dock_style((CONST_STRPTR)val, cfg->dock_style);
    else if (rt_stricmp(key, "DOCK_ICON_SIZE") == 0) cfg->dock_icon_size = clamp_icon_size(rt_atoi(val));
    else if (rt_stricmp(key, "DOCK_PADDING") == 0) cfg->dock_padding = clamp_dock_padding(rt_atoi(val));
    else if (rt_stricmp(key, "DOCK_MC_ICON") == 0) cfg->dock_mc_icon = parse_bool((CONST_STRPTR)val, cfg->dock_mc_icon);
    else if (rt_stricmp(key, "DOCK_GROUP") == 0) cfg->dock_group = parse_bool((CONST_STRPTR)val, cfg->dock_group);
    else if (rt_stricmp(key, "DOCK_WINDOWS") == 0) {
        cfg->dock_windows = (rt_stricmp(val, "NONE") == 0) ? MC_WINS_NONE
                          : (rt_stricmp(val, "PINNED") == 0) ? MC_WINS_PINNED : MC_WINS_ALL;
    }
    else if (rt_stricmp(key, "EDGE_RAISE") == 0) {
        cfg->edge_raise = parse_bool((CONST_STRPTR)val, cfg->edge_raise);
        if (cfg->dock_visibility <= MC_DOCK_VIS_EDGE_RAISE) {
            cfg->dock_visibility = cfg->edge_raise ? MC_DOCK_VIS_EDGE_RAISE : MC_DOCK_VIS_NORMAL;
        }
    } else if (rt_stricmp(key, "DOCK_SLIDE") == 0) {
        cfg->dock_slide = parse_dock_slide((CONST_STRPTR)val, cfg->dock_slide);
    } else if (rt_stricmp(key, "DOCK_VISIBILITY") == 0) {
        cfg->dock_visibility = parse_dock_visibility((CONST_STRPTR)val, cfg->dock_visibility);
        cfg->edge_raise = (cfg->dock_visibility == MC_DOCK_VIS_EDGE_RAISE);
    }
    else if (rt_stricmp(key, "DOCK_LABELS") == 0) cfg->dock_show_labels = parse_bool((CONST_STRPTR)val, cfg->dock_show_labels);
    else if (rt_stricmp(key, "DOCK_LABELS_HIDE_OVERLAP") == 0) cfg->dock_hide_labels_overlap = parse_bool((CONST_STRPTR)val, cfg->dock_hide_labels_overlap);
    else if (rt_stricmp(key, "DOCK_TOOLTIP") == 0) cfg->dock_tooltip = parse_bool((CONST_STRPTR)val, cfg->dock_tooltip);
    else if (rt_stricmp(key, "DOCK_TRANS_ICONS") == 0) cfg->dock_transparent_icons = parse_bool((CONST_STRPTR)val, cfg->dock_transparent_icons);
    else if (rt_stricmp(key, "DOCK_BG") == 0) cfg->dock_bg_mode = parse_bg_mode((CONST_STRPTR)val, cfg->dock_bg_mode);
    else if (rt_stricmp(key, "DOCK_FRAME") == 0) cfg->dock_frame_style = parse_frame_style((CONST_STRPTR)val, cfg->dock_frame_style);
    else if (rt_stricmp(key, "DOCK_OPACITY") == 0) {
        LONG op = rt_atoi(val);
        if (op < 0) op = 0;
        if (op > 100) op = 100;
        cfg->dock_bg_opacity = (UBYTE)op;
    } else if (rt_stricmp(key, "DOCK_RUN_ICON") == 0) {
        if (rt_stricmp(val, "NONE") == 0) cfg->dock_run_icon = MC_RUNICON_NONE;
        else if (rt_stricmp(val, "ACTIVE") == 0) cfg->dock_run_icon = MC_RUNICON_ACTIVE;
        else cfg->dock_run_icon = MC_RUNICON_RUNNING;
    } else if (rt_stricmp(key, "MENU_OPACITY") == 0) {
        LONG op = rt_atoi(val);
        if (op < 30) op = 30;
        if (op > 100) op = 100;
        cfg->menu_opacity = (UBYTE)op;
    } else if (rt_stricmp(key, "DOCK_COLOR") == 0) {
        parse_hex_color(val, cfg);
    } else if (rt_stricmp(key, "DOCK_WALLPAPER") == 0) {
        rt_strncpy(cfg->dock_bg_image, val, sizeof(cfg->dock_bg_image));
    } else if (rt_stricmp(key, "DOCK_LABEL_CUSTOM") == 0) {
        cfg->dock_label_custom_color = parse_bool((CONST_STRPTR)val, cfg->dock_label_custom_color);
    } else if (rt_stricmp(key, "DOCK_LABEL_COLOR") == 0) {
        parse_hex_rgb(val, &cfg->dock_label_r, &cfg->dock_label_g, &cfg->dock_label_b);
    } else if (rt_stricmp(key, "DOCK_LABEL_SHADOW") == 0) {
        cfg->dock_label_shadow = parse_bool((CONST_STRPTR)val, cfg->dock_label_shadow);
    } else if (rt_stricmp(key, "DOCK_SHADOW_COLOR") == 0) {
        parse_hex_rgb(val, &cfg->dock_shadow_r, &cfg->dock_shadow_g, &cfg->dock_shadow_b);
    } else if (rt_stricmp(key, "MODE") == 0) {
        cfg->mode = parse_mode((CONST_STRPTR)val, cfg->mode);
    } else if (rt_stricmp(key, "OPS_REFRESH") == 0) {
        cfg->ops_refresh = parse_bool((CONST_STRPTR)val, cfg->ops_refresh);
    } else if (rt_stricmp(key, "SNAPSHOTS") == 0) {
        cfg->snapshots = parse_bool((CONST_STRPTR)val, cfg->snapshots);
    } else if (rt_stricmp(key, "SCREENS") == 0) {
        cfg->all_screens = (BOOL)(rt_stricmp(val, "ALL") == 0);
    } else if (rt_stricmp(key, "SHOW_BACKDROP") == 0) {
        cfg->show_backdrop = parse_bool((CONST_STRPTR)val, cfg->show_backdrop);
    } else if (rt_stricmp(key, "SHOW_DOCKS") == 0) {
        cfg->show_docks = parse_bool((CONST_STRPTR)val, cfg->show_docks);
    } else if (rt_stricmp(key, "SCREENBAR") == 0) {
        UBYTE sb_mode = parse_scrbar_mode((CONST_STRPTR)val, 0xFF);
        if (sb_mode != 0xFF) set_scrbar(cfg, sb_mode);
    } else if (rt_stricmp(key, "SCREENBAR_ICONS") == 0) {
        cfg->screenbar_icons = parse_bar_icons(val);
    } else if (rt_stricmp(key, "SCREENBAR_OFFSET") == 0) {
        cfg->screenbar_offset = clamp_scrbar_offset(rt_atoi(val));
    } else if (rt_stricmp(key, "DOCK_HOVER_PREVIEW") == 0) {
        cfg->dock_hover_preview = parse_hover_preview((CONST_STRPTR)val, cfg->dock_hover_preview);
    } else if (rt_stricmp(key, "DOCK_DOT_STYLE") == 0) {
        cfg->dock_dot_style = parse_name_idx(val, dot_names, 4, cfg->dock_dot_style);
    } else if (rt_stricmp(key, "DOCK_SEP_IMAGE") == 0) {
        rt_strncpy(cfg->dock_sep_image, val, sizeof(cfg->dock_sep_image));
    } else if (rt_stricmp(key, "SCREENBAR_LOOK") == 0) {
        cfg->screenbar_plain = (BOOL)(rt_stricmp(val, "SYMBOLS") == 0);
    } else if (rt_stricmp(key, "SCREENBAR_IMAGE_OPS") == 0) {
        rt_strncpy(cfg->bar_image[0], val, sizeof(cfg->bar_image[0]));
    } else if (rt_stricmp(key, "SCREENBAR_IMAGE_THUMBS") == 0) {
        rt_strncpy(cfg->bar_image[1], val, sizeof(cfg->bar_image[1]));
    } else if (rt_stricmp(key, "SCREENBAR_IMAGE_MAP") == 0) {
        rt_strncpy(cfg->bar_image[2], val, sizeof(cfg->bar_image[2]));
    } else if (rt_stricmp(key, "SCREENBAR_HIDE") == 0) {
        rt_strncpy(cfg->screenbar_hide, val, sizeof(cfg->screenbar_hide));
    } else if (rt_stricmp(key, "FAST_DRAWING") == 0) {
        cfg->fast_draw = parse_bool((CONST_STRPTR)val, cfg->fast_draw);
    } else if (rt_stricmp(key, "UPDATE_CHECK") == 0) {
        cfg->update_auto = parse_bool((CONST_STRPTR)val, cfg->update_auto);
    } else if (rt_stricmp(key, "DOCK_LAUNCH_CLOCK") == 0) {
        cfg->dock_launch_clock = parse_bool((CONST_STRPTR)val, cfg->dock_launch_clock);
    } else if (rt_stricmp(key, "DOCK_FOLD") == 0) {
        cfg->dock_fold = parse_bool((CONST_STRPTR)val, cfg->dock_fold);
    } else if (rt_stricmp(key, "DOCK_SKIN_LIFT") == 0) {
        LONG v = (val[0] == '-') ? -(LONG)rt_atoi(val + 1) : (LONG)rt_atoi(val);
        cfg->dock_skin_lift = (BYTE)(v < -16 ? -16 : (v > 16 ? 16 : v));
    } else if (rt_stricmp(key, "DOCK_SPACING") == 0) {
        LONG sp = rt_atoi(val);
        cfg->dock_spacing = (UBYTE)(sp < 0 ? 0 : (sp > 24 ? 24 : sp));
    } else if (rt_stricmp(key, "DOCK_TILE_PADDING") == 0) {
        LONG tp = rt_atoi(val);
        cfg->dock_tile_pad = (UBYTE)(tp < 0 ? 0 : (tp > 12 ? 12 : tp));
    } else if (rt_stricmp(key, "DOCK_HIGHLIGHT") == 0) {
        cfg->dock_highlight = parse_name_idx(val, hilite_names, 3, cfg->dock_highlight);
    } else if (rt_stricmp(key, "DOCK_SEP_STYLE") == 0) {
        cfg->dock_sep_style = parse_name_idx(val, sep_names, MC_SEP_COUNT, cfg->dock_sep_style);
    } else if (rt_stricmp(key, "DOCK_DOT_COLOR_ACTIVE") == 0) {
        parse_hex_rgb(val, &cfg->dot_act_r, &cfg->dot_act_g, &cfg->dot_act_b);
    } else if (rt_stricmp(key, "DOCK_DOT_COLOR") == 0) {
        parse_hex_rgb(val, &cfg->dot_run_r, &cfg->dot_run_g, &cfg->dot_run_b);
    } else if (rt_stricmp(key, "PREVIEW_STYLE") == 0) {
        cfg->preview_style = (rt_stricmp(val, "LIST") == 0) ? MC_PREVIEW_LIST : MC_PREVIEW_THUMBS;
    } else if (rt_stricmp(key, "PREVIEW_CUSTOM") == 0) {
        cfg->preview_custom_color = parse_bool((CONST_STRPTR)val, cfg->preview_custom_color);
    } else if (rt_stricmp(key, "PREVIEW_BG") == 0) {
        parse_hex_rgb(val, &cfg->preview_bg_r, &cfg->preview_bg_g, &cfg->preview_bg_b);
    } else if (rt_stricmp(key, "PREVIEW_TEXT") == 0) {
        parse_hex_rgb(val, &cfg->preview_text_r, &cfg->preview_text_g, &cfg->preview_text_b);
    } else if (rt_stricmp(key, "PREVIEW_HILITE") == 0) {
        parse_hex_rgb(val, &cfg->preview_hi_r, &cfg->preview_hi_g, &cfg->preview_hi_b);
    }
}

void config_init_defaults(McConfig *cfg) {
    memset(cfg, 0, sizeof(*cfg));
    rt_strncpy(cfg->popkey, "lcommand tab", sizeof(cfg->popkey));
    cfg->priority = 0;
    cfg->popup = FALSE;
    cfg->mode = MC_MODE_THUMBNAILS;
    cfg->snapshots = TRUE;
    cfg->ops_refresh = TRUE;
    cfg->show_backdrop = FALSE;
    cfg->show_docks = FALSE;
    cfg->all_screens = FALSE;
    cfg->ignore_titles[0] = '\0';
    cfg->dock_enabled = TRUE;
    cfg->dock_pos = MC_DOCK_BOTTOM;
    cfg->dock_align = MC_ALIGN_CENTER;
    cfg->dock_style = MC_DOCK_MACOS;
    cfg->dock_icon_size = 48;
    cfg->dock_padding = 2;
    cfg->dock_mc_icon = TRUE;
    cfg->dock_group = TRUE;
    cfg->dock_windows = MC_WINS_ALL;
    cfg->edge_raise = FALSE;
    cfg->dock_visibility = MC_DOCK_VIS_NORMAL;
    cfg->dock_slide = MC_SLIDE_FAST;
    cfg->dock_show_labels = TRUE;
    cfg->dock_hide_labels_overlap = FALSE;
    cfg->dock_tooltip = FALSE;
    cfg->dock_transparent_icons = TRUE;
    cfg->dock_bg_mode = MC_BG_CUSTOM;
    cfg->dock_frame_style = MC_FRAME_MACOS;
    cfg->dock_bg_opacity = 100;
    cfg->menu_opacity = 80;
    cfg->dock_run_icon = MC_RUNICON_RUNNING;
    cfg->dock_bg_r = 189;
    cfg->dock_bg_g = 189;
    cfg->dock_bg_b = 189;
    cfg->dock_bg_image[0] = '\0';
    cfg->dock_label_custom_color = TRUE;
    cfg->dock_label_r = 255;
    cfg->dock_label_g = 255;
    cfg->dock_label_b = 255;
    cfg->dock_label_shadow = TRUE;
    cfg->dock_shadow_r = 0;
    cfg->dock_shadow_g = 0;
    cfg->dock_shadow_b = 0;
    cfg->screenbar_mode = MC_SCRBAR_OFF;
    cfg->screenbar_icons = MC_BAR_OPS;
    cfg->screenbar_offset = 50;
    cfg->screenbar_plain = FALSE;
    cfg->bar_image[0][0] = cfg->bar_image[1][0] = cfg->bar_image[2][0] = '\0';
    cfg->dock_hover_preview = MC_HOVER_BOTH;
    cfg->dock_dot_style = MC_DOT_ROUND;
    cfg->dock_sep_style = MC_SEP_BEVEL;
    cfg->dock_highlight = MC_HILITE_ROUND;
    cfg->dock_tile_pad = 2;
    cfg->dock_spacing = 8;
    cfg->dock_skin_lift = 0;
    cfg->dock_fold = FALSE;
    cfg->dock_launch_clock = TRUE;
    cfg->update_auto = FALSE;
    rt_strncpy(cfg->screenbar_hide, "clock,memory", sizeof(cfg->screenbar_hide));
    rt_strncpy(cfg->dock_sep_image, "PROGDIR:Presets/Separators/Grip.png", sizeof(cfg->dock_sep_image));
    cfg->dot_act_r = 0x55; cfg->dot_act_g = 0xDD; cfg->dot_act_b = 0x55;
    cfg->dot_run_r = 0x57; cfg->dot_run_g = 0x8F; cfg->dot_run_b = 0xE4;
    cfg->preview_style = MC_PREVIEW_LIST;
    cfg->preview_custom_color = FALSE;
    cfg->preview_bg_r = cfg->preview_bg_g = cfg->preview_bg_b = 170;
    cfg->preview_text_r = cfg->preview_text_g = cfg->preview_text_b = 0;
    cfg->preview_hi_r = 102;
    cfg->preview_hi_g = 136;
    cfg->preview_hi_b = 187;
}

static void apply_disk_object(McConfig *cfg, struct DiskObject *dobj) {
    CONST_STRPTR val;
    if (!dobj || !dobj->do_ToolTypes) return;

    val = FindToolType((CONST_STRPTR *)dobj->do_ToolTypes, (CONST_STRPTR)"CX_POPKEY");
    if (val && val[0]) {
        rt_strncpy(cfg->popkey, (const char *)val, sizeof(cfg->popkey));
    }

    val = FindToolType((CONST_STRPTR *)dobj->do_ToolTypes, (CONST_STRPTR)"CX_PRIORITY");
    if (val) {
        cfg->priority = rt_atoi((const char *)val);
        if (cfg->priority < -128) cfg->priority = -128;
        if (cfg->priority > 127) cfg->priority = 127;
    }

    val = FindToolType((CONST_STRPTR *)dobj->do_ToolTypes, (CONST_STRPTR)"CX_POPUP");
    if (val) {
        cfg->popup = parse_bool(val, cfg->popup);
    }

    val = FindToolType((CONST_STRPTR *)dobj->do_ToolTypes, (CONST_STRPTR)"MODE");
    if (val) {
        cfg->mode = parse_mode(val, cfg->mode);
    }

    val = FindToolType((CONST_STRPTR *)dobj->do_ToolTypes, (CONST_STRPTR)"SNAPSHOTS");
    if (val) {
        cfg->snapshots = parse_bool(val, cfg->snapshots);
    }

    val = FindToolType((CONST_STRPTR *)dobj->do_ToolTypes, (CONST_STRPTR)"SHOW_BACKDROP");
    if (val) {
        cfg->show_backdrop = parse_bool(val, cfg->show_backdrop);
    }

    val = FindToolType((CONST_STRPTR *)dobj->do_ToolTypes, (CONST_STRPTR)"SHOW_DOCKS");
    if (val) {
        cfg->show_docks = parse_bool(val, cfg->show_docks);
    }

    val = FindToolType((CONST_STRPTR *)dobj->do_ToolTypes, (CONST_STRPTR)"SCREENS");
    if (val) {
        cfg->all_screens = (BOOL)(rt_stricmp((const char *)val, "ALL") == 0);
    }

    val = FindToolType((CONST_STRPTR *)dobj->do_ToolTypes, (CONST_STRPTR)"IGNORE");
    if (val) {
        rt_strncpy(cfg->ignore_titles, (const char *)val, sizeof(cfg->ignore_titles));
    }

    val = FindToolType((CONST_STRPTR *)dobj->do_ToolTypes, (CONST_STRPTR)"DOCK");
    if (val) {
        cfg->dock_enabled = parse_bool(val, cfg->dock_enabled);
    }

    val = FindToolType((CONST_STRPTR *)dobj->do_ToolTypes, (CONST_STRPTR)"DOCK_POS");
    if (val) {
        cfg->dock_pos = parse_dock_pos(val, cfg->dock_pos);
    }

    val = FindToolType((CONST_STRPTR *)dobj->do_ToolTypes, (CONST_STRPTR)"DOCK_ALIGN");
    if (val) {
        cfg->dock_align = parse_dock_align(val, cfg->dock_align);
    }

    val = FindToolType((CONST_STRPTR *)dobj->do_ToolTypes, (CONST_STRPTR)"DOCK_ICON_SIZE");
    if (val) {
        cfg->dock_icon_size = clamp_icon_size(rt_atoi((const char *)val));
    }

    val = FindToolType((CONST_STRPTR *)dobj->do_ToolTypes, (CONST_STRPTR)"DOCK_PADDING");
    if (val) {
        cfg->dock_padding = clamp_dock_padding(rt_atoi((const char *)val));
    }

    val = FindToolType((CONST_STRPTR *)dobj->do_ToolTypes, (CONST_STRPTR)"DOCK_MC_ICON");
    if (val) {
        cfg->dock_mc_icon = parse_bool(val, cfg->dock_mc_icon);
    }

    val = FindToolType((CONST_STRPTR *)dobj->do_ToolTypes, (CONST_STRPTR)"DOCK_STYLE");
    if (val) {
        cfg->dock_style = parse_dock_style(val, cfg->dock_style);
    }

    val = FindToolType((CONST_STRPTR *)dobj->do_ToolTypes, (CONST_STRPTR)"DOCK_GROUP");
    if (val) {
        cfg->dock_group = parse_bool(val, cfg->dock_group);
    }

    val = FindToolType((CONST_STRPTR *)dobj->do_ToolTypes, (CONST_STRPTR)"EDGE_RAISE");
    if (val) {
        cfg->edge_raise = parse_bool(val, cfg->edge_raise);
        cfg->dock_visibility = cfg->edge_raise ? MC_DOCK_VIS_EDGE_RAISE : MC_DOCK_VIS_NORMAL;
    }

    val = FindToolType((CONST_STRPTR *)dobj->do_ToolTypes, (CONST_STRPTR)"DOCK_SLIDE");
    if (val) cfg->dock_slide = parse_dock_slide(val, cfg->dock_slide);

    val = FindToolType((CONST_STRPTR *)dobj->do_ToolTypes, (CONST_STRPTR)"DOCK_VISIBILITY");
    if (val) {
        cfg->dock_visibility = parse_dock_visibility(val, cfg->dock_visibility);
        cfg->edge_raise = (cfg->dock_visibility == MC_DOCK_VIS_EDGE_RAISE);
    }

    val = FindToolType((CONST_STRPTR *)dobj->do_ToolTypes, (CONST_STRPTR)"DOCK_LABELS");
    if (val) {
        cfg->dock_show_labels = parse_bool(val, cfg->dock_show_labels);
    }

    val = FindToolType((CONST_STRPTR *)dobj->do_ToolTypes, (CONST_STRPTR)"DOCK_TOOLTIP");
    if (val) {
        cfg->dock_tooltip = parse_bool(val, cfg->dock_tooltip);
    }

    val = FindToolType((CONST_STRPTR *)dobj->do_ToolTypes, (CONST_STRPTR)"DOCK_TRANS_ICONS");
    if (val) {
        cfg->dock_transparent_icons = parse_bool(val, cfg->dock_transparent_icons);
    }

    val = FindToolType((CONST_STRPTR *)dobj->do_ToolTypes, (CONST_STRPTR)"DOCK_BG");
    if (val) {
        cfg->dock_bg_mode = parse_bg_mode(val, cfg->dock_bg_mode);
    }

    val = FindToolType((CONST_STRPTR *)dobj->do_ToolTypes, (CONST_STRPTR)"DOCK_FRAME");
    if (val) {
        cfg->dock_frame_style = parse_frame_style(val, cfg->dock_frame_style);
    }

    val = FindToolType((CONST_STRPTR *)dobj->do_ToolTypes, (CONST_STRPTR)"DOCK_OPACITY");
    if (val) {
        LONG op = rt_atoi((const char *)val);
        if (op < 0) op = 0;
        if (op > 100) op = 100;
        cfg->dock_bg_opacity = (UBYTE)op;
    }

    val = FindToolType((CONST_STRPTR *)dobj->do_ToolTypes, (CONST_STRPTR)"MENU_OPACITY");
    if (val) {
        LONG op = rt_atoi((const char *)val);
        if (op < 30) op = 30;
        if (op > 100) op = 100;
        cfg->menu_opacity = (UBYTE)op;
    }

    val = FindToolType((CONST_STRPTR *)dobj->do_ToolTypes, (CONST_STRPTR)"DOCK_COLOR");
    if (val) {
        parse_hex_color((const char *)val, cfg);
    }

    val = FindToolType((CONST_STRPTR *)dobj->do_ToolTypes, (CONST_STRPTR)"DOCK_WALLPAPER");
    if (val) {
        rt_strncpy(cfg->dock_bg_image, (const char *)val, sizeof(cfg->dock_bg_image));
    }

    val = FindToolType((CONST_STRPTR *)dobj->do_ToolTypes, (CONST_STRPTR)"DOCK_LABEL_CUSTOM");
    if (val) {
        cfg->dock_label_custom_color = parse_bool(val, cfg->dock_label_custom_color);
    }

    val = FindToolType((CONST_STRPTR *)dobj->do_ToolTypes, (CONST_STRPTR)"DOCK_LABEL_COLOR");
    if (val) {
        parse_hex_rgb((const char *)val, &cfg->dock_label_r, &cfg->dock_label_g, &cfg->dock_label_b);
    }

    val = FindToolType((CONST_STRPTR *)dobj->do_ToolTypes, (CONST_STRPTR)"DOCK_LABEL_SHADOW");
    if (val) {
        cfg->dock_label_shadow = parse_bool(val, cfg->dock_label_shadow);
    }

    val = FindToolType((CONST_STRPTR *)dobj->do_ToolTypes, (CONST_STRPTR)"DOCK_SHADOW_COLOR");
    if (val) {
        parse_hex_rgb((const char *)val, &cfg->dock_shadow_r, &cfg->dock_shadow_g, &cfg->dock_shadow_b);
    }

    val = FindToolType((CONST_STRPTR *)dobj->do_ToolTypes, (CONST_STRPTR)"SCREENBAR");
    if (val) {
        UBYTE sb_mode = parse_scrbar_mode(val, 0xFF);
        if (sb_mode != 0xFF) set_scrbar(cfg, sb_mode);
    }

    val = FindToolType((CONST_STRPTR *)dobj->do_ToolTypes, (CONST_STRPTR)"SCREENBAR_OFFSET");
    if (val) {
        cfg->screenbar_offset = clamp_scrbar_offset(rt_atoi((const char *)val));
    }

    val = FindToolType((CONST_STRPTR *)dobj->do_ToolTypes, (CONST_STRPTR)"DOCK_HOVER_PREVIEW");
    if (val) {
        cfg->dock_hover_preview = parse_hover_preview(val, cfg->dock_hover_preview);
    }

    val = FindToolType((CONST_STRPTR *)dobj->do_ToolTypes, (CONST_STRPTR)"DOCK_DOT_STYLE");
    if (val) cfg->dock_dot_style = parse_name_idx((const char *)val, dot_names, 4, cfg->dock_dot_style);
    val = FindToolType((CONST_STRPTR *)dobj->do_ToolTypes, (CONST_STRPTR)"DOCK_SEP_STYLE");
    if (val) cfg->dock_sep_style = parse_name_idx((const char *)val, sep_names, MC_SEP_COUNT, cfg->dock_sep_style);
    val = FindToolType((CONST_STRPTR *)dobj->do_ToolTypes, (CONST_STRPTR)"DOCK_HIGHLIGHT");
    if (val) cfg->dock_highlight = parse_name_idx((const char *)val, hilite_names, 3, cfg->dock_highlight);

    val = FindToolType((CONST_STRPTR *)dobj->do_ToolTypes, (CONST_STRPTR)"PREVIEW_STYLE");
    if (val) {
        cfg->preview_style = (rt_stricmp((const char *)val, "LIST") == 0) ? MC_PREVIEW_LIST
                                                                        : MC_PREVIEW_THUMBS;
    }
}

void config_load_from_wb(McConfig *cfg, struct WBStartup *wb) {
    BPTR old_dir;
    struct DiskObject *dobj;
    if (!IconBase || !wb || wb->sm_NumArgs < 1) return;

    old_dir = CurrentDir(wb->sm_ArgList[0].wa_Lock);
    dobj = GetDiskObject((STRPTR)wb->sm_ArgList[0].wa_Name);
    if (dobj) {
        apply_disk_object(cfg, dobj);
        FreeDiskObject(dobj);
    }
    CurrentDir(old_dir);
}

/* Started from a Shell: the program icon's tool types are only defaults, so this
 * has to run before the saved preferences, as it does for a Workbench start. */
void config_load_cli_icon(McConfig *cfg) {
    char prog_name[128];

    if (IconBase && GetProgramName((STRPTR)prog_name, sizeof(prog_name))) {
        struct DiskObject *dobj = GetDiskObject((STRPTR)prog_name);
        if (dobj) {
            apply_disk_object(cfg, dobj);
            FreeDiskObject(dobj);
        }
    }
}

void config_load_from_cli(McConfig *cfg, char *preset, ULONG preset_max) {
    LONG args[30];
    struct RDArgs *rda;

    memset(args, 0, sizeof(args));
    rda = ReadArgs(
        (STRPTR)"CX_POPKEY/K,CX_PRIORITY/N/K,CX_POPUP/K,MODE/K,SNAPSHOTS/K,SHOW_BACKDROP/K,SHOW_DOCKS/K,IGNORE/K,DOCK/K,DOCK_POS/K,DOCK_ALIGN/K,DOCK_STYLE/K,DOCK_ICON_SIZE/N/K,DOCK_MC_ICON/K,DOCK_GROUP/K,EDGE_RAISE/K,DOCK_BG/K,DOCK_OPACITY/N/K,DOCK_COLOR/K,DOCK_LABELS/K,DOCK_TOOLTIP/K,DOCK_WALLPAPER/K,DOCK_LABEL_CUSTOM/K,DOCK_LABEL_COLOR/K,DOCK_LABEL_SHADOW/K,DOCK_SHADOW_COLOR/K,DOCK_FRAME/K,DOCK_TRANS_ICONS/K,DOCK_PADDING/N/K,PRESET/K",
        args,
        NULL
    );
    if (rda) {
        if (args[0]) rt_strncpy(cfg->popkey, (const char *)args[0], sizeof(cfg->popkey));
        if (args[1]) {
            cfg->priority = *(LONG *)args[1];
            if (cfg->priority < -128) cfg->priority = -128;
            if (cfg->priority > 127) cfg->priority = 127;
        }
        if (args[2]) cfg->popup = parse_bool((CONST_STRPTR)args[2], cfg->popup);
        if (args[3]) cfg->mode = parse_mode((CONST_STRPTR)args[3], cfg->mode);
        if (args[4]) cfg->snapshots = parse_bool((CONST_STRPTR)args[4], cfg->snapshots);
        if (args[5]) cfg->show_backdrop = parse_bool((CONST_STRPTR)args[5], cfg->show_backdrop);
        if (args[6]) cfg->show_docks = parse_bool((CONST_STRPTR)args[6], cfg->show_docks);
        if (args[7]) rt_strncpy(cfg->ignore_titles, (const char *)args[7], sizeof(cfg->ignore_titles));
        if (args[8]) cfg->dock_enabled = parse_bool((CONST_STRPTR)args[8], cfg->dock_enabled);
        if (args[9]) cfg->dock_pos = parse_dock_pos((CONST_STRPTR)args[9], cfg->dock_pos);
        if (args[10]) cfg->dock_align = parse_dock_align((CONST_STRPTR)args[10], cfg->dock_align);
        if (args[11]) cfg->dock_style = parse_dock_style((CONST_STRPTR)args[11], cfg->dock_style);
        if (args[12]) cfg->dock_icon_size = clamp_icon_size(*(LONG *)args[12]);
        if (args[13]) cfg->dock_mc_icon = parse_bool((CONST_STRPTR)args[13], cfg->dock_mc_icon);
        if (args[14]) cfg->dock_group = parse_bool((CONST_STRPTR)args[14], cfg->dock_group);
        if (args[15]) {
            cfg->edge_raise = parse_bool((CONST_STRPTR)args[15], cfg->edge_raise);
            cfg->dock_visibility = cfg->edge_raise ? MC_DOCK_VIS_EDGE_RAISE : MC_DOCK_VIS_NORMAL;
        }
        if (args[16]) cfg->dock_bg_mode = parse_bg_mode((CONST_STRPTR)args[16], cfg->dock_bg_mode);
        if (args[17]) {
            LONG op = *(LONG *)args[17];
            if (op < 0) op = 0;
            if (op > 100) op = 100;
            cfg->dock_bg_opacity = (UBYTE)op;
        }
        if (args[18]) parse_hex_color((const char *)args[18], cfg);
        if (args[19]) cfg->dock_show_labels = parse_bool((CONST_STRPTR)args[19], cfg->dock_show_labels);
        if (args[20]) cfg->dock_tooltip = parse_bool((CONST_STRPTR)args[20], cfg->dock_tooltip);
        if (args[21]) rt_strncpy(cfg->dock_bg_image, (const char *)args[21], sizeof(cfg->dock_bg_image));
        if (args[22]) cfg->dock_label_custom_color = parse_bool((CONST_STRPTR)args[22], cfg->dock_label_custom_color);
        if (args[23]) parse_hex_rgb((const char *)args[23], &cfg->dock_label_r, &cfg->dock_label_g, &cfg->dock_label_b);
        if (args[24]) cfg->dock_label_shadow = parse_bool((CONST_STRPTR)args[24], cfg->dock_label_shadow);
        if (args[25]) parse_hex_rgb((const char *)args[25], &cfg->dock_shadow_r, &cfg->dock_shadow_g, &cfg->dock_shadow_b);
        if (args[26]) cfg->dock_frame_style = parse_frame_style((CONST_STRPTR)args[26], cfg->dock_frame_style);
        if (args[27]) cfg->dock_transparent_icons = parse_bool((CONST_STRPTR)args[27], cfg->dock_transparent_icons);
        if (args[28]) cfg->dock_padding = clamp_dock_padding(*(LONG *)args[28]);
        if (args[29] && preset) rt_strncpy(preset, (const char *)args[29], preset_max);
        FreeArgs(rda);
    }
}

static void apply_lines(McConfig *cfg, const char *buf, LONG n);

static BOOL read_prefs_file(McConfig *cfg, CONST_STRPTR path) {
    struct Process *me = (struct Process *)FindTask(NULL);
    APTR old_win = me ? me->pr_WindowPtr : NULL;
    BPTR fh;
    static char buf[4096];
    LONG n;

    if (me) me->pr_WindowPtr = (APTR)-1L;
    fh = Open((STRPTR)path, MODE_OLDFILE);
    if (me) me->pr_WindowPtr = old_win;
    if (!fh) return FALSE;

    n = Read(fh, buf, sizeof(buf) - 1);
    Close(fh);
    if (n <= 0) return FALSE;
    buf[n] = '\0';
    apply_lines(cfg, buf, n);
    return TRUE;
}

/* The KEY=VALUE lines of a settings or preset file. */
static void apply_lines(McConfig *cfg, const char *buf, LONG n) {
    LONG i = 0;

    while (i < n) {
        char line[200];
        int li = 0;
        char *eq;
        while (i < n && buf[i] != '\n' && buf[i] != '\r') {
            if (li < (int)sizeof(line) - 1) line[li++] = buf[i];
            i++;
        }
        line[li] = '\0';
        while (i < n && (buf[i] == '\n' || buf[i] == '\r')) i++;
        if (line[0] == '\0' || line[0] == '#' || line[0] == ';') continue;

        eq = line;
        while (*eq && *eq != '=') eq++;
        if (*eq == '=') {
            *eq = '\0';
            apply_kv(cfg, line, eq + 1);
        }
    }
}

BOOL config_apply_preset(McConfig *cfg, const char *path) {
    return read_prefs_file(cfg, (CONST_STRPTR)path);
}

BOOL config_load_prefs(McConfig *cfg) {
    if (!cfg) return FALSE;
    if (read_prefs_file(cfg, (CONST_STRPTR)"ENV:Amigravity.prefs")) return TRUE;
    return read_prefs_file(cfg, (CONST_STRPTR)"ENVARC:Amigravity.prefs");
}

static void append_kv_str(char *dst, ULONG max_len, const char *k, const char *v) {
    rt_strcat_safe(dst, k, max_len);
    rt_strcat_safe(dst, "=", max_len);
    rt_strcat_safe(dst, v, max_len);
    rt_strcat_safe(dst, "\n", max_len);
}

static void append_kv_num(char *dst, ULONG max_len, const char *k, LONG v) {
    char num[16];
    rt_fmt_s32(num, v);
    append_kv_str(dst, max_len, k, num);
}

static BOOL write_prefs_file(CONST_STRPTR path, const char *data, ULONG len) {
    struct Process *me = (struct Process *)FindTask(NULL);
    APTR old_win = me ? me->pr_WindowPtr : NULL;
    BPTR fh;
    LONG written;

    if (me) me->pr_WindowPtr = (APTR)-1L;
    fh = Open((STRPTR)path, MODE_NEWFILE);
    if (me) me->pr_WindowPtr = old_win;
    if (!fh) return FALSE;

    written = Write(fh, (APTR)data, len);
    Close(fh);
    return (written == (LONG)len);
}

static const char *format_prefs(const McConfig *cfg) {
    static char out[3584];   /* must fit the 4096 bytes read back */
    const char *bg_name = "AUTO";
    const char *al_name = "CENTER";
    char hex[8];

    out[0] = '\0';

    append_kv_str(out, sizeof(out), "CX_POPKEY", cfg->popkey);
    append_kv_str(out, sizeof(out), "DOCK", cfg->dock_enabled ? "YES" : "NO");
    {
        const char *pos_name = "BOTTOM";
        if (cfg->dock_pos == MC_DOCK_RIGHT) pos_name = "RIGHT";
        else if (cfg->dock_pos == MC_DOCK_LEFT) pos_name = "LEFT";
        append_kv_str(out, sizeof(out), "DOCK_POS", pos_name);
    }
    if (cfg->dock_align == MC_ALIGN_START) al_name = "START";
    else if (cfg->dock_align == MC_ALIGN_END) al_name = "END";
    append_kv_str(out, sizeof(out), "DOCK_ALIGN", al_name);
    append_kv_str(out, sizeof(out), "DOCK_STYLE", (cfg->dock_style == MC_DOCK_TASKBAR) ? "TASKBAR" : "MACOS");
    append_kv_num(out, sizeof(out), "DOCK_ICON_SIZE", (LONG)cfg->dock_icon_size);
    append_kv_num(out, sizeof(out), "DOCK_PADDING", (LONG)cfg->dock_padding);
    append_kv_str(out, sizeof(out), "DOCK_MC_ICON", cfg->dock_mc_icon ? "YES" : "NO");
    append_kv_str(out, sizeof(out), "DOCK_GROUP", cfg->dock_group ? "YES" : "NO");
    append_kv_str(out, sizeof(out), "DOCK_WINDOWS",
                  cfg->dock_windows == MC_WINS_NONE ? "NONE"
                  : cfg->dock_windows == MC_WINS_PINNED ? "PINNED" : "ALL");
    append_kv_str(out, sizeof(out), "EDGE_RAISE", (cfg->dock_visibility == MC_DOCK_VIS_EDGE_RAISE) ? "YES" : "NO");
    {
        const char *vname = "EDGE";
        if (cfg->dock_visibility == MC_DOCK_VIS_NORMAL) vname = "NORMAL";
        else if (cfg->dock_visibility == MC_DOCK_VIS_ALWAYS_TOP) vname = "TOP";
        else if (cfg->dock_visibility == MC_DOCK_VIS_AUTOHIDE) vname = "AUTOHIDE";
        append_kv_str(out, sizeof(out), "DOCK_VISIBILITY", vname);
        append_kv_str(out, sizeof(out), "DOCK_SLIDE", slide_names[cfg->dock_slide & 3]);
    }
    append_kv_str(out, sizeof(out), "DOCK_LABELS", cfg->dock_show_labels ? "YES" : "NO");
    append_kv_str(out, sizeof(out), "DOCK_LABELS_HIDE_OVERLAP", cfg->dock_hide_labels_overlap ? "YES" : "NO");
    append_kv_str(out, sizeof(out), "DOCK_TOOLTIP", cfg->dock_tooltip ? "YES" : "NO");
    append_kv_str(out, sizeof(out), "DOCK_TRANS_ICONS", cfg->dock_transparent_icons ? "YES" : "NO");

    if (cfg->dock_bg_mode == MC_BG_TRANSPARENT) bg_name = "TRANSPARENT";
    else if (cfg->dock_bg_mode == MC_BG_GRAY) bg_name = "GRAY";
    else if (cfg->dock_bg_mode == MC_BG_DARK) bg_name = "DARK";
    else if (cfg->dock_bg_mode == MC_BG_CUSTOM) bg_name = "CUSTOM";
    else if (cfg->dock_bg_mode == MC_BG_WALLPAPER) bg_name = "WALLPAPER";
    else if (cfg->dock_bg_mode == MC_BG_SKIN) bg_name = "SKIN";
    append_kv_str(out, sizeof(out), "DOCK_BG", bg_name);
    {
        const char *fr_name = "MACOS";
        if (cfg->dock_frame_style == MC_FRAME_AMIGA_3D) fr_name = "AMIGA3D";
        else if (cfg->dock_frame_style == MC_FRAME_ROUND_3D) fr_name = "ROUND3D";
        else if (cfg->dock_frame_style == MC_FRAME_MUI_DBL) fr_name = "DOUBLE";
        else if (cfg->dock_frame_style == MC_FRAME_NONE) fr_name = "NONE";
        append_kv_str(out, sizeof(out), "DOCK_FRAME", fr_name);
    }
    append_kv_num(out, sizeof(out), "DOCK_OPACITY", (LONG)cfg->dock_bg_opacity);
    append_kv_num(out, sizeof(out), "MENU_OPACITY", (LONG)cfg->menu_opacity);
    append_kv_str(out, sizeof(out), "DOCK_RUN_ICON",
                  (cfg->dock_run_icon == MC_RUNICON_NONE) ? "NONE"
                  : (cfg->dock_run_icon == MC_RUNICON_ACTIVE) ? "ACTIVE" : "RUNNING");
    format_hex_color(hex, cfg->dock_bg_r, cfg->dock_bg_g, cfg->dock_bg_b);
    append_kv_str(out, sizeof(out), "DOCK_COLOR", hex);
    if (cfg->dock_bg_image[0]) {
        append_kv_str(out, sizeof(out), "DOCK_WALLPAPER", cfg->dock_bg_image);
    }
    append_kv_str(out, sizeof(out), "DOCK_LABEL_CUSTOM", cfg->dock_label_custom_color ? "YES" : "NO");
    format_hex_color(hex, cfg->dock_label_r, cfg->dock_label_g, cfg->dock_label_b);
    append_kv_str(out, sizeof(out), "DOCK_LABEL_COLOR", hex);
    append_kv_str(out, sizeof(out), "DOCK_LABEL_SHADOW", cfg->dock_label_shadow ? "YES" : "NO");
    format_hex_color(hex, cfg->dock_shadow_r, cfg->dock_shadow_g, cfg->dock_shadow_b);
    append_kv_str(out, sizeof(out), "DOCK_SHADOW_COLOR", hex);
    append_kv_str(out, sizeof(out), "MODE", (cfg->mode == MC_MODE_OVERVIEW) ? "OVERVIEW" : "THUMBNAILS");
    {
        const char *sb_name = "ONE";
        char icons[20];
        int i;
        if (cfg->screenbar_mode == MC_SCRBAR_OFF) sb_name = "OFF";
        else if (cfg->screenbar_icons == (MC_BAR_THUMBS | MC_BAR_MAP)) sb_name = "TWO";
        append_kv_str(out, sizeof(out), "SCREENBAR", sb_name);
        icons[0] = '\0';
        for (i = 0; i < 3; i++) {
            if (!(cfg->screenbar_icons & (1 << i))) continue;
            if (icons[0]) rt_strcat_safe(icons, ",", sizeof(icons));
            rt_strcat_safe(icons, bar_icon_names[i], sizeof(icons));
        }
        /* after SCREENBAR, which sets the buttons too */
        append_kv_str(out, sizeof(out), "SCREENBAR_ICONS", icons[0] ? icons : "none");
    }
    append_kv_num(out, sizeof(out), "SCREENBAR_OFFSET", (LONG)cfg->screenbar_offset);
    {
        const char *hp_name = "BOTH";
        if (cfg->dock_hover_preview == MC_HOVER_OFF) hp_name = "OFF";
        else if (cfg->dock_hover_preview == MC_HOVER_TASKBAR) hp_name = "TASKBAR";
        append_kv_str(out, sizeof(out), "DOCK_HOVER_PREVIEW", hp_name);
    }
    append_kv_str(out, sizeof(out), "PREVIEW_STYLE", cfg->preview_style == MC_PREVIEW_LIST ? "LIST" : "THUMBS");
    append_kv_str(out, sizeof(out), "PREVIEW_CUSTOM", cfg->preview_custom_color ? "YES" : "NO");
    format_hex_color(hex, cfg->preview_bg_r, cfg->preview_bg_g, cfg->preview_bg_b);
    append_kv_str(out, sizeof(out), "PREVIEW_BG", hex);
    format_hex_color(hex, cfg->preview_text_r, cfg->preview_text_g, cfg->preview_text_b);
    append_kv_str(out, sizeof(out), "PREVIEW_TEXT", hex);
    format_hex_color(hex, cfg->preview_hi_r, cfg->preview_hi_g, cfg->preview_hi_b);
    append_kv_str(out, sizeof(out), "PREVIEW_HILITE", hex);

    append_kv_str(out, sizeof(out), "SCREENS", cfg->all_screens ? "ALL" : "WORKBENCH");
    append_kv_str(out, sizeof(out), "OPS_REFRESH", cfg->ops_refresh ? "YES" : "NO");
    append_kv_str(out, sizeof(out), "DOCK_DOT_STYLE", dot_names[cfg->dock_dot_style & 3]);
    append_kv_str(out, sizeof(out), "DOCK_SEP_IMAGE", cfg->dock_sep_image);
    append_kv_str(out, sizeof(out), "SCREENBAR_HIDE", cfg->screenbar_hide);
    append_kv_str(out, sizeof(out), "SCREENBAR_LOOK", cfg->screenbar_plain ? "SYMBOLS" : "SYSTEM");
    append_kv_str(out, sizeof(out), "SCREENBAR_IMAGE_OPS", cfg->bar_image[0]);
    append_kv_str(out, sizeof(out), "SCREENBAR_IMAGE_THUMBS", cfg->bar_image[1]);
    append_kv_str(out, sizeof(out), "SCREENBAR_IMAGE_MAP", cfg->bar_image[2]);
    append_kv_num(out, sizeof(out), "DOCK_TILE_PADDING", (LONG)cfg->dock_tile_pad);
    append_kv_num(out, sizeof(out), "DOCK_SPACING", (LONG)cfg->dock_spacing);
    append_kv_num(out, sizeof(out), "DOCK_SKIN_LIFT", (LONG)cfg->dock_skin_lift);
    append_kv_str(out, sizeof(out), "DOCK_FOLD", cfg->dock_fold ? "YES" : "NO");
    append_kv_str(out, sizeof(out), "FAST_DRAWING", cfg->fast_draw ? "YES" : "NO");
    append_kv_str(out, sizeof(out), "UPDATE_CHECK", cfg->update_auto ? "YES" : "NO");
    append_kv_str(out, sizeof(out), "DOCK_LAUNCH_CLOCK", cfg->dock_launch_clock ? "YES" : "NO");
    append_kv_str(out, sizeof(out), "DOCK_HIGHLIGHT", hilite_names[cfg->dock_highlight < 3 ? cfg->dock_highlight : 0]);
    append_kv_str(out, sizeof(out), "DOCK_SEP_STYLE", sep_names[cfg->dock_sep_style < MC_SEP_COUNT ? cfg->dock_sep_style : 0]);
    format_hex_color(hex, cfg->dot_act_r, cfg->dot_act_g, cfg->dot_act_b);
    append_kv_str(out, sizeof(out), "DOCK_DOT_COLOR_ACTIVE", hex);
    format_hex_color(hex, cfg->dot_run_r, cfg->dot_run_g, cfg->dot_run_b);
    append_kv_str(out, sizeof(out), "DOCK_DOT_COLOR", hex);

    return out;
}

BOOL config_save_file(const McConfig *cfg, const char *path) {
    const char *s = format_prefs(cfg);
    return write_prefs_file((CONST_STRPTR)path, s, rt_strlen(s));
}

/* The keys a style carries: how the Dock looks, not where it is or what it does. */
static const char *const style_keys[] = {
    "DOCK_STYLE", "DOCK_ICON_SIZE", "DOCK_PADDING", "DOCK_TILE_PADDING", "DOCK_SPACING", "DOCK_SKIN_LIFT",
    "DOCK_LABELS", "DOCK_LABELS_HIDE_OVERLAP",
    "DOCK_TRANS_ICONS", "DOCK_BG", "DOCK_FRAME", "DOCK_OPACITY", "DOCK_COLOR", "DOCK_WALLPAPER",
    "DOCK_LABEL_CUSTOM", "DOCK_LABEL_COLOR", "DOCK_LABEL_SHADOW", "DOCK_SHADOW_COLOR",
    "DOCK_HIGHLIGHT", "DOCK_DOT_STYLE", "DOCK_DOT_COLOR_ACTIVE", "DOCK_DOT_COLOR",
    "DOCK_SEP_STYLE", "DOCK_SEP_IMAGE", "MENU_OPACITY", "PREVIEW_CUSTOM", "PREVIEW_BG",
    "PREVIEW_TEXT", "PREVIEW_HILITE", NULL
};

/* The style lines of cfg, as they go into a preset file. */
static const char *format_style(const McConfig *cfg) {
    static char out[1536];
    const char *s = format_prefs(cfg);

    rt_strncpy(out, "# Amigravity preset\n", sizeof(out));
    while (*s) {
        char line[200];
        const char *const *key;
        ULONG n = 0, k = 0;

        while (*s && *s != '\n') {
            if (n < sizeof(line) - 2) line[n++] = *s;
            s++;
        }
        if (*s) s++;
        line[n] = '\0';
        while (line[k] && line[k] != '=') k++;
        if (!line[k]) continue;
        line[k] = '\0';
        for (key = style_keys; *key && rt_stricmp(line, *key) != 0; key++) { }
        if (!*key) continue;
        line[k] = '=';
        line[n] = '\n';
        line[n + 1] = '\0';
        rt_strcat_safe(out, line, sizeof(out));
    }
    return out;
}

BOOL config_save_style(const McConfig *cfg, const char *path) {
    const char *s = format_style(cfg);
    return write_prefs_file((CONST_STRPTR)path, s, rt_strlen(s));
}

void config_copy_style(McConfig *dst, const McConfig *src) {
    const char *s = format_style(src);
    /* empty paths are not written out */
    dst->dock_bg_image[0] = '\0';
    dst->dock_sep_image[0] = '\0';
    apply_lines(dst, s, (LONG)rt_strlen(s));
}

void config_keep_mc_icon(const McConfig *cfg) {
    static McConfig kept;

    config_save_file(cfg, "ENV:Amigravity.prefs");
    config_init_defaults(&kept);
    if (!config_apply_preset(&kept, "ENVARC:Amigravity.prefs")) kept = *cfg;
    kept.dock_mc_icon = TRUE;
    config_save_file(&kept, "ENVARC:Amigravity.prefs");
}

BOOL config_save_prefs(const McConfig *cfg, BOOL permanent) {
    BOOL ok;

    if (!cfg) return FALSE;
    ok = config_save_file(cfg, "ENV:Amigravity.prefs");
    if (permanent) ok = config_save_file(cfg, "ENVARC:Amigravity.prefs") && ok;
    return ok;
}
