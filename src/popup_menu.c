#include "popup_menu.h"
#include "mc_locale.h"
#include "gfx_scale.h"
#include "amiga_rt.h"
#include "perf.h"

#include <proto/exec.h>
#include <proto/intuition.h>
#include <proto/graphics.h>
#include <exec/memory.h>
#include <intuition/intuitionbase.h>
#include <utility/tagitem.h>
#include <graphics/layers.h>
#include <graphics/view.h>

extern struct ExecBase *SysBase;
extern struct IntuitionBase *IntuitionBase;
extern struct GfxBase *GfxBase;

#define PM_PAD_TOP    3
#define PM_PAD_SIDE   4
#define PM_CHECK_COL  18

void popup_menu_init(McPopupMenu *pm) {
    memset(pm, 0, sizeof(*pm));
    pm->hover_idx = -1;
    pm->target_dock_idx = -1;
}

void popup_menu_shutdown(McPopupMenu *pm) {
    popup_menu_close(pm);
}

static void pm_add(McPopupMenu *pm, UBYTE action, const char *label) {
    McPopupEntry *e;
    if (pm->count >= MC_MAX_PM_ITEMS) return;
    e = &pm->items[pm->count++];
    memset(e, 0, sizeof(*e));
    e->action = action;
    rt_strncpy(e->label, label, sizeof(e->label));
}

static void pm_add_check(McPopupMenu *pm, UBYTE action, BOOL on, const char *label) {
    McPopupEntry *e;
    if (pm->count >= MC_MAX_PM_ITEMS) return;
    e = &pm->items[pm->count++];
    memset(e, 0, sizeof(*e));
    e->action = action;
    e->is_checkable = TRUE;
    e->checked = on;
    rt_strncpy(e->label, label, sizeof(e->label));
}

static void pm_add_sep(McPopupMenu *pm) {
    McPopupEntry *e;
    if (pm->count >= MC_MAX_PM_ITEMS) return;
    e = &pm->items[pm->count++];
    memset(e, 0, sizeof(*e));
    e->is_sep = TRUE;
}

static void pm_bevel(struct RastPort *rp, WORD x0, WORD y0, WORD x1, WORD y1,
                     ULONG tl, ULONG br) {
    if (x1 <= x0 || y1 <= y0) return;
    SetAPen(rp, tl);
    Move(rp, x0, y1);
    Draw(rp, x0, y0);
    Draw(rp, x1, y0);
    SetAPen(rp, br);
    Move(rp, x1, (WORD)(y0 + 1));
    Draw(rp, x1, y1);
    Draw(rp, (WORD)(x0 + 1), y1);
}

static void pm_draw_checkmark(struct RastPort *rp, WORD x, WORD y, WORD h,
                              BOOL checked, ULONG fg, ULONG shine, ULONG shadow) {
    WORD sz = (h >= 14) ? 10 : (WORD)(h - 3);
    WORD bx = (WORD)(x + 2);
    WORD by;
    WORD bx1, by1;

    if (sz < 7) sz = 7;
    by = (WORD)(y + (h - sz) / 2);
    bx1 = (WORD)(bx + sz);
    by1 = (WORD)(by + sz - 1);

    pm_bevel(rp, bx, by, bx1, by1, shadow, shine);
    if (checked) {
        SetAPen(rp, fg);
        /* Crisp 2px Amiga checkmark inside recessed box */
        Move(rp, (WORD)(bx + 2), (WORD)(by + sz / 2 - 1));
        Draw(rp, (WORD)(bx + sz / 2 - 1), (WORD)(by1 - 2));
        Draw(rp, (WORD)(bx1 - 2), (WORD)(by + 2));
        if (sz >= 9) {
            Move(rp, (WORD)(bx + 2), (WORD)(by + sz / 2));
            Draw(rp, (WORD)(bx + sz / 2 - 1), (WORD)(by1 - 1));
            Draw(rp, (WORD)(bx1 - 2), (WORD)(by + 3));
        }
    }
}

static void pm_free_glass(McPopupMenu *pm) {
    if (pm->glass_bg) { FreeVec(pm->glass_bg); pm->glass_bg = NULL; }
    if (pm->glass_hi) { FreeVec(pm->glass_hi); pm->glass_hi = NULL; }
}

static void pm_mix(UBYTE *out, const UBYTE *under, ULONG pixels, struct Screen *scr,
                   ULONG pen, ULONG opacity) {
    static UBYTE mix[3][256];    /* every value a colour can have, mixed once */
    ULONG table[3];
    ULONG rest = 100 - opacity, i;
    ULONG r, g, b;

    GetRGB32(scr->ViewPort.ColorMap, pen, 1, table);
    r = (table[0] >> 24) * opacity;
    g = (table[1] >> 24) * opacity;
    b = (table[2] >> 24) * opacity;
    for (i = 0; i < 256; i++) {
        mix[0][i] = (UBYTE)((i * rest + r) / 100);
        mix[1][i] = (UBYTE)((i * rest + g) / 100);
        mix[2][i] = (UBYTE)((i * rest + b) / 100);
    }
    for (i = 0; i < pixels; i++, out += 3, under += 3) {
        out[0] = mix[0][under[0]];
        out[1] = mix[1][under[1]];
        out[2] = mix[2][under[2]];
    }
}

/* Must run before the menu window opens: it reads what the menu will cover. */
static void pm_make_glass(McPopupMenu *pm, struct Screen *scr, WORD x, WORD y,
                          WORD w, WORD h, ULONG opacity) {
    ULONG pixels = (ULONG)w * (ULONG)h;
    UBYTE *under;

    pm_free_glass(pm);
    if (opacity >= 100 || !gfx_is_rtg_truecolor(scr->RastPort.BitMap)) return;
    under = (UBYTE *)AllocVec(pixels * 3, MEMF_PUBLIC);
    pm->glass_bg = (UBYTE *)AllocVec(pixels * 3, MEMF_PUBLIC);
    pm->glass_hi = (UBYTE *)AllocVec(pixels * 3, MEMF_PUBLIC);
    if (under && pm->glass_bg && pm->glass_hi) {
        gfx_read_rgb(under, (UWORD)((ULONG)w * 3UL), &scr->RastPort,
                     (UWORD)x, (UWORD)y, (UWORD)w, (UWORD)h);
        pm_mix(pm->glass_bg, under, pixels, scr, pm->pen_bg, opacity);
        /* the title and the chosen row stay denser, so their text reads well */
        pm_mix(pm->glass_hi, under, pixels, scr, pm->pen_fill, (opacity + 100) / 2);
        pm->glass_w = w;
        pm->glass_h = h;
    } else {
        pm_free_glass(pm);
    }
    if (under) FreeVec(under);
}

/* Fills a rectangle of the menu from one of the two mixed pictures. */
static void pm_glass_rect(McPopupMenu *pm, const UBYTE *glass, WORD x0, WORD y0, WORD x1, WORD y1) {
    if (x1 < x0 || y1 < y0 || x1 >= pm->glass_w || y1 >= pm->glass_h) return;
    gfx_write_rgb((APTR)(glass + ((ULONG)y0 * pm->glass_w + x0) * 3UL),
                  (UWORD)((ULONG)pm->glass_w * 3UL), pm->win->RPort,
                  (UWORD)x0, (UWORD)y0, (UWORD)(x1 - x0 + 1), (UWORD)(y1 - y0 + 1));
}

static BOOL pm_has_checks(const McPopupMenu *pm) {
    int i;
    for (i = 0; i < pm->count; i++) {
        if (pm->items[i].is_checkable) return TRUE;
    }
    return FALSE;
}

static WORD pm_text_off(const McPopupMenu *pm) {
    return pm_has_checks(pm) ? (WORD)(PM_CHECK_COL + 2) : (WORD)6;
}

static WORD pm_col_height(const McPopupMenu *pm, int c) {
    WORD h = 0;
    int i;
    for (i = pm->col_split[c]; i < pm->col_split[c + 1]; i++) {
        h = (WORD)(h + (pm->items[i].is_sep ? pm->sep_h : pm->row_h));
    }
    return h;
}

static void pm_compute_splits(McPopupMenu *pm, int cols) {
    int c;
    pm->cols = cols;
    pm->col_split[0] = 0;
    pm->col_split[cols] = pm->count;
    if (cols == 1) return;

    for (c = 1; c < cols; c++) {
        int start = pm->col_split[c - 1];
        int target = (pm->count * c) / cols;
        int best = target;
        /* Nudge split onto a nearby separator if one is close */
        if (target > start + 2 && target < pm->count - 2) {
            int d;
            for (d = 0; d <= 2; d++) {
                if (target + d < pm->count - 1 && pm->items[target + d].is_sep) {
                    best = target + d + 1;
                    break;
                }
                if (target - d > start + 1 && pm->items[target - d].is_sep) {
                    best = target - d + 1;
                    break;
                }
            }
        }
        if (best <= start) best = start + 1;
        if (best >= pm->count) best = pm->count - 1;
        pm->col_split[c] = best;
    }
}

static void pm_item_rect(const McPopupMenu *pm, int idx, WORD *ox0, WORD *oy0, WORD *ox1, WORD *oy1) {
    int c = 0, i;
    WORD x0, x1, y;
    for (c = 0; c < pm->cols; c++) {
        if (idx >= pm->col_split[c] && idx < pm->col_split[c + 1]) break;
    }
    if (c >= pm->cols) c = pm->cols - 1;
    x0 = (WORD)(PM_PAD_SIDE + c * pm->col_w);
    x1 = (WORD)(x0 + pm->col_w - (c + 1 < pm->cols ? 4 : 1));
    if (pm->cols == 1) {
        x0 = PM_PAD_SIDE;
        x1 = (WORD)(pm->win->Width - PM_PAD_SIDE - 1);
    }
    y = (WORD)(PM_PAD_TOP + pm->hdr_h + 2);
    for (i = pm->col_split[c]; i < idx; i++) {
        y = (WORD)(y + (pm->items[i].is_sep ? pm->sep_h : pm->row_h));
    }
    *ox0 = x0;
    *oy0 = y;
    *ox1 = x1;
    *oy1 = (WORD)(y + (pm->items[idx].is_sep ? pm->sep_h : pm->row_h) - 1);
}

/* One selectable row. Moving the pointer only changes two rows, so only
 * those are repainted: repainting the whole menu made it flicker. */
static void pm_draw_row(McPopupMenu *pm, int i) {
    struct RastPort *rp = pm->win->RPort;
    const McPopupEntry *e = &pm->items[i];
    BOOL hi = (i == pm->hover_idx);
    WORD x0, y0, x1, y1, base_y, tx, avail_w;
    ULONG len = rt_strlen(e->label);
    ULONG fg = hi ? pm->pen_filltext : pm->pen_text;

    pm_item_rect(pm, i, &x0, &y0, &x1, &y1);
    base_y = (WORD)(y0 + (pm->row_h - rp->TxHeight) / 2 + rp->TxBaseline);
    if (base_y > y1 - 1) base_y = (WORD)(y1 - 1);
    tx = (WORD)(x0 + pm_text_off(pm));
    avail_w = (WORD)(x1 - tx - 2);

    if (pm->glass_bg) {
        pm_glass_rect(pm, hi ? pm->glass_hi : pm->glass_bg, x0, y0, x1, y1);
    } else {
        SetAPen(rp, hi ? pm->pen_fill : pm->pen_bg);
        RectFill(rp, x0, y0, x1, y1);
    }
    if (hi) {
        pm_bevel(rp, x0, y0, x1, y1, pm->pen_shine, pm->pen_shadow);
    }
    if (e->is_checkable) {
        pm_draw_checkmark(rp, (WORD)(x0 + 2), y0, pm->row_h,
                          e->checked, fg, pm->pen_shine, pm->pen_shadow);
    }
    SetAPen(rp, fg);
    SetDrMd(rp, JAM1);
    if (avail_w > 4) {
        while (len > 0 && TextLength(rp, (CONST_STRPTR)e->label, len) > avail_w) len--;
        Move(rp, tx, base_y);
        Text(rp, (CONST_STRPTR)e->label, len);
    }
}

static void pm_set_hover(McPopupMenu *pm, int row) {
    int old = pm->hover_idx;
    if (old == row) return;
    pm->hover_idx = row;
    if (old >= 0 && old < pm->count && !pm->items[old].is_sep) pm_draw_row(pm, old);
    if (row >= 0 && row < pm->count && !pm->items[row].is_sep) pm_draw_row(pm, row);
}

static void pm_render(McPopupMenu *pm) {
    struct RastPort *rp;
    WORD W, H;
    int i, c;

    if (!pm->is_open || !pm->win) return;
    rp = pm->win->RPort;
    W = pm->win->Width;
    H = pm->win->Height;

    /* Flat panel with a single one-pixel raised edge, like the list and tooltip popups */
    if (pm->glass_bg) {
        pm_glass_rect(pm, pm->glass_bg, 0, 0, (WORD)(W - 1), (WORD)(H - 1));
    } else {
        SetAPen(rp, pm->pen_bg);
        RectFill(rp, 0, 0, (WORD)(W - 1), (WORD)(H - 1));
    }
    pm_bevel(rp, 0, 0, (WORD)(W - 1), (WORD)(H - 1), pm->pen_shine, pm->pen_shadow);

    /* Title bar (Intuition/AmigaOS context header) */
    if (pm->glass_bg) {
        pm_glass_rect(pm, pm->glass_hi, 1, 1, (WORD)(W - 2), (WORD)(3 + pm->hdr_h - 3));
    } else {
        SetAPen(rp, pm->pen_fill);
        RectFill(rp, 1, 1, (WORD)(W - 2), (WORD)(3 + pm->hdr_h - 3));
    }
    SetAPen(rp, pm->pen_filltext);
    SetDrMd(rp, JAM1);
    Move(rp, (WORD)(PM_PAD_SIDE + 5), (WORD)(4 + (pm->hdr_h - 2 - rp->TxHeight) / 2 + rp->TxBaseline));
    Text(rp, (CONST_STRPTR)pm->title, rt_strlen(pm->title));
    SetAPen(rp, pm->pen_shadow);
    Move(rp, 1, (WORD)(3 + pm->hdr_h - 2));
    Draw(rp, (WORD)(W - 2), (WORD)(3 + pm->hdr_h - 2));
    SetAPen(rp, pm->pen_shine);
    Move(rp, 1, (WORD)(3 + pm->hdr_h - 1));
    Draw(rp, (WORD)(W - 2), (WORD)(3 + pm->hdr_h - 1));

    /* Vertical etched dividers between columns when compact multi-column mode is active */
    for (c = 1; c < pm->cols; c++) {
        WORD dx = (WORD)(PM_PAD_SIDE + c * pm->col_w - 2);
        WORD dy0 = (WORD)(PM_PAD_TOP + pm->hdr_h + 2);
        WORD dy1 = (WORD)(H - 5);
        SetAPen(rp, pm->pen_shadow);
        Move(rp, dx, dy0);
        Draw(rp, dx, dy1);
        SetAPen(rp, pm->pen_shine);
        Move(rp, (WORD)(dx + 1), dy0);
        Draw(rp, (WORD)(dx + 1), dy1);
    }

    for (i = 0; i < pm->count; i++) {
        WORD x0, y0, x1, y1;
        pm_item_rect(pm, i, &x0, &y0, &x1, &y1);
        if (pm->items[i].is_sep) {
            WORD sy = (WORD)(y0 + pm->sep_h / 2);
            /* skip separator right at top or bottom of a column */
            BOOL skip = FALSE;
            for (c = 0; c <= pm->cols; c++) {
                if (i == pm->col_split[c] || i + 1 == pm->col_split[c]) { skip = TRUE; break; }
            }
            if (!skip) {
                SetAPen(rp, pm->pen_shadow);
                Move(rp, (WORD)(x0 + 2), sy);
                Draw(rp, (WORD)(x1 - 2), sy);
                SetAPen(rp, pm->pen_shine);
                Move(rp, (WORD)(x0 + 2), (WORD)(sy + 1));
                Draw(rp, (WORD)(x1 - 2), (WORD)(sy + 1));
            }
        } else {
            pm_draw_row(pm, i);
        }
    }
}

static int pm_hit_row(McPopupMenu *pm, WORD mx, WORD my) {
    int i;
    if (my < PM_PAD_TOP + pm->hdr_h + 2 || my >= pm->win->Height - 2) return -1;
    for (i = 0; i < pm->count; i++) {
        WORD x0, y0, x1, y1;
        if (pm->items[i].is_sep) continue;
        pm_item_rect(pm, i, &x0, &y0, &x1, &y1);
        if (mx >= x0 && mx <= x1 && my >= y0 && my <= y1) return i;
    }
    return -1;
}

BOOL popup_menu_open(McPopupMenu *pm, struct Screen *scr, WORD sx, WORD sy,
                     const McConfig *cfg, const McPopupContext *ctx) {
    struct TagItem tags[13];
    struct TextFont *font;
    struct RastPort meas_rp;
    WORD tx_h, max_w = 188;
    WORD mw, mh, wx, wy;
    BOOL any_checks = FALSE;
    int i;

    popup_menu_close(pm);
    if (!scr || !cfg) return FALSE;

    pm->scr = scr;
    pm->dri = GetScreenDrawInfo(scr);
    pm->pen_bg = 0;
    pm->pen_shadow = 1;
    pm->pen_shine = 2;
    pm->pen_text = 1;
    pm->pen_fill = 3;
    pm->pen_filltext = 2;
    if (pm->dri && pm->dri->dri_NumPens > 0) {
        if (pm->dri->dri_NumPens > BACKGROUNDPEN) pm->pen_bg       = pm->dri->dri_Pens[BACKGROUNDPEN];
        if (pm->dri->dri_NumPens > SHADOWPEN)     pm->pen_shadow   = pm->dri->dri_Pens[SHADOWPEN];
        if (pm->dri->dri_NumPens > SHINEPEN)      pm->pen_shine    = pm->dri->dri_Pens[SHINEPEN];
        if (pm->dri->dri_NumPens > TEXTPEN)       pm->pen_text     = pm->dri->dri_Pens[TEXTPEN];
        if (pm->dri->dri_NumPens > FILLPEN)       pm->pen_fill     = pm->dri->dri_Pens[FILLPEN];
        if (pm->dri->dri_NumPens > FILLTEXTPEN)   pm->pen_filltext = pm->dri->dri_Pens[FILLTEXTPEN];
    }

    pm->count = 0;
    pm->hover_idx = -1;
    pm->target_dock_idx = (ctx && ctx->has_item) ? ctx->dock_idx : -1;

    if (ctx && ctx->has_item && ctx->item_name && ctx->item_name[0]) {
        rt_strncpy(pm->title, ctx->item_name, sizeof(pm->title));
    } else if (ctx && ctx->is_screenbar) {
        rt_strncpy(pm->title, "Amigravity", sizeof(pm->title));
    } else if (ctx && ctx->dock_extra && ctx->dock_title) {
        rt_strncpy(pm->title, ctx->dock_title, sizeof(pm->title));
    } else {
        rt_strncpy(pm->title, "Amigravity Dock", sizeof(pm->title));
    }

    if (ctx && ctx->in_group) {
        if (ctx->dock_idx >= 0) {
            pm_add(pm, PM_ACT_SUB_LAUNCH, mc_str(MC_MSG_PM_LAUNCH));
            pm_add(pm, PM_ACT_SUB_REMOVE, mc_str(MC_MSG_PM_SUB_REMOVE));
            pm_add_sep(pm);
        }
        pm_add(pm, PM_ACT_SUB_EDIT, mc_str(MC_MSG_PM_GROUP_EDIT));
        pm_add(pm, PM_ACT_SUB_CLOSE, mc_str(MC_MSG_PM_SUB_CLOSE));
    } else if (ctx && ctx->has_item) {
        if (ctx->is_mc_icon) {
            pm_add(pm, PM_ACT_OPEN_MC, mc_str(MC_MSG_PM_OPEN_MC));
            pm_add(pm, PM_ACT_ITEM_MOVE, mc_str(MC_MSG_PM_MOVE_ICON));
            pm_add(pm, PM_ACT_TOGGLE_MC_ICON, mc_str(MC_MSG_PM_REMOVE_DOCK));
            pm_add(pm, PM_ACT_ADD_SEPARATOR, mc_str(MC_MSG_PM_SEP_AFTER));
        } else if (ctx->is_separator) {
            pm_add(pm, PM_ACT_ITEM_MOVE, mc_str(MC_MSG_PM_SEP_MOVE));
            pm_add(pm, PM_ACT_ITEM_PIN_UNPIN, mc_str(MC_MSG_PM_SEP_REMOVE));
        } else if (ctx->is_subdock) {
            pm_add(pm, PM_ACT_ITEM_FRONT, mc_str(MC_MSG_PM_OPEN_CLOSE));
            pm_add(pm, PM_ACT_SUBDOCK_EDIT, mc_str(MC_MSG_PM_GROUP_EDIT));
            pm_add(pm, PM_ACT_ITEM_MOVE, mc_str(MC_MSG_PM_MOVE_ICON_K));
            pm_add(pm, PM_ACT_ITEM_PIN_UNPIN, mc_str(MC_MSG_PM_DEL_SUBDOCK));
            pm_add(pm, PM_ACT_ADD_SEPARATOR, mc_str(MC_MSG_PM_SEP_AFTER));
        } else {
            if (ctx->item_plug && ctx->item_plug->count) {
                int i;
                for (i = 0; i < ctx->item_plug->count; i++) {
                    if (ctx->item_plug->item[i].check) {
                        pm_add_check(pm, (UBYTE)(PM_ACT_PLUG_FIRST + i), ctx->item_plug->item[i].checked,
                                     ctx->item_plug->item[i].label);
                    } else {
                        pm_add(pm, (UBYTE)(PM_ACT_PLUG_FIRST + i), ctx->item_plug->item[i].label);
                    }
                }
                pm_add_sep(pm);
            }
            if (ctx->item_action) {
                pm_add(pm, PM_ACT_ITEM_CUSTOM, ctx->item_action);
                pm_add_sep(pm);
            }
            pm_add(pm, PM_ACT_ITEM_FRONT, ctx->item_hidden ? mc_str(MC_MSG_PM_RESTORE)
                                             : ctx->item_running ? mc_str(MC_MSG_PM_TO_FRONT)
                                                                 : mc_str(MC_MSG_PM_LAUNCH));
            if (ctx->item_running) {
                pm_add(pm, PM_ACT_ITEM_BACK, mc_str(MC_MSG_PM_MINIMIZE));
            }
            if (ctx->item_can_iconify) {
                pm_add(pm, PM_ACT_ITEM_ICONIFY, mc_str(MC_MSG_PM_ICONIFY));
            }
            if (ctx->item_has_info) {
                pm_add(pm, PM_ACT_ITEM_INFO, mc_str(MC_MSG_PM_INFO));
            }
            if (ctx->item_pinned && ctx->item_is_folder) {
                pm_add_check(pm, PM_ACT_FOLDER_MODE, ctx->item_folder_list, mc_str(MC_MSG_PM_FOLDER_LIST));
            }
            if (ctx->item_can_edit) {
                pm_add(pm, PM_ACT_ITEM_EDIT, mc_str(MC_MSG_PM_EDIT_ITEM));
            }
            if (ctx->item_pinned) {
                pm_add(pm, PM_ACT_ITEM_MOVE, mc_str(MC_MSG_PM_MOVE_ICON_K));
                pm_add(pm, PM_ACT_ITEM_PIN_UNPIN, mc_str(MC_MSG_PM_REMOVE_DOCK));
                pm_add(pm, PM_ACT_ADD_SEPARATOR, mc_str(MC_MSG_PM_SEP_AFTER));
            } else if (ctx->item_can_pin) {
                pm_add(pm, PM_ACT_ITEM_PIN_UNPIN, mc_str(MC_MSG_PM_KEEP_DOCK));
            }
            if (ctx->item_has_windows) {
                pm_add_sep(pm);
                pm_add_check(pm, PM_ACT_ITEM_GROUP, ctx->item_group_rule == 1, mc_str(MC_MSG_PM_APP_GROUP));
                pm_add_check(pm, PM_ACT_ITEM_SPLIT, ctx->item_group_rule == 0, mc_str(MC_MSG_PM_APP_SPLIT));
            }
            if (ctx->item_can_quit) {
                pm_add_sep(pm);
                pm_add(pm, PM_ACT_ITEM_QUIT,
                       ctx->item_is_wb ? mc_str(MC_MSG_PM_CLOSE_WINS) : mc_str(MC_MSG_PM_END));
            }
            if (ctx->item_is_cx) {
                pm_add_sep(pm);
                if (ctx->item_cx_show_hide) {
                    pm_add(pm, PM_ACT_CX_SHOW, mc_str(MC_MSG_PM_CX_SHOW));
                    pm_add(pm, PM_ACT_CX_HIDE, mc_str(MC_MSG_PM_CX_HIDE));
                }
                pm_add_check(pm, PM_ACT_CX_TOGGLE, ctx->item_cx_active, mc_str(MC_MSG_PM_CX_ACTIVE));
            }
        }
        pm_add_sep(pm);
        /* an extra Dock is often all icons: its settings must be reachable from them */
        if (ctx->dock_extra) pm_add(pm, PM_ACT_EDIT_DOCK, mc_str(MC_MSG_PM_EDIT_DOCK));
        pm_add(pm, PM_ACT_REFRESH_BG, mc_str(MC_MSG_PM_REFRESH_BG));
        pm_add(pm, PM_ACT_OPEN_PREFS, mc_str(MC_MSG_PM_PREFS));
        if (ctx->is_mc_icon) pm_add(pm, PM_ACT_ABOUT, mc_str(MC_MSG_ABOUT));
    } else if (ctx && ctx->is_screenbar) {
        pm_add(pm, PM_ACT_OPEN_MC, mc_str(MC_MSG_PM_OPEN_MC));
        pm_add_check(pm, PM_ACT_SB_EXPOSE, (ctx->active_mode == MC_MODE_THUMBNAILS), mc_str(MC_MSG_PM_SB_EXPOSE));
        pm_add_check(pm, PM_ACT_SB_OVERVIEW, (ctx->active_mode == MC_MODE_OVERVIEW), mc_str(MC_MSG_PM_SB_OVERVIEW));
        pm_add_sep(pm);
        {
            int i;
            for (i = 0; i < ctx->bar_plug_count; i++) {
                char name[32];
                const char *label = name;
                rt_strncpy(name, ctx->bar_plug_name[i], sizeof(name));
                if (rt_strlen(name) > 6) name[rt_strlen(name) - 6] = '\0'; /* ".mcbar" */
                if (rt_stricmp(name, "clock") == 0) label = mc_str(MC_MSG_PM_BAR_CLOCK);
                else if (rt_stricmp(name, "memory") == 0) label = mc_str(MC_MSG_PM_BAR_MEMORY);
                pm_add_check(pm, (UBYTE)(PM_ACT_SB_PLUGIN + i), ctx->bar_plug_on[i], label);
            }
        }
        pm_add(pm, PM_ACT_TOGGLE_BAR, mc_str(MC_MSG_PM_HIDE_BAR));
        pm_add_sep(pm);
        pm_add_check(pm, PM_ACT_SB_TOGGLE_DOCK, ctx->dock_enabled, mc_str(MC_MSG_PM_SHOW_DOCK));
        pm_add(pm, PM_ACT_OPEN_PREFS, mc_str(MC_MSG_PM_PREFS));
        pm_add(pm, PM_ACT_ABOUT, mc_str(MC_MSG_ABOUT));
        pm_add(pm, PM_ACT_QUIT_APP, mc_str(MC_MSG_PM_QUIT));
    } else if (ctx && ctx->dock_extra) {
        pm_add(pm, PM_ACT_ADD_PROGRAM, mc_str(MC_MSG_PM_ADD_PROGRAM));
        pm_add(pm, PM_ACT_ADD_PLUGIN, mc_str(MC_MSG_PM_ADD_PLUGIN));
        pm_add(pm, PM_ACT_ADD_SEPARATOR, mc_str(MC_MSG_PM_SEP_ADD));
        pm_add(pm, PM_ACT_ADD_SUBDOCK, mc_str(MC_MSG_PM_ADD_SUBDOCK));
        pm_add_sep(pm);
        pm_add(pm, PM_ACT_EDIT_DOCK, mc_str(MC_MSG_PM_EDIT_DOCK));
        pm_add(pm, PM_ACT_MOVE_DOCK, mc_str(MC_MSG_PM_MOVE_DOCK));
        pm_add(pm, PM_ACT_NEW_DOCK, mc_str(MC_MSG_PM_NEW_DOCK));
        pm_add(pm, PM_ACT_REMOVE_DOCK, mc_str(MC_MSG_PM_REMOVE_THIS_DOCK));
        if (ctx && ctx->dock_removed) pm_add(pm, PM_ACT_RESTORE_DOCK, mc_str(MC_MSG_PM_RESTORE_DOCK));
        pm_add_sep(pm);
        pm_add(pm, PM_ACT_REFRESH_BG, mc_str(MC_MSG_PM_REFRESH_BG));
        pm_add(pm, PM_ACT_OPEN_PREFS, mc_str(MC_MSG_PM_PREFS));
        pm_add(pm, PM_ACT_ABOUT, mc_str(MC_MSG_ABOUT));
        pm_add(pm, PM_ACT_QUIT_APP, mc_str(MC_MSG_PM_QUIT));
    } else {
        pm_add(pm, PM_ACT_OPEN_MC, mc_str(MC_MSG_PM_OPEN_MC));
        pm_add(pm, PM_ACT_ADD_PROGRAM, mc_str(MC_MSG_PM_ADD_PROGRAM));
        pm_add(pm, PM_ACT_ADD_PLUGIN, mc_str(MC_MSG_PM_ADD_PLUGIN));
        pm_add(pm, PM_ACT_ADD_SEPARATOR, mc_str(MC_MSG_PM_SEP_ADD));
        pm_add(pm, PM_ACT_NEW_DOCK, mc_str(MC_MSG_PM_NEW_DOCK));
        if (ctx && ctx->dock_removed) pm_add(pm, PM_ACT_RESTORE_DOCK, mc_str(MC_MSG_PM_RESTORE_DOCK));
        pm_add(pm, PM_ACT_ADD_SUBDOCK, mc_str(MC_MSG_PM_ADD_SUBDOCK));
        pm_add_sep(pm);
        pm_add(pm, PM_ACT_TOGGLE_STYLE,
               (cfg->dock_style == MC_DOCK_MACOS) ? mc_str(MC_MSG_PM_STYLE_TASKBAR) : mc_str(MC_MSG_PM_STYLE_MACOS));
        pm_add(pm, PM_ACT_TOGGLE_POS,
               (cfg->dock_pos == MC_DOCK_BOTTOM) ? mc_str(MC_MSG_PM_POS_RIGHT)
               : (cfg->dock_pos == MC_DOCK_RIGHT) ? mc_str(MC_MSG_PM_POS_LEFT)
                                                  : mc_str(MC_MSG_PM_POS_BOTTOM));
        pm_add_check(pm, PM_ACT_TOGGLE_GROUP, cfg->dock_group, mc_str(MC_MSG_PM_GROUP_WINS));
        pm_add(pm, PM_ACT_TOGGLE_EDGE,
               (cfg->dock_visibility == MC_DOCK_VIS_ALWAYS_TOP) ? mc_str(MC_MSG_PM_VIS_TOP)
               : (cfg->dock_visibility == MC_DOCK_VIS_AUTOHIDE) ? mc_str(MC_MSG_PM_VIS_AUTOHIDE)
               : (cfg->dock_visibility == MC_DOCK_VIS_NORMAL)   ? mc_str(MC_MSG_PM_VIS_NORMAL)
                                                                : mc_str(MC_MSG_PM_EDGE_RAISE));
        pm_add_check(pm, PM_ACT_TOGGLE_LABELS, cfg->dock_show_labels, mc_str(MC_MSG_PM_SHOW_LABELS));
        pm_add_check(pm, PM_ACT_TOGGLE_TOOLTIP, cfg->dock_tooltip, mc_str(MC_MSG_PM_TOOLTIP));
        pm_add_check(pm, PM_ACT_TOGGLE_BAR, cfg->screenbar_mode != MC_SCRBAR_OFF, mc_str(MC_MSG_PM_BAR_ICONS));
        pm_add_check(pm, PM_ACT_TOGGLE_MC_ICON, cfg->dock_mc_icon, mc_str(MC_MSG_PM_OPS_ICON));
        pm_add_sep(pm);
        pm_add(pm, PM_ACT_REFRESH_BG, mc_str(MC_MSG_PM_REFRESH_BG));
        pm_add(pm, PM_ACT_OPEN_PREFS, mc_str(MC_MSG_PM_PREFS));
        pm_add(pm, PM_ACT_ABOUT, mc_str(MC_MSG_ABOUT));
        pm_add(pm, PM_ACT_HIDE_DOCK, mc_str(MC_MSG_PM_HIDE_DOCK));
        pm_add(pm, PM_ACT_QUIT_APP, mc_str(MC_MSG_PM_QUIT));
    }

    font = (pm->dri && pm->dri->dri_Font) ? pm->dri->dri_Font : scr->RastPort.Font;
    InitRastPort(&meas_rp);
    if (font) SetFont(&meas_rp, font);
    tx_h = font ? font->tf_YSize : 11;
    pm->hdr_h = (WORD)(tx_h + 6);
    if (pm->hdr_h < 16) pm->hdr_h = 16;
    pm->row_h = (WORD)(tx_h + 6);
    if (pm->row_h < 17) pm->row_h = 17;
    pm->sep_h = 6;
    pm_compute_splits(pm, 1);

    any_checks = pm_has_checks(pm);

    {
        WORD tw = (WORD)TextLength(&meas_rp, (CONST_STRPTR)pm->title, rt_strlen(pm->title));
        if (tw + 24 > max_w) max_w = (WORD)(tw + 24);
    }
    for (i = 0; i < pm->count; i++) {
        if (!pm->items[i].is_sep) {
            WORD tw = (WORD)TextLength(&meas_rp, (CONST_STRPTR)pm->items[i].label,
                                       rt_strlen(pm->items[i].label));
            WORD extra = any_checks ? (PM_PAD_SIDE * 2 + PM_CHECK_COL + 14) : (PM_PAD_SIDE * 2 + 18);
            if (tw + extra > max_w) max_w = (WORD)(tw + extra);
        }
    }

    {
        WORD max_h = (WORD)(scr->Height - 8);
        WORD col_h = pm_col_height(pm, 0);
        WORD base_chrome = (WORD)(PM_PAD_TOP + pm->hdr_h + 7);
        mh = (WORD)(base_chrome + col_h);

        /* Step 1: tighten row spacing on shorter screens before switching columns */
        if (mh > max_h) {
            pm->hdr_h = (WORD)(tx_h + 3);
            if (pm->hdr_h < 12) pm->hdr_h = 12;
            pm->row_h = (WORD)(tx_h + 3);
            if (pm->row_h < 12) pm->row_h = 12;
            pm->sep_h = 3;
            base_chrome = (WORD)(PM_PAD_TOP + pm->hdr_h + 6);
            mh = (WORD)(base_chrome + pm_col_height(pm, 0));
        }

        /* Step 2: if still taller than the screen (e.g. 640x256 / 640x200), use 2 columns */
        if (mh > max_h && pm->count >= 6) {
            int cols, c;
            for (cols = 2; cols <= 3; cols++) {
                WORD best_ch = 0;
                pm_compute_splits(pm, cols);
                for (c = 0; c < cols; c++) {
                    WORD ch = pm_col_height(pm, c);
                    if (ch > best_ch) best_ch = ch;
                }
                mh = (WORD)(base_chrome + best_ch);
                if (mh <= max_h) break;
            }
            /* Step 3: last-resort ultra-tight rows so Quit always stays on screen */
            if (mh > max_h) {
                WORD best_ch = 0;
                pm->row_h = (WORD)(tx_h + 1);
                if (pm->row_h < 9) pm->row_h = 9;
                pm->sep_h = 2;
                pm->hdr_h = (WORD)(tx_h + 2);
                if (pm->hdr_h < 10) pm->hdr_h = 10;
                base_chrome = (WORD)(PM_PAD_TOP + pm->hdr_h + 5);
                for (c = 0; c < pm->cols; c++) {
                    WORD ch = pm_col_height(pm, c);
                    if (ch > best_ch) best_ch = ch;
                }
                mh = (WORD)(base_chrome + best_ch);
                if (mh > max_h) mh = max_h;
            }
        }
    }

    if (pm->cols == 1) {
        pm->col_w = max_w;
        mw = max_w;
        if (mw > scr->Width - 8) {
            mw = (WORD)(scr->Width - 8);
            pm->col_w = mw;
        }
    } else {
        WORD want_col = max_w;
        WORD max_total = (WORD)(scr->Width - 8);
        if (want_col * pm->cols + PM_PAD_SIDE * 2 > max_total) {
            want_col = (WORD)((max_total - PM_PAD_SIDE * 2) / pm->cols);
        }
        pm->col_w = want_col;
        mw = (WORD)(want_col * pm->cols + PM_PAD_SIDE * 2);
    }

    wx = (WORD)(sx - 6);
    wy = (WORD)(sy - mh + 3);
    if (wy < scr->BarHeight + 2) wy = (WORD)(sy - 2);
    if (wx + mw > scr->Width - 4) wx = (WORD)(scr->Width - mw - 4);
    if (wx < 4) wx = 4;
    if (wy + mh > scr->Height - 4) wy = (WORD)(scr->Height - mh - 4);
    if (wy < 4) wy = 4;

    tags[0].ti_Tag  = WA_CustomScreen;  tags[0].ti_Data  = (ULONG)scr;
    tags[1].ti_Tag  = WA_Left;          tags[1].ti_Data  = (ULONG)wx;
    tags[2].ti_Tag  = WA_Top;           tags[2].ti_Data  = (ULONG)wy;
    tags[3].ti_Tag  = WA_Width;         tags[3].ti_Data  = (ULONG)mw;
    tags[4].ti_Tag  = WA_Height;        tags[4].ti_Data  = (ULONG)mh;
    tags[5].ti_Tag  = WA_Borderless;    tags[5].ti_Data  = TRUE;
    tags[6].ti_Tag  = WA_Activate;      tags[6].ti_Data  = TRUE;
    tags[7].ti_Tag  = WA_RMBTrap;       tags[7].ti_Data  = TRUE;
    tags[8].ti_Tag  = WA_ReportMouse;   tags[8].ti_Data  = TRUE;
    tags[9].ti_Tag  = WA_SimpleRefresh; tags[9].ti_Data  = TRUE;
    tags[10].ti_Tag = WA_IDCMP;
    tags[10].ti_Data = IDCMP_MOUSEBUTTONS | IDCMP_MOUSEMOVE | IDCMP_INACTIVEWINDOW |
                       IDCMP_RAWKEY | IDCMP_REFRESHWINDOW;
    tags[11].ti_Tag = WA_BackFill;      tags[11].ti_Data = (ULONG)LAYERS_NOBACKFILL;
    tags[12].ti_Tag = TAG_DONE;         tags[12].ti_Data = 0;

    {
        ULONG t0 = perf_now();
        pm_make_glass(pm, scr, wx, wy, mw, mh, cfg->menu_opacity);
        perf_end(PERF_MENU_GLASS, t0);
    }
    pm->win = rt_open_window(tags);
    if (!pm->win) {
        pm_free_glass(pm);
        if (pm->dri) { FreeScreenDrawInfo(scr, pm->dri); pm->dri = NULL; }
        pm->scr = NULL;
        return FALSE;
    }

    if (font) SetFont(pm->win->RPort, font);
    pm->is_open = TRUE;
    pm_render(pm);
    return TRUE;
}

void popup_menu_close(McPopupMenu *pm) {
    if (!pm->is_open) return;
    if (pm->win) {
        rt_close_window(pm->win);
        pm->win = NULL;
    }
    pm_free_glass(pm);
    if (pm->dri && pm->scr) {
        FreeScreenDrawInfo(pm->scr, pm->dri);
        pm->dri = NULL;
    }
    pm->scr = NULL;
    pm->is_open = FALSE;
    pm->hover_idx = -1;
}

UBYTE popup_menu_handle_events(McPopupMenu *pm, int *out_dock_idx) {
    struct IntuiMessage *im;
    UBYTE chosen = PM_ACT_NONE;

    if (out_dock_idx) *out_dock_idx = pm->target_dock_idx;
    if (!pm->is_open || !pm->win) return PM_ACT_NONE;

    while (pm->is_open && (im = (struct IntuiMessage *)GetMsg(pm->win->UserPort)) != NULL) {
        ULONG cls = im->Class;
        UWORD code = im->Code;
        WORD mx = im->MouseX;
        WORD my = im->MouseY;
        ReplyMsg((struct Message *)im);

        if (cls == IDCMP_REFRESHWINDOW) {
            BeginRefresh(pm->win);
            pm_render(pm);
            EndRefresh(pm->win, TRUE);
        } else if (cls == IDCMP_INACTIVEWINDOW) {
            popup_menu_close(pm);
            return PM_ACT_NONE;
        } else if (cls == IDCMP_RAWKEY) {
            if (code == 0x45) {
                popup_menu_close(pm);
                return PM_ACT_NONE;
            }
        } else if (cls == IDCMP_MOUSEMOVE) {
            int row = pm_hit_row(pm, mx, my);
            pm_set_hover(pm, row);
        } else if (cls == IDCMP_MOUSEBUTTONS) {
            if (code == SELECTDOWN || code == MENUDOWN) {
                int row = pm_hit_row(pm, mx, my);
                if (code == SELECTDOWN && row >= 0 && row < pm->count && !pm->items[row].is_sep) {
                    chosen = pm->items[row].action;
                    if (out_dock_idx) *out_dock_idx = pm->target_dock_idx;
                }
                popup_menu_close(pm);
                return chosen;
            }
        }
    }
    return PM_ACT_NONE;
}
