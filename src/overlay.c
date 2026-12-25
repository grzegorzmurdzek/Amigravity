#include "overlay.h"
#include "version.h"
#include "mc_locale.h"
#include "gfx_scale.h"
#include "amiga_rt.h"

#include <proto/exec.h>
#include <proto/dos.h>
#include <proto/intuition.h>
#include <proto/graphics.h>
#include <graphics/scale.h>
#include <graphics/gfxmacros.h>
#include <intuition/intuitionbase.h>
#include <devices/inputevent.h>
#include <utility/tagitem.h>

extern struct ExecBase *SysBase;
extern struct IntuitionBase *IntuitionBase;
extern struct GfxBase *GfxBase;

#define RAWKEY_ESC        0x45
#define RAWKEY_TAB        0x42
#define RAWKEY_BACKSPACE  0x41
#define RAWKEY_DEL        0x46
#define RAWKEY_RETURN     0x44
#define RAWKEY_ENTER      0x43
#define RAWKEY_UP         0x4C
#define RAWKEY_DOWN       0x4D
#define RAWKEY_RIGHT      0x4E
#define RAWKEY_LEFT       0x4F
#define RAWKEY_F1         0x50
#define RAWKEY_F2         0x51
#define RAWKEY_F4         0x53
#define RAWKEY_F5         0x54
#define RAWKEY_F6         0x55
#define RAWKEY_F7         0x56
#define RAWKEY_F8         0x57

enum {
    HIT_NONE = 0,
    HIT_MODE_BTN,
    HIT_DOCK_BTN,
    HIT_SCREEN_BTN,
    HIT_REFRESH_BTN,
    HIT_FILTER_CLEAR,
    HIT_CARD,
    HIT_CARD_CLOSE,
    HIT_MINIMAP_WIN,
    HIT_ACT_SWITCH,
    HIT_ACT_LEFT,
    HIT_ACT_RIGHT,
    HIT_ACT_MAX,
    HIT_ACT_CENTER,
    HIT_ACT_CLOSE,
    HIT_PAGE_PREV,
    HIT_PAGE_NEXT
};

#define MAX_HITS 128

typedef struct HitBox {
    WORD x0, y0, x1, y1;
    UBYTE kind;
    WORD index;
} HitBox;

static HitBox g_hits[MAX_HITS];
static int g_num_hits = 0;
static int g_grid_cols = 3;
static int g_grid_rows = 2;

static void clear_hits(void) {
    g_num_hits = 0;
}

static void add_hit(WORD x0, WORD y0, WORD x1, WORD y1, UBYTE kind, WORD index) {
    if (g_num_hits >= MAX_HITS) return;
    g_hits[g_num_hits].x0 = x0;
    g_hits[g_num_hits].y0 = y0;
    g_hits[g_num_hits].x1 = x1;
    g_hits[g_num_hits].y1 = y1;
    g_hits[g_num_hits].kind = kind;
    g_hits[g_num_hits].index = index;
    g_num_hits++;
}

static const HitBox *find_hit(WORD mx, WORD my) {
    int i;
    for (i = g_num_hits - 1; i >= 0; i--) {
        if (mx >= g_hits[i].x0 && mx <= g_hits[i].x1 &&
            my >= g_hits[i].y0 && my <= g_hits[i].y1) {
            return &g_hits[i];
        }
    }
    return NULL;
}

static LONG obtain_pen(struct ColorMap *cm, UBYTE r, UBYTE g, UBYTE b, LONG fallback, BOOL *alloc_flag) {
    struct TagItem tags[3];
    LONG p;
    tags[0].ti_Tag = OBP_Precision;
    tags[0].ti_Data = PRECISION_IMAGE;
    tags[1].ti_Tag = OBP_FailIfBad;
    tags[1].ti_Data = FALSE;
    tags[2].ti_Tag = TAG_DONE;
    tags[2].ti_Data = 0;

    p = ObtainBestPenA(cm,
                       (ULONG)r * 0x01010101UL,
                       (ULONG)g * 0x01010101UL,
                       (ULONG)b * 0x01010101UL,
                       tags);
    if (p >= 0) {
        *alloc_flag = TRUE;
        return p;
    }
    *alloc_flag = FALSE;
    return fallback;
}

static void alloc_palette(McOverlay *ov) {
    struct ColorMap *cm = ov->scr->ViewPort.ColorMap;
    ov->pen_bg       = 0;
    ov->pen_shadow   = 1;
    ov->pen_shine    = 2;
    ov->pen_text     = 1;
    ov->pen_fill     = 3;
    ov->pen_filltext = 2;
    ov->pen_hilight  = 2;

    ov->dri = GetScreenDrawInfo(ov->scr);
    if (ov->dri && ov->dri->dri_NumPens > 0) {
        if (ov->dri->dri_NumPens > BACKGROUNDPEN)    ov->pen_bg       = ov->dri->dri_Pens[BACKGROUNDPEN];
        if (ov->dri->dri_NumPens > SHADOWPEN)        ov->pen_shadow   = ov->dri->dri_Pens[SHADOWPEN];
        if (ov->dri->dri_NumPens > SHINEPEN)         ov->pen_shine    = ov->dri->dri_Pens[SHINEPEN];
        if (ov->dri->dri_NumPens > TEXTPEN)          ov->pen_text     = ov->dri->dri_Pens[TEXTPEN];
        if (ov->dri->dri_NumPens > FILLPEN)          ov->pen_fill     = ov->dri->dri_Pens[FILLPEN];
        if (ov->dri->dri_NumPens > FILLTEXTPEN)      ov->pen_filltext = ov->dri->dri_Pens[FILLTEXTPEN];
        if (ov->dri->dri_NumPens > HIGHLIGHTTEXTPEN) ov->pen_hilight  = ov->dri->dri_Pens[HIGHLIGHTTEXTPEN];
    }

    ov->pen_well        = obtain_pen(cm, 0x82, 0x86, 0x8E, ov->pen_bg, &ov->well_allocated);
    ov->pen_active      = obtain_pen(cm, 0x2E, 0x9E, 0x4E, ov->pen_fill, &ov->active_allocated);
    ov->pen_input_bg    = obtain_pen(cm, 0xFA, 0xFA, 0xFC, ov->pen_shine, &ov->input_bg_allocated);
    ov->pen_placeholder = obtain_pen(cm, 0x68, 0x6E, 0x78, ov->pen_text, &ov->placeholder_allocated);
}

static void free_palette(McOverlay *ov) {
    if (ov->scr) {
        struct ColorMap *cm = ov->scr->ViewPort.ColorMap;
        if (ov->well_allocated && ov->pen_well >= 0) {
            ReleasePen(cm, (ULONG)ov->pen_well);
            ov->well_allocated = FALSE;
        }
        if (ov->active_allocated && ov->pen_active >= 0) {
            ReleasePen(cm, (ULONG)ov->pen_active);
            ov->active_allocated = FALSE;
        }
        if (ov->input_bg_allocated && ov->pen_input_bg >= 0) {
            ReleasePen(cm, (ULONG)ov->pen_input_bg);
            ov->input_bg_allocated = FALSE;
        }
        if (ov->placeholder_allocated && ov->pen_placeholder >= 0) {
            ReleasePen(cm, (ULONG)ov->pen_placeholder);
            ov->placeholder_allocated = FALSE;
        }
    }
    if (ov->dri && ov->scr) {
        FreeScreenDrawInfo(ov->scr, ov->dri);
        ov->dri = NULL;
    }
}

static void free_scale_tmp(McOverlay *ov) {
    if (ov->scale_tmp_bm) {
        WaitBlit();
        FreeBitMap(ov->scale_tmp_bm);
        ov->scale_tmp_bm = NULL;
    }
    ov->scale_tmp_w = 0;
    ov->scale_tmp_h = 0;
    ov->scale_tmp_depth = 0;
    ov->scale_tmp_friend = NULL;
}

static BOOL ensure_scale_tmp(McOverlay *ov, UWORD w, UWORD h, struct BitMap *src_bm) {
    UWORD depth = (UWORD)GetBitMapAttr(src_bm, BMA_DEPTH);
    if (depth == 0 || depth > 32) depth = src_bm->Depth;
    if (ov->scale_tmp_bm &&
        ov->scale_tmp_w >= w &&
        ov->scale_tmp_h >= h &&
        ov->scale_tmp_depth == depth &&
        ov->scale_tmp_friend == src_bm) {
        return TRUE;
    }
    free_scale_tmp(ov);
    ov->scale_tmp_bm = AllocBitMap(w, h, depth, BMF_MINPLANES | BMF_CLEAR, src_bm);
    if (!ov->scale_tmp_bm) return FALSE;
    ov->scale_tmp_w = w;
    ov->scale_tmp_h = h;
    ov->scale_tmp_depth = depth;
    ov->scale_tmp_friend = src_bm;
    return TRUE;
}

static void fill_rect(struct RastPort *rp, WORD x0, WORD y0, WORD x1, WORD y1, ULONG pen) {
    if (x1 < x0 || y1 < y0) return;
    SetAPen(rp, pen);
    RectFill(rp, x0, y0, x1, y1);
}

/* Classic AmigaOS 3D bevel box (raised: shine top/left, shadow bottom/right) */
static void draw_bevel(struct RastPort *rp, WORD x0, WORD y0, WORD x1, WORD y1,
                       ULONG shine, ULONG shadow, BOOL recessed, BOOL double_bevel) {
    ULONG tl = recessed ? shadow : shine;
    ULONG br = recessed ? shine : shadow;
    if (x1 <= x0 + 1 || y1 <= y0 + 1) return;

    /* Top & Left */
    SetAPen(rp, tl);
    Move(rp, x0, y1);
    Draw(rp, x0, y0);
    Draw(rp, x1, y0);

    /* Bottom & Right */
    SetAPen(rp, br);
    Move(rp, x1, (WORD)(y0 + 1));
    Draw(rp, x1, y1);
    Draw(rp, (WORD)(x0 + 1), y1);

    if (double_bevel && x1 > x0 + 3 && y1 > y0 + 3) {
        SetAPen(rp, tl);
        Move(rp, (WORD)(x0 + 1), (WORD)(y1 - 1));
        Draw(rp, (WORD)(x0 + 1), (WORD)(y0 + 1));
        Draw(rp, (WORD)(x1 - 1), (WORD)(y0 + 1));

        SetAPen(rp, br);
        Move(rp, (WORD)(x1 - 1), (WORD)(y0 + 2));
        Draw(rp, (WORD)(x1 - 1), (WORD)(y1 - 1));
        Draw(rp, (WORD)(x0 + 2), (WORD)(y1 - 1));
    }
}

static void draw_text_clipped(struct RastPort *rp, WORD x, WORD y, const char *str, WORD max_w, ULONG pen) {
    char buf[128];
    ULONG len;
    if (!str || max_w <= 6) return;
    rt_strncpy(buf, str, sizeof(buf));
    len = rt_strlen(buf);
    if (len == 0) return;

    SetAPen(rp, pen);
    SetDrMd(rp, JAM1);

    if (TextLength(rp, (CONST_STRPTR)buf, len) <= max_w) {
        Move(rp, x, y);
        Text(rp, (CONST_STRPTR)buf, len);
        return;
    }

    while (len > 1) {
        len--;
        if (len + 2 < sizeof(buf)) {
            buf[len] = '.';
            buf[len + 1] = '.';
            buf[len + 2] = '\0';
            if (TextLength(rp, (CONST_STRPTR)buf, len + 2) <= max_w) {
                Move(rp, x, y);
                Text(rp, (CONST_STRPTR)buf, len + 2);
                return;
            }
        }
    }
}

static WORD draw_amiga_button(McOverlay *ov, struct RastPort *rp, WORD x, WORD y, WORD h,
                              const char *label, BOOL active_style, UBYTE hit_kind, WORD hit_idx) {
    ULONG len = rt_strlen(label);
    WORD tw = (WORD)TextLength(rp, (CONST_STRPTR)label, len);
    WORD w = (WORD)(tw + 16);
    WORD baseline = (WORD)(y + (h - rp->TxHeight) / 2 + rp->TxBaseline);
    ULONG bg = active_style ? ov->pen_fill : ov->pen_bg;
    ULONG fg = active_style ? ov->pen_filltext : ov->pen_text;

    fill_rect(rp, x, y, (WORD)(x + w - 1), (WORD)(y + h - 1), bg);
    draw_bevel(rp, x, y, (WORD)(x + w - 1), (WORD)(y + h - 1),
               ov->pen_shine, ov->pen_shadow, FALSE, FALSE);
    SetAPen(rp, fg);
    SetDrMd(rp, JAM1);
    Move(rp, (WORD)(x + 8), baseline);
    Text(rp, (CONST_STRPTR)label, len);
    add_hit(x, y, (WORD)(x + w - 1), (WORD)(y + h - 1), hit_kind, hit_idx);
    return w;
}

static void apply_filter(McOverlay *ov) {
    int i;
    struct Window *prev_sel_win = NULL;

    if (ov->selected >= 0 && ov->selected < ov->filtered_count) {
        prev_sel_win = ov->all_wins.items[ov->filtered_idx[ov->selected]].win;
    }

    ov->filtered_count = 0;
    for (i = 0; i < ov->all_wins.count; i++) {
        McWindowEntry *e = &ov->all_wins.items[i];
        if (ov->filter[0] == '\0' ||
            rt_strcasestr(e->title, ov->filter) ||
            rt_strcasestr(e->screen_title, ov->filter) ||
            rt_strcasestr(e->task_name, ov->filter)) {
            ov->filtered_idx[ov->filtered_count++] = i;
        }
    }

    ov->selected = 0;
    if (prev_sel_win) {
        for (i = 0; i < ov->filtered_count; i++) {
            if (ov->all_wins.items[ov->filtered_idx[i]].win == prev_sel_win) {
                ov->selected = i;
                break;
            }
        }
    }
    if (ov->selected >= ov->filtered_count) {
        ov->selected = (ov->filtered_count > 0) ? (ov->filtered_count - 1) : 0;
    }
}

static ULONG list_signature(const McWindowList *l) {
    ULONG h = 2166136261UL;
    int i;
    for (i = 0; i < l->count; i++) {
        const McWindowEntry *e = &l->items[i];
        const char *p;
        h = (h ^ (ULONG)e->win) * 16777619UL;
        h = (h ^ (((ULONG)(UWORD)e->left << 16) | (UWORD)e->top)) * 16777619UL;
        h = (h ^ (((ULONG)(UWORD)e->width << 16) | (UWORD)e->height)) * 16777619UL;
        for (p = e->title; *p; p++) h = (h ^ (UBYTE)*p) * 16777619UL;
    }
    return (h ^ (ULONG)l->count) * 16777619UL;
}

static void refresh_window_list(McOverlay *ov) {
    /* taken before collecting: the old indices mean nothing in the new list */
    struct Window *sel = NULL;
    int i;
    if (ov->selected >= 0 && ov->selected < ov->filtered_count) {
        sel = ov->all_wins.items[ov->filtered_idx[ov->selected]].win;
    }
    win_mgr_collect(&ov->all_wins, ov->win,
                    ov->cfg->show_backdrop, ov->cfg->show_docks,
                    ov->cfg->ignore_titles, ov->front_screen_only);
    ov->filtered_count = 0;
    apply_filter(ov);
    for (i = 0; sel && i < ov->filtered_count; i++) {
        if (ov->all_wins.items[ov->filtered_idx[i]].win == sel) {
            ov->selected = i;
            break;
        }
    }
    ov->list_sig = list_signature(&ov->all_wins);
}

/* Window close gadget as in AmigaOS 3.x: a small upright slot, on the left of the title. */
#define CLOSE_W 22 /* room the gadget takes before the title */

static void draw_close_gadget(McOverlay *ov, struct RastPort *rp,
                              WORD x0, WORD y0, WORD h, WORD f_idx) {
    WORD gx0 = (WORD)(x0 + 8);
    WORD gx1 = (WORD)(gx0 + 5);
    WORD gy0 = (WORD)(y0 + (h - 12) / 2);
    WORD gy1 = (WORD)(gy0 + 11);

    fill_rect(rp, gx0, gy0, gx1, gy1, ov->pen_shadow);
    fill_rect(rp, (WORD)(gx0 + 1), (WORD)(gy0 + 1), (WORD)(gx1 - 1), (WORD)(gy1 - 1), ov->pen_shine);
    add_hit(x0, y0, (WORD)(x0 + CLOSE_W - 1), (WORD)(y0 + h - 1), HIT_CARD_CLOSE, f_idx);
}

static void draw_clear_cross(McOverlay *ov, struct RastPort *rp,
                             WORD x0, WORD y0, WORD x1, WORD y1) {
    SetAPen(rp, ov->pen_shadow);
    Move(rp, (WORD)(x0 + 4), (WORD)(y0 + 4));
    Draw(rp, (WORD)(x1 - 4), (WORD)(y1 - 4));
    Move(rp, (WORD)(x1 - 4), (WORD)(y0 + 4));
    Draw(rp, (WORD)(x0 + 4), (WORD)(y1 - 4));
    add_hit(x0, y0, x1, y1, HIT_FILTER_CLEAR, 0);
}

static void draw_thumbnail_card(McOverlay *ov, struct RastPort *rp, int f_idx,
                                WORD x0, WORD y0, WORD w, WORD h) {
    McWindowEntry *e = &ov->all_wins.items[ov->filtered_idx[f_idx]];
    BOOL sel = (f_idx == ov->selected);
    WORD x1 = (WORD)(x0 + w - 1);
    WORD y1 = (WORD)(y0 + h - 1);
    WORD hdr_h = (WORD)(rp->TxHeight + 8);
    WORD base_y;
    WORD title_x = (WORD)(x0 + 8);
    WORD title_max_w = (WORD)(w - 16);
    WORD body_x, body_y, body_w, body_h;
    ULONG hdr_fg = sel ? ov->pen_filltext : ov->pen_text;

    if (hdr_h < 18) hdr_h = 18;
    base_y = (WORD)(y0 + 2 + (hdr_h - rp->TxHeight) / 2 + rp->TxBaseline);

    fill_rect(rp, x0, y0, x1, y1, (ULONG)ov->pen_well);
    if (sel) fill_rect(rp, x0, y0, x1, (WORD)(y0 + hdr_h), ov->pen_fill);
    add_hit(x0, y0, x1, y1, HIT_CARD, (WORD)f_idx);

    if (e->has_close_gadget && w > 70) {
        draw_close_gadget(ov, rp, x0, y0, (WORD)(hdr_h + 1), (WORD)f_idx);
        title_x = (WORD)(x0 + CLOSE_W);
        title_max_w -= CLOSE_W - 8;
    }

    /* Active window indicator */
    if (e->is_active) {
        WORD ay = (WORD)(y0 + (hdr_h - 6) / 2);
        fill_rect(rp, title_x, ay, (WORD)(title_x + 5), (WORD)(ay + 6), (ULONG)ov->pen_active);
        title_x += 11;
        title_max_w -= 11;
    }

    draw_text_clipped(rp, title_x, base_y, e->title, title_max_w, hdr_fg);

    body_x = (WORD)(x0 + 4);
    body_y = (WORD)(y0 + hdr_h + 2);
    body_w = (WORD)(w - 8);
    body_h = (WORD)(h - hdr_h - 6);
    if (body_w < 24 || body_h < 20) return;

    if (e->thumb_bm && e->thumb_w > 0 && e->thumb_h > 0) {
        UWORD fit_w, fit_h;
        ULONG tw = e->thumb_w;
        ULONG th = e->thumb_h;
        ULONG bw = (ULONG)(body_w - 6);
        ULONG bh = (ULONG)(body_h - 6);

        if (tw * bh >= th * bw) {
            fit_w = (UWORD)bw;
            fit_h = (UWORD)((bw * th) / tw);
        } else {
            fit_h = (UWORD)bh;
            fit_w = (UWORD)((bh * tw) / th);
        }
        /* Never upscale beyond captured thumbnail resolution */
        if (fit_w > e->thumb_w || fit_h > e->thumb_h) {
            fit_w = e->thumb_w;
            fit_h = e->thumb_h;
        }
        if (fit_w < 8) fit_w = 8;
        if (fit_h < 8) fit_h = 8;

        {
            WORD dx = (WORD)(body_x + (body_w - (WORD)fit_w) / 2);
            WORD dy = (WORD)(body_y + (body_h - (WORD)fit_h) / 2);

            if (fit_w == e->thumb_w && fit_h == e->thumb_h) {
                BltBitMapRastPort(e->thumb_bm, 0, 0, rp, dx, dy, fit_w, fit_h, 0xC0);
            } else {
                UWORD req_w = ScalerDiv(e->thumb_w, fit_w, e->thumb_w);
                UWORD req_h = ScalerDiv(e->thumb_h, fit_h, e->thumb_h);
                if (req_w < fit_w) req_w = fit_w;
                if (req_h < fit_h) req_h = fit_h;
                if (ensure_scale_tmp(ov, req_w, req_h, e->thumb_bm)) {
                    gfx_scale_bitmap(e->thumb_bm, e->thumb_w, e->thumb_h,
                                     ov->scale_tmp_bm, fit_w, fit_h);
                    BltBitMapRastPort(ov->scale_tmp_bm, 0, 0, rp, dx, dy, fit_w, fit_h, 0xC0);
                } else {
                    UWORD cw = (e->thumb_w < (UWORD)(body_w - 4)) ? e->thumb_w : (UWORD)(body_w - 4);
                    UWORD ch = (e->thumb_h < (UWORD)(body_h - 4)) ? e->thumb_h : (UWORD)(body_h - 4);
                    BltBitMapRastPort(e->thumb_bm, 0, 0, rp, (WORD)(body_x + 2), (WORD)(body_y + 2), cw, ch, 0xC0);
                }
            }
        }
    } else {
        char info[64];
        char n1[12], n2[12];
        WORD ty = (WORD)(body_y + body_h / 2 - 4);
        rt_fmt_s32(n1, e->width);
        rt_fmt_s32(n2, e->height);
        rt_strncpy(info, e->screen_title, sizeof(info));
        rt_strcat_safe(info, " (", sizeof(info));
        rt_strcat_safe(info, n1, sizeof(info));
        rt_strcat_safe(info, "x", sizeof(info));
        rt_strcat_safe(info, n2, sizeof(info));
        rt_strcat_safe(info, ")", sizeof(info));

        draw_text_clipped(rp, (WORD)(body_x + 18), ty, info, (WORD)(body_w - 36), ov->pen_text);
        if (body_h > 48) {
            draw_text_clipped(rp, (WORD)(body_x + 18), (WORD)(ty + rp->TxHeight + 4),
                              mc_str(MC_MSG_OV_COVERED_HINT),
                              (WORD)(body_w - 36), ov->pen_text);
        }
    }
}

static void draw_mode_thumbnails(McOverlay *ov, struct RastPort *rp, WORD cx, WORD cy, WORD cw, WORD ch) {
    int n = ov->filtered_count;
    int cols = 1, rows = 1;
    int best_cols = 1, best_rows = 1;
    BOOL found_fit = FALSE, found_all = FALSE;
    LONG best_score = -1;
    int pad = 8;
    int min_w = 116, min_h = 80;
    int max_r_fit;
    WORD cell_w, cell_h;
    int start_idx, max_per_page, i;

    if (n == 0) {
        g_grid_cols = 1;
        g_grid_rows = 1;
        draw_text_clipped(rp, (WORD)(cx + 16), (WORD)(cy + 28),
                          mc_str(MC_MSG_OV_NO_FILTER_WINS),
                          (WORD)(cw - 32), ov->pen_text);
        return;
    }

    max_r_fit = (ch - pad) / (min_h + pad);
    if (max_r_fit < 1) max_r_fit = 1;
    if (max_r_fit > 6) max_r_fit = 6;

    for (cols = 1; cols <= 6; cols++) {
        int r_needed = (n + cols - 1) / cols;
        int vis_r = (r_needed < max_r_fit) ? r_needed : max_r_fit;
        WORD w = (WORD)((cw - pad * (cols + 1)) / cols);
        WORD h = (WORD)((ch - pad * (vis_r + 1)) / vis_r);
        WORD ew, eh, bw, bh, fw, fh;
        int vis_n;
        BOOL fits_all;
        LONG score;

        if (w < min_w || h < min_h) continue;
        ew = (w > 380) ? 380 : w;
        eh = (h > 260) ? 260 : h;
        bw = (ew > 16) ? (WORD)(ew - 10) : 6;
        bh = (eh > 32) ? (WORD)(eh - 28) : 6;
        if ((ULONG)bw * 3UL >= (ULONG)bh * 4UL) {
            fh = bh;
            fw = (WORD)(((ULONG)bh * 4UL) / 3UL);
        } else {
            fw = bw;
            fh = (WORD)(((ULONG)bw * 3UL) / 4UL);
        }
        vis_n = cols * vis_r;
        if (vis_n > n) vis_n = n;
        fits_all = (vis_n >= n);
        score = fits_all ? ((LONG)fw * (LONG)fh)
                         : ((LONG)vis_n * (LONG)fw * (LONG)fh);
        if (!found_fit || (fits_all && !found_all) ||
            (fits_all == found_all && (score > best_score || (score == best_score && cols > best_cols)))) {
            found_fit = TRUE;
            found_all = fits_all;
            best_score = score;
            best_cols = cols;
            best_rows = vis_r;
        }
    }

    if (!found_fit) {
        best_cols = (cw >= 240 && n >= 2) ? 2 : 1;
        best_rows = 1;
    }

    cols = best_cols;
    rows = best_rows;
    g_grid_cols = cols;
    g_grid_rows = rows;

    max_per_page = cols * rows;
    if (ov->selected < 0) ov->selected = 0;
    if (ov->selected >= n) ov->selected = n - 1;
    {
        int sel_row = ov->selected / cols;
        if (sel_row < ov->scroll_row) ov->scroll_row = sel_row;
        if (sel_row >= ov->scroll_row + rows) ov->scroll_row = sel_row - rows + 1;
        if (ov->scroll_row < 0) ov->scroll_row = 0;
    }

    start_idx = ov->scroll_row * cols;
    cell_w = (WORD)((cw - pad * (cols + 1)) / cols);
    cell_h = (WORD)((ch - pad * (rows + 1)) / rows);
    if (cell_w > 380) cell_w = 380;
    if (cell_h > 260) cell_h = 260;

    for (i = 0; i < max_per_page && (start_idx + i) < n; i++) {
        int r = i / cols;
        int c = i % cols;
        WORD x0 = (WORD)(cx + pad + c * (cell_w + pad));
        WORD y0 = (WORD)(cy + pad + r * (cell_h + pad));
        draw_thumbnail_card(ov, rp, start_idx + i, x0, y0, cell_w, cell_h);
    }
}

static void draw_mode_overview(McOverlay *ov, struct RastPort *rp, WORD cx, WORD cy, WORD cw, WORD ch) {
    int n = ov->filtered_count;
    WORD list_w = (WORD)((cw * 62) / 100);
    WORD map_x = (WORD)(cx + list_w + 6);
    WORD map_w = (WORD)(cw - list_w - 12);
    int pad = 5;
    int cols = (list_w >= 540) ? 2 : 1;
    WORD row_h = (WORD)(rp->TxHeight * 2 + 16);
    int rows;
    int max_per_page;
    int start_idx, i;
    WORD cell_w;

    if (row_h < 38) row_h = 38;

    if (n == 0) {
        draw_text_clipped(rp, (WORD)(cx + 16), (WORD)(cy + 28),
                          mc_str(MC_MSG_OV_NO_WINS), (WORD)(list_w - 28), ov->pen_text);
    } else {
        WORD inner_x = (WORD)(cx + 6);
        WORD inner_y = (WORD)(cy + 6);
        WORD inner_w = (WORD)(list_w - 8);
        WORD inner_h = (WORD)(ch - 12);

        rows = (inner_h - pad) / (row_h + pad);
        if (rows < 1) rows = 1;
        g_grid_cols = cols;
        g_grid_rows = rows;
        max_per_page = cols * rows;

        if (ov->selected < 0) ov->selected = 0;
        if (ov->selected >= n) ov->selected = n - 1;
        {
            int sel_row = ov->selected / cols;
            if (sel_row < ov->scroll_row) ov->scroll_row = sel_row;
            if (sel_row >= ov->scroll_row + rows) ov->scroll_row = sel_row - rows + 1;
            if (ov->scroll_row < 0) ov->scroll_row = 0;
        }

        start_idx = ov->scroll_row * cols;
        cell_w = (WORD)((inner_w - pad * (cols + 1)) / cols);

        for (i = 0; i < max_per_page && (start_idx + i) < n; i++) {
            int f_idx = start_idx + i;
            McWindowEntry *e = &ov->all_wins.items[ov->filtered_idx[f_idx]];
            BOOL sel = (f_idx == ov->selected);
            int r = i / cols;
            int c = i % cols;
            WORD x0 = (WORD)(inner_x + pad + c * (cell_w + pad));
            WORD y0 = (WORD)(inner_y + pad + r * (row_h + pad));
            WORD y1 = (WORD)(y0 + row_h - 1);
            WORD x1 = (WORD)(x0 + cell_w - 1);
            WORD line1_y = (WORD)(y0 + rp->TxBaseline + 5);
            WORD line2_y = (WORD)(line1_y + rp->TxHeight + 3);
            ULONG card_bg = sel ? ov->pen_fill : (ULONG)ov->pen_well;
            ULONG card_fg = sel ? ov->pen_filltext : ov->pen_text;
            char meta[96];
            char nb[12];
            WORD meta_x;

            fill_rect(rp, x0, y0, x1, y1, card_bg);
            add_hit(x0, y0, x1, y1, HIT_CARD, (WORD)f_idx);

            {
                WORD tx = (WORD)(x0 + 8);
                WORD tmax = (WORD)(cell_w - 16);
                if (e->has_close_gadget) {
                    draw_close_gadget(ov, rp, x0, y0, (WORD)(rp->TxHeight + 10), (WORD)f_idx);
                    tx = (WORD)(x0 + CLOSE_W);
                    tmax -= CLOSE_W - 8;
                }
                meta_x = tx;
                if (e->is_active) {
                    WORD ay = (WORD)(line1_y - rp->TxBaseline + (rp->TxHeight - 6) / 2);
                    fill_rect(rp, tx, ay, (WORD)(tx + 5), (WORD)(ay + 6), (ULONG)ov->pen_active);
                    tx += 11;
                    tmax -= 11;
                }
                draw_text_clipped(rp, tx, line1_y, e->title, tmax, card_fg);
            }

            rt_strncpy(meta, e->screen_title, sizeof(meta));
            rt_strcat_safe(meta, " | ", sizeof(meta));
            rt_strcat_safe(meta, e->task_name, sizeof(meta));
            rt_strcat_safe(meta, " | ", sizeof(meta));
            rt_fmt_s32(nb, e->width);
            rt_strcat_safe(meta, nb, sizeof(meta));
            rt_strcat_safe(meta, "x", sizeof(meta));
            rt_fmt_s32(nb, e->height);
            rt_strcat_safe(meta, nb, sizeof(meta));

            draw_text_clipped(rp, meta_x, line2_y, meta, (WORD)(x1 - meta_x - 6), card_fg);
        }
    }

    /* Right panel: Amiga Screen Minimap */
    if (map_w > 80 && ch > 80) {
        struct Screen *map_scr = ov->all_wins.front_screen;
        WORD scr_w = ov->all_wins.front_w;
        WORD scr_h = ov->all_wins.front_h;
        WORD scr_bar = ov->all_wins.front_bar_h;
        char scr_label[72];

        if (n > 0 && ov->selected >= 0 && ov->selected < n) {
            McWindowEntry *se = &ov->all_wins.items[ov->filtered_idx[ov->selected]];
            map_scr = se->scr;
            scr_w = se->scr_width;
            scr_h = se->scr_height;
            scr_bar = se->scr_bar_height;
            rt_strncpy(scr_label, mc_str(MC_MSG_OV_MINIMAP_PREFIX), sizeof(scr_label));
            rt_strcat_safe(scr_label, se->screen_title, sizeof(scr_label));
        } else {
            rt_strncpy(scr_label, mc_str(MC_MSG_OV_MINIMAP_TITLE), sizeof(scr_label));
        }

        draw_text_clipped(rp, (WORD)(map_x + 8), (WORD)(cy + rp->TxBaseline + 10),
                          scr_label, (WORD)(map_w - 16), ov->pen_text);

        if (scr_w > 0 && scr_h > 0) {
            WORD box_x = (WORD)(map_x + 8);
            WORD box_y = (WORD)(cy + rp->TxHeight + 18);
            WORD avail_w = (WORD)(map_w - 16);
            WORD avail_h = (WORD)(ch - (rp->TxHeight + 28));
            WORD mw, mh, mx0, my0, mx1, my1;

            if ((ULONG)scr_w * (ULONG)avail_h >= (ULONG)scr_h * (ULONG)avail_w) {
                mw = avail_w;
                mh = (WORD)(((ULONG)avail_w * (ULONG)scr_h) / (ULONG)scr_w);
            } else {
                mh = avail_h;
                mw = (WORD)(((ULONG)avail_h * (ULONG)scr_w) / (ULONG)scr_h);
            }
            if (mw < 32) mw = 32;
            if (mh < 24) mh = 24;

            mx0 = (WORD)(box_x + (avail_w - mw) / 2);
            my0 = (WORD)(box_y + (avail_h - mh) / 2);
            mx1 = (WORD)(mx0 + mw - 1);
            my1 = (WORD)(my0 + mh - 1);

            fill_rect(rp, mx0, my0, mx1, my1, (ULONG)ov->pen_well);

            {
                WORD bh = (WORD)(((LONG)(scr_bar + 1) * mh) / scr_h);
                if (bh < 3) bh = 3;
                fill_rect(rp, (WORD)(mx0 + 1), (WORD)(my0 + 1), (WORD)(mx1 - 1), (WORD)(my0 + bh), ov->pen_shine);
            }

            for (i = ov->all_wins.count - 1; i >= 0; i--) {
                McWindowEntry *e = &ov->all_wins.items[i];
                WORD wx0, wy0, wx1, wy1;
                int f_match = -1;
                int k;
                BOOL is_sel;

                if (e->scr != map_scr) continue;
                for (k = 0; k < n; k++) {
                    if (ov->filtered_idx[k] == i) {
                        f_match = k;
                        break;
                    }
                }
                if (f_match < 0) continue;

                is_sel = (f_match == ov->selected);
                wx0 = (WORD)(mx0 + ((LONG)e->left * mw) / scr_w);
                wy0 = (WORD)(my0 + ((LONG)e->top * mh) / scr_h);
                wx1 = (WORD)(mx0 + ((LONG)(e->left + e->width) * mw) / scr_w);
                wy1 = (WORD)(my0 + ((LONG)(e->top + e->height) * mh) / scr_h);

                if (wx0 < mx0 + 1) wx0 = (WORD)(mx0 + 1);
                if (wy0 < my0 + 1) wy0 = (WORD)(my0 + 1);
                if (wx1 > mx1 - 1) wx1 = (WORD)(mx1 - 1);
                if (wy1 > my1 - 1) wy1 = (WORD)(my1 - 1);
                if (wx1 - wx0 < 6 || wy1 - wy0 < 6) continue;

                fill_rect(rp, wx0, wy0, wx1, wy1, ov->pen_shadow);
                fill_rect(rp, (WORD)(wx0 + 1), (WORD)(wy0 + 1), (WORD)(wx1 - 1), (WORD)(wy1 - 1),
                          is_sel ? ov->pen_fill : ov->pen_bg);
                if (wx1 - wx0 > 24 && wy1 - wy0 > rp->TxHeight + 4) {
                    draw_text_clipped(rp, (WORD)(wx0 + 4), (WORD)(wy0 + rp->TxBaseline + 3),
                                      e->title, (WORD)(wx1 - wx0 - 8),
                                      is_sel ? ov->pen_filltext : ov->pen_text);
                }
                add_hit(wx0, wy0, wx1, wy1, HIT_MINIMAP_WIN, (WORD)f_match);
            }
        }
    }
}

static void render_overlay(McOverlay *ov) {
    struct RastPort *rp;
    WORD ix, iy, iw, ih;
    WORD top_h, bot_h, content_y, content_h;
    WORD btn_h, bx, by;
    char title_buf[64];
    char num_buf[12];

    if (!ov->is_open || !ov->win) return;
    rp = ov->win->RPort;
    ix = ov->win->BorderLeft;
    iy = ov->win->BorderTop;
    iw = (WORD)(ov->win->Width - ov->win->BorderLeft - ov->win->BorderRight);
    ih = (WORD)(ov->win->Height - ov->win->BorderTop - ov->win->BorderBottom);
    if (iw < 100 || ih < 80) return;

    btn_h = (WORD)(rp->TxHeight + 8);
    if (btn_h < 18) btn_h = 18;
    top_h = (WORD)(btn_h + 10);
    bot_h = (WORD)(btn_h + 10);

    clear_hits();

    /* Native Workbench background */
    fill_rect(rp, ix, iy, (WORD)(ix + iw - 1), (WORD)(iy + ih - 1), ov->pen_bg);

    /* Top toolbar */
    {
        WORD ty = (WORD)(iy + 5);
        WORD rx = (WORD)(ix + iw - 6);
        const char *ref_lbl = mc_str(MC_MSG_OV_BTN_REFRESH);
        const char *scr_lbl = ov->front_screen_only ? mc_str(MC_MSG_OV_SCR_CURRENT) : mc_str(MC_MSG_OV_SCR_ALL);
        const char *dock_lbl = !ov->cfg->dock_enabled ? mc_str(MC_MSG_OV_DOCK_OFF)
                             : (ov->cfg->dock_pos == MC_DOCK_BOTTOM) ? mc_str(MC_MSG_OV_DOCK_BOTTOM)
                             : (ov->cfg->dock_pos == MC_DOCK_LEFT)   ? mc_str(MC_MSG_OV_DOCK_LEFT)
                                                                     : mc_str(MC_MSG_OV_DOCK_RIGHT);
        const char *mode_lbl = (ov->cfg->mode == MC_MODE_THUMBNAILS)
                               ? mc_str(MC_MSG_OV_MODE_THUMB)
                               : mc_str(MC_MSG_OV_MODE_OVER);
        WORD w;

        SetAPen(rp, ov->pen_shadow);
        Move(rp, ix, (WORD)(iy + top_h - 2));
        Draw(rp, (WORD)(ix + iw - 1), (WORD)(iy + top_h - 2));
        SetAPen(rp, ov->pen_shine);
        Move(rp, ix, (WORD)(iy + top_h - 1));
        Draw(rp, (WORD)(ix + iw - 1), (WORD)(iy + top_h - 1));

        rt_strncpy(title_buf, mc_str(MC_MSG_OV_WINS_PREFIX), sizeof(title_buf));
        rt_fmt_s32(num_buf, ov->filtered_count);
        rt_strcat_safe(title_buf, num_buf, sizeof(title_buf));
        rt_strcat_safe(title_buf, ")", sizeof(title_buf));
        draw_text_clipped(rp, (WORD)(ix + 8),
                          (WORD)(ty + (btn_h - rp->TxHeight) / 2 + rp->TxBaseline),
                          title_buf, 90, ov->pen_text);

        w = (WORD)(TextLength(rp, (CONST_STRPTR)ref_lbl, rt_strlen(ref_lbl)) + 16);
        rx -= w;
        draw_amiga_button(ov, rp, rx, ty, btn_h, ref_lbl, FALSE, HIT_REFRESH_BTN, 0);
        rx -= 5;

        w = (WORD)(TextLength(rp, (CONST_STRPTR)scr_lbl, rt_strlen(scr_lbl)) + 16);
        rx -= w;
        draw_amiga_button(ov, rp, rx, ty, btn_h, scr_lbl, FALSE, HIT_SCREEN_BTN, 0);
        rx -= 5;

        w = (WORD)(TextLength(rp, (CONST_STRPTR)dock_lbl, rt_strlen(dock_lbl)) + 16);
        rx -= w;
        draw_amiga_button(ov, rp, rx, ty, btn_h, dock_lbl, ov->cfg->dock_enabled, HIT_DOCK_BTN, 0);
        rx -= 5;

        w = (WORD)(TextLength(rp, (CONST_STRPTR)mode_lbl, rt_strlen(mode_lbl)) + 16);
        rx -= w;
        draw_amiga_button(ov, rp, rx, ty, btn_h, mode_lbl, TRUE, HIT_MODE_BTN, 0);
        rx -= 8;

        /* AmigaOS 3.2 StringGadget-style search input field */
        {
            WORD fx0 = (WORD)(ix + 96);
            WORD fx1 = rx;
            if (fx1 - fx0 > 90) {
                WORD text_y = (WORD)(ty + (btn_h - rp->TxHeight) / 2 + rp->TxBaseline);
                WORD text_x = (WORD)(fx0 + 7);
                WORD text_max_w = (WORD)(fx1 - fx0 - 16);

                fill_rect(rp, fx0, ty, fx1, (WORD)(ty + btn_h - 1), (ULONG)ov->pen_input_bg);
                draw_bevel(rp, fx0, ty, fx1, (WORD)(ty + btn_h - 1),
                           ov->pen_shine, ov->pen_shadow, TRUE, FALSE);

                if (ov->filter[0]) {
                    WORD tw;
                    if (text_max_w > 24) {
                        WORD cx0 = (WORD)(fx1 - 19);
                        WORD cy0 = (WORD)(ty + 3);
                        WORD cx1 = (WORD)(fx1 - 4);
                        WORD cy1 = (WORD)(ty + btn_h - 4);
                        draw_clear_cross(ov, rp, cx0, cy0, cx1, cy1);
                        text_max_w -= 20;
                    }
                    draw_text_clipped(rp, text_x, text_y, ov->filter, text_max_w, ov->pen_shadow);
                    tw = (WORD)TextLength(rp, (CONST_STRPTR)ov->filter, rt_strlen(ov->filter));
                    if (tw < text_max_w - 4) {
                        WORD cur_x = (WORD)(text_x + tw + 1);
                        WORD cur_y0 = (WORD)(ty + 4);
                        WORD cur_y1 = (WORD)(ty + btn_h - 5);
                        fill_rect(rp, cur_x, cur_y0, (WORD)(cur_x + 4), cur_y1, ov->pen_fill);
                    }
                } else {
                    /* Draw subtle cursor + placeholder text */
                    fill_rect(rp, text_x, (WORD)(ty + 4), (WORD)(text_x + 1), (WORD)(ty + btn_h - 5), ov->pen_fill);
                    draw_text_clipped(rp, (WORD)(text_x + 5), text_y,
                                      mc_str(MC_MSG_OV_SEARCH_HINT),
                                      (WORD)(text_max_w - 5), (ULONG)ov->pen_placeholder);
                }
            }
        }
    }

    content_y = (WORD)(iy + top_h);
    content_h = (WORD)(ih - top_h - bot_h);
    if (content_h >= 40) {
        if (ov->cfg->mode == MC_MODE_THUMBNAILS) {
            draw_mode_thumbnails(ov, rp, ix, content_y, iw, content_h);
        } else {
            draw_mode_overview(ov, rp, ix, content_y, iw, content_h);
        }
    }

    /* Bottom action bar */
    {
        WORD bot_y = (WORD)(iy + ih - bot_h);
        int per_page = g_grid_cols * g_grid_rows;
        SetAPen(rp, ov->pen_shadow);
        Move(rp, ix, bot_y);
        Draw(rp, (WORD)(ix + iw - 1), bot_y);
        SetAPen(rp, ov->pen_shine);
        Move(rp, ix, (WORD)(bot_y + 1));
        Draw(rp, (WORD)(ix + iw - 1), (WORD)(bot_y + 1));

        bx = (WORD)(ix + 6);
        by = (WORD)(bot_y + 5);
        bx += draw_amiga_button(ov, rp, bx, by, btn_h, mc_str(MC_MSG_OV_ACT_SWITCH), TRUE, HIT_ACT_SWITCH, 0) + 5;
        bx += draw_amiga_button(ov, rp, bx, by, btn_h, mc_str(MC_MSG_OV_ACT_LEFT), FALSE, HIT_ACT_LEFT, 0) + 5;
        bx += draw_amiga_button(ov, rp, bx, by, btn_h, mc_str(MC_MSG_OV_ACT_RIGHT), FALSE, HIT_ACT_RIGHT, 0) + 5;
        bx += draw_amiga_button(ov, rp, bx, by, btn_h, mc_str(MC_MSG_OV_ACT_MAX), FALSE, HIT_ACT_MAX, 0) + 5;
        bx += draw_amiga_button(ov, rp, bx, by, btn_h, mc_str(MC_MSG_OV_ACT_CENTER), FALSE, HIT_ACT_CENTER, 0) + 5;
        bx += draw_amiga_button(ov, rp, bx, by, btn_h, mc_str(MC_MSG_OV_ACT_CLOSE), FALSE, HIT_ACT_CLOSE, 0) + 8;

        if (per_page > 0 && ov->filtered_count > per_page) {
            int first_vis = ov->scroll_row * g_grid_cols + 1;
            int last_vis = first_vis + per_page - 1;
            char pg[28];
            char nb[12];
            if (last_vis > ov->filtered_count) last_vis = ov->filtered_count;
            if (first_vis > ov->filtered_count) first_vis = ov->filtered_count;
            bx += draw_amiga_button(ov, rp, bx, by, btn_h, "<", ov->scroll_row > 0, HIT_PAGE_PREV, 0) + 3;
            bx += draw_amiga_button(ov, rp, bx, by, btn_h, ">", last_vis < ov->filtered_count, HIT_PAGE_NEXT, 0) + 5;
            rt_fmt_s32(pg, first_vis);
            rt_strcat_safe(pg, "-", sizeof(pg));
            rt_fmt_s32(nb, last_vis);
            rt_strcat_safe(pg, nb, sizeof(pg));
            rt_strcat_safe(pg, "/", sizeof(pg));
            rt_fmt_s32(nb, ov->filtered_count);
            rt_strcat_safe(pg, nb, sizeof(pg));
            {
                WORD ptw = (WORD)(TextLength(rp, (CONST_STRPTR)pg, rt_strlen(pg)) + 8);
                if ((ix + iw) - bx > ptw + 12) {
                    draw_text_clipped(rp, bx, (WORD)(by + (btn_h - rp->TxHeight) / 2 + rp->TxBaseline),
                                      pg, ptw, ov->pen_text);
                    bx = (WORD)(bx + ptw);
                }
            }
        }

        if ((ix + iw) - bx > 80 && ov->filtered_count > 0 && ov->selected >= 0 && ov->selected < ov->filtered_count) {
            McWindowEntry *se = &ov->all_wins.items[ov->filtered_idx[ov->selected]];
            draw_text_clipped(rp, bx,
                              (WORD)(by + (btn_h - rp->TxHeight) / 2 + rp->TxBaseline),
                              se->title, (WORD)((ix + iw) - bx - 6), ov->pen_text);
        }
    }
}

void overlay_init(McOverlay *ov, McConfig *cfg, struct MsgPort *reply_port) {
    memset(ov, 0, sizeof(*ov));
    ov->cfg = cfg;
    ov->reply_port = reply_port;
    ov->front_screen_only = FALSE;
}

void overlay_shutdown(McOverlay *ov) {
    overlay_close(ov);
    free_scale_tmp(ov);
}

BOOL overlay_open(McOverlay *ov) {
    struct Screen *scr;
    struct TagItem tags[18];
    WORD wx, wy, ww, wh;
    ULONG lock;

    if (ov->is_open) return TRUE;

    scr = win_mgr_home_screen(ov->cfg->all_screens);
    if (!scr) return FALSE;
    {
        BOOL behind;
        lock = LockIBase(0);
        behind = (BOOL)(scr != IntuitionBase->FirstScreen);
        UnlockIBase(lock);
        if (behind) ScreenToFront(scr);      /* asked for over a private screen */
    }

    win_mgr_capture_front_screen(NULL, ov->cfg->snapshots);

    ov->scr = scr;
    alloc_palette(ov);

    if (ov->has_geom && ov->win_w <= scr->Width && ov->win_h <= scr->Height) {
        wx = ov->win_x;
        wy = ov->win_y;
        ww = ov->win_w;
        wh = ov->win_h;
        if (wx < 0) wx = 0;
        if (wy < scr->BarHeight + 1) wy = (WORD)(scr->BarHeight + 1);
        if (wx + ww > scr->Width) wx = (WORD)(scr->Width - ww);
        if (wy + wh > scr->Height) wy = (WORD)(scr->Height - wh);
    } else {
        ww = (WORD)((scr->Width * 76) / 100);
        wh = (WORD)((scr->Height * 76) / 100);
        if (ww > 980) ww = 980;
        if (wh > 680) wh = 680;
        if (ww < 520) ww = (scr->Width >= 520) ? 520 : scr->Width;
        if (wh < 320) wh = (scr->Height >= 320) ? 320 : scr->Height;
        wx = (WORD)((scr->Width - ww) / 2);
        wy = (WORD)(scr->BarHeight + 1 + ((scr->Height - (scr->BarHeight + 1) - wh) / 2));
        if (wy < scr->BarHeight + 1) wy = (WORD)(scr->BarHeight + 1);
    }

    tags[0].ti_Tag  = WA_CustomScreen;  tags[0].ti_Data  = (ULONG)scr;
    tags[1].ti_Tag  = WA_Left;          tags[1].ti_Data  = (ULONG)wx;
    tags[2].ti_Tag  = WA_Top;           tags[2].ti_Data  = (ULONG)wy;
    tags[3].ti_Tag  = WA_Width;         tags[3].ti_Data  = (ULONG)ww;
    tags[4].ti_Tag  = WA_Height;        tags[4].ti_Data  = (ULONG)wh;
    tags[5].ti_Tag  = WA_MinWidth;      tags[5].ti_Data  = 460;
    tags[6].ti_Tag  = WA_MinHeight;     tags[6].ti_Data  = 240;
    tags[7].ti_Tag  = WA_MaxWidth;      tags[7].ti_Data  = (ULONG)scr->Width;
    tags[8].ti_Tag  = WA_MaxHeight;     tags[8].ti_Data  = (ULONG)scr->Height;
    tags[9].ti_Tag  = WA_Title;         tags[9].ti_Data  = (ULONG)"Amigravity " MC_VERSION;
    tags[10].ti_Tag = WA_DragBar;       tags[10].ti_Data = TRUE;
    tags[11].ti_Tag = WA_CloseGadget;   tags[11].ti_Data = TRUE;
    tags[12].ti_Tag = WA_DepthGadget;   tags[12].ti_Data = TRUE;
    tags[13].ti_Tag = WA_SizeGadget;    tags[13].ti_Data = TRUE;
    tags[14].ti_Tag = WA_SizeBBottom;   tags[14].ti_Data = TRUE;
    tags[15].ti_Tag = WA_Activate;      tags[15].ti_Data = TRUE;
    tags[16].ti_Tag = WA_SimpleRefresh; tags[16].ti_Data = TRUE;
    tags[17].ti_Tag = WA_IDCMP;
    tags[17].ti_Data = IDCMP_RAWKEY | IDCMP_VANILLAKEY | IDCMP_MOUSEBUTTONS |
                       IDCMP_CLOSEWINDOW | IDCMP_NEWSIZE | IDCMP_REFRESHWINDOW;
    /* Note: add TAG_DONE properly - let's resize tags array to 19 */
    {
        struct TagItem wtags[19];
        int i;
        for (i = 0; i < 18; i++) wtags[i] = tags[i];
        wtags[18].ti_Tag = TAG_DONE;
        wtags[18].ti_Data = 0;
        ov->win = rt_open_window(wtags);
    }

    if (!ov->win) {
        free_palette(ov);
        ov->scr = NULL;
        return FALSE;
    }

    if (ov->dri && ov->dri->dri_Font) {
        SetFont(ov->win->RPort, ov->dri->dri_Font);
    } else if (scr->RastPort.Font) {
        SetFont(ov->win->RPort, scr->RastPort.Font);
    }

    ov->is_open = TRUE;
    ov->thumbs_due = FALSE;
    ov->filter[0] = '\0';
    ov->filter_len = 0;
    ov->scroll_row = 0;
    ov->selected = 0;

    refresh_window_list(ov);
    if (ov->filtered_count > 1 && ov->all_wins.items[ov->filtered_idx[0]].is_active) {
        ov->selected = 1;
    }
    render_overlay(ov);
    return TRUE;
}

void overlay_tick(McOverlay *ov) {
    ULONG before;
    if (!ov->is_open || !ov->win || !ov->cfg->ops_refresh) return;
    before = ov->list_sig;
    refresh_window_list(ov);
    if (ov->list_sig != before) {
        ov->thumbs_due = TRUE;
        render_overlay(ov);
    } else if (ov->thumbs_due) {
        /* a second later, so that a new window has drawn itself; only what is
         * not covered gets copied, so this window never ends up in a picture */
        ov->thumbs_due = FALSE;
        if (ov->cfg->snapshots) {
            win_mgr_capture_front_screen(ov->win, TRUE);
            refresh_window_list(ov);
            render_overlay(ov);
        }
    }
}

void overlay_close(McOverlay *ov) {
    if (!ov->is_open) return;
    if (ov->win) {
        ov->has_geom = TRUE;
        ov->win_x = ov->win->LeftEdge;
        ov->win_y = ov->win->TopEdge;
        ov->win_w = ov->win->Width;
        ov->win_h = ov->win->Height;
        rt_close_window(ov->win);
        ov->win = NULL;
    }
    free_palette(ov);
    ov->scr = NULL;
    ov->is_open = FALSE;
    clear_hits();
}

static struct Window *selected_target(McOverlay *ov) {
    if (ov->selected < 0 || ov->selected >= ov->filtered_count) return NULL;
    return ov->all_wins.items[ov->filtered_idx[ov->selected]].win;
}

static BOOL perform_action(McOverlay *ov, UBYTE action_kind, WORD idx, BOOL *out_dock_changed) {
    struct Window *target;
    if (idx >= 0 && idx < ov->filtered_count) {
        ov->selected = idx;
    }
    target = selected_target(ov);

    switch (action_kind) {
        case HIT_MODE_BTN:
            ov->cfg->mode = (ov->cfg->mode == MC_MODE_THUMBNAILS) ? MC_MODE_OVERVIEW : MC_MODE_THUMBNAILS;
            ov->scroll_row = 0;
            render_overlay(ov);
            return TRUE;
        case HIT_DOCK_BTN:
            if (!ov->cfg->dock_enabled) {
                ov->cfg->dock_enabled = TRUE;
                ov->cfg->dock_pos = MC_DOCK_BOTTOM;
            } else if (ov->cfg->dock_pos == MC_DOCK_BOTTOM) {
                ov->cfg->dock_pos = MC_DOCK_RIGHT;
            } else if (ov->cfg->dock_pos == MC_DOCK_RIGHT) {
                ov->cfg->dock_pos = MC_DOCK_LEFT;
            } else {
                ov->cfg->dock_enabled = FALSE;
            }
            if (out_dock_changed) *out_dock_changed = TRUE;
            render_overlay(ov);
            return TRUE;
        case HIT_SCREEN_BTN:
            ov->front_screen_only = !ov->front_screen_only;
            ov->scroll_row = 0;
            refresh_window_list(ov);
            render_overlay(ov);
            return TRUE;
        case HIT_REFRESH_BTN:
            refresh_window_list(ov);
            render_overlay(ov);
            return TRUE;
        case HIT_FILTER_CLEAR:
            ov->filter[0] = '\0';
            ov->filter_len = 0;
            ov->scroll_row = 0;
            apply_filter(ov);
            render_overlay(ov);
            return TRUE;
        case HIT_CARD:
            if (idx >= 0 && idx < ov->filtered_count) {
                if (ov->selected == idx) {
                    overlay_close(ov);
                    if (target) win_mgr_switch_to(target);
                    return FALSE;
                }
                ov->selected = idx;
                render_overlay(ov);
            }
            return TRUE;
        case HIT_ACT_SWITCH:
            overlay_close(ov);
            if (target) win_mgr_switch_to(target);
            return FALSE;
        case HIT_MINIMAP_WIN:
            if (idx >= 0 && idx < ov->filtered_count) {
                if (ov->selected == idx) {
                    overlay_close(ov);
                    if (target) win_mgr_switch_to(target);
                    return FALSE;
                }
                ov->selected = idx;
                render_overlay(ov);
            }
            return TRUE;
        case HIT_ACT_LEFT:
            overlay_close(ov);
            if (target) win_mgr_snap(target, MC_SNAP_LEFT);
            return FALSE;
        case HIT_ACT_RIGHT:
            overlay_close(ov);
            if (target) win_mgr_snap(target, MC_SNAP_RIGHT);
            return FALSE;
        case HIT_ACT_MAX:
            overlay_close(ov);
            if (target) win_mgr_snap(target, MC_SNAP_MAX);
            return FALSE;
        case HIT_ACT_CENTER:
            overlay_close(ov);
            if (target) win_mgr_snap(target, MC_SNAP_CENTER);
            return FALSE;
        case HIT_CARD_CLOSE:
        case HIT_ACT_CLOSE:
            if (target) {
                win_mgr_close_window(target, ov->reply_port);
                Delay(5);
                refresh_window_list(ov);
                render_overlay(ov);
            }
            return TRUE;
        case HIT_PAGE_PREV:
            if (ov->scroll_row > 0) {
                int nr = ov->scroll_row - g_grid_rows;
                if (nr < 0) nr = 0;
                ov->scroll_row = nr;
                ov->selected = nr * g_grid_cols;
                render_overlay(ov);
            }
            return TRUE;
        case HIT_PAGE_NEXT:
            if (g_grid_cols > 0 && g_grid_rows > 0) {
                int per_page = g_grid_cols * g_grid_rows;
                int next_idx = (ov->scroll_row + g_grid_rows) * g_grid_cols;
                if (next_idx < ov->filtered_count) {
                    ov->scroll_row += g_grid_rows;
                    ov->selected = next_idx;
                    if (ov->selected >= ov->filtered_count) ov->selected = ov->filtered_count - 1;
                    (void)per_page;
                    render_overlay(ov);
                }
            }
            return TRUE;
        default:
            return TRUE;
    }
}

BOOL overlay_handle_events(McOverlay *ov, BOOL *out_dock_changed) {
    struct IntuiMessage *im;
    BOOL keep_open = TRUE;

    if (out_dock_changed) *out_dock_changed = FALSE;
    if (!ov->is_open || !ov->win) return FALSE;

    while (ov->is_open && (im = (struct IntuiMessage *)GetMsg(ov->win->UserPort)) != NULL) {
        ULONG cls = im->Class;
        UWORD code = im->Code;
        WORD mx = im->MouseX;
        WORD my = im->MouseY;
        ReplyMsg((struct Message *)im);

        if (cls == IDCMP_CLOSEWINDOW) {
            overlay_close(ov);
            keep_open = FALSE;
            break;
        } else if (cls == IDCMP_NEWSIZE) {
            render_overlay(ov);
        } else if (cls == IDCMP_REFRESHWINDOW) {
            BeginRefresh(ov->win);
            render_overlay(ov);
            EndRefresh(ov->win, TRUE);
        } else if (cls == IDCMP_MOUSEBUTTONS) {
            if (code == SELECTDOWN) {
                const HitBox *hb = find_hit(mx, my);
                if (hb) {
                    keep_open = perform_action(ov, hb->kind, hb->index, out_dock_changed);
                    if (!keep_open) break;
                }
            }
        } else if (cls == IDCMP_RAWKEY) {
            if (code == RAWKEY_ESC) {
                overlay_close(ov);
                keep_open = FALSE;
                break;
            } else if (code == RAWKEY_TAB) {
                keep_open = perform_action(ov, HIT_MODE_BTN, -1, out_dock_changed);
            } else if (code == RAWKEY_F1) {
                if (ov->cfg->mode != MC_MODE_THUMBNAILS) {
                    ov->cfg->mode = MC_MODE_THUMBNAILS;
                    ov->scroll_row = 0;
                    render_overlay(ov);
                }
            } else if (code == RAWKEY_F2) {
                if (ov->cfg->mode != MC_MODE_OVERVIEW) {
                    ov->cfg->mode = MC_MODE_OVERVIEW;
                    ov->scroll_row = 0;
                    render_overlay(ov);
                }
            } else if (code == RAWKEY_F4) {
                keep_open = perform_action(ov, HIT_SCREEN_BTN, -1, out_dock_changed);
            } else if (code == RAWKEY_F5) {
                keep_open = perform_action(ov, HIT_ACT_LEFT, -1, out_dock_changed);
                if (!keep_open) break;
            } else if (code == RAWKEY_F6) {
                keep_open = perform_action(ov, HIT_ACT_RIGHT, -1, out_dock_changed);
                if (!keep_open) break;
            } else if (code == RAWKEY_F7) {
                keep_open = perform_action(ov, HIT_ACT_MAX, -1, out_dock_changed);
                if (!keep_open) break;
            } else if (code == RAWKEY_F8) {
                keep_open = perform_action(ov, HIT_ACT_CENTER, -1, out_dock_changed);
                if (!keep_open) break;
            } else if (code == RAWKEY_DEL) {
                keep_open = perform_action(ov, HIT_ACT_CLOSE, -1, out_dock_changed);
            } else if (code == RAWKEY_RETURN || code == RAWKEY_ENTER) {
                keep_open = perform_action(ov, HIT_ACT_SWITCH, -1, out_dock_changed);
                if (!keep_open) break;
            } else if (code == RAWKEY_LEFT) {
                if (ov->filtered_count > 0) {
                    ov->selected = (ov->selected > 0) ? (ov->selected - 1) : (ov->filtered_count - 1);
                    render_overlay(ov);
                }
            } else if (code == RAWKEY_RIGHT) {
                if (ov->filtered_count > 0) {
                    ov->selected = (ov->selected + 1 < ov->filtered_count) ? (ov->selected + 1) : 0;
                    render_overlay(ov);
                }
            } else if (code == RAWKEY_UP) {
                if (ov->filtered_count > 0) {
                    int ns = ov->selected - g_grid_cols;
                    if (ns < 0) ns = 0;
                    ov->selected = ns;
                    render_overlay(ov);
                }
            } else if (code == RAWKEY_DOWN) {
                if (ov->filtered_count > 0) {
                    int ns = ov->selected + g_grid_cols;
                    if (ns >= ov->filtered_count) ns = ov->filtered_count - 1;
                    ov->selected = ns;
                    render_overlay(ov);
                }
            } else if (code == RAWKEY_BACKSPACE) {
                if (ov->filter_len > 0) {
                    ov->filter[--ov->filter_len] = '\0';
                    ov->scroll_row = 0;
                    apply_filter(ov);
                    render_overlay(ov);
                }
            }
        } else if (cls == IDCMP_VANILLAKEY) {
            if (code == 27) {
                overlay_close(ov);
                keep_open = FALSE;
                break;
            } else if (code == '\t') {
                keep_open = perform_action(ov, HIT_MODE_BTN, -1, out_dock_changed);
            } else if (code == '\r' || code == '\n') {
                keep_open = perform_action(ov, HIT_ACT_SWITCH, -1, out_dock_changed);
                if (!keep_open) break;
            } else if (code == 8) {
                if (ov->filter_len > 0) {
                    ov->filter[--ov->filter_len] = '\0';
                    ov->scroll_row = 0;
                    apply_filter(ov);
                    render_overlay(ov);
                }
            } else if (code == 127) {
                keep_open = perform_action(ov, HIT_ACT_CLOSE, -1, out_dock_changed);
            } else if (code >= 32 && code < 127) {
                if (ov->filter_len + 1 < (int)sizeof(ov->filter)) {
                    ov->filter[ov->filter_len++] = (char)code;
                    ov->filter[ov->filter_len] = '\0';
                    ov->scroll_row = 0;
                    apply_filter(ov);
                    render_overlay(ov);
                }
            }
        }
    }

    return keep_open;
}
