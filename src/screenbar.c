#include "screenbar.h"
#include "plug_call.h"
#include "amiga_rt.h"
#include "win_mgr.h"
#include "../sdk/mcbar.h"
#include "rmb_trap.h"
#include "gfx_scale.h"
#include "icon_cache.h"

#define MC_BTN_MAX_W (MC_SYSBTN_W + 8)

#include <dos/dos.h>
#include <exec/execbase.h>
#include <proto/dos.h>

#include <proto/exec.h>
#include <proto/intuition.h>
#include <proto/graphics.h>
#include <intuition/intuitionbase.h>
#include <intuition/screens.h>
#include <intuition/imageclass.h>
#include <exec/memory.h>
#include <utility/tagitem.h>

extern struct IntuitionBase *IntuitionBase;
extern struct GfxBase *GfxBase;
extern struct DosLibrary *DOSBase;
extern struct ExecBase *SysBase;

static void sb_rect(struct RastPort *rp, WORD x0, WORD y0, WORD x1, WORD y1, ULONG pen) {
    if (x1 < x0 || y1 < y0) return;
    SetAPen(rp, pen);
    RectFill(rp, x0, y0, x1, y1);
}

static void sb_alloc_pens(McScreenBar *sb) {
    struct ColorMap *cm = sb->scr->ViewPort.ColorMap;
    struct TagItem tags[3];
    LONG p;

    sb->pen_bar_bg = 2;
    sb->pen_bar_fg = 1;
    sb->pen_shine  = 2;
    sb->pen_shadow = 1;
    sb->pen_fill   = 3;
    sb->pen_trim   = 1;

    sb->dri = GetScreenDrawInfo(sb->scr);
    if (sb->dri && sb->dri->dri_NumPens > 0) {
        if (sb->dri->dri_NumPens > SHINEPEN)     sb->pen_shine  = sb->dri->dri_Pens[SHINEPEN];
        if (sb->dri->dri_NumPens > SHADOWPEN)    sb->pen_shadow = sb->dri->dri_Pens[SHADOWPEN];
        if (sb->dri->dri_NumPens > FILLPEN)      sb->pen_fill   = sb->dri->dri_Pens[FILLPEN];
        if (sb->dri->dri_NumPens > BARTRIMPEN)   sb->pen_trim   = sb->dri->dri_Pens[BARTRIMPEN];
        if (sb->dri->dri_NumPens > BARBLOCKPEN)  sb->pen_bar_bg = sb->dri->dri_Pens[BARBLOCKPEN];
        else if (sb->dri->dri_NumPens > SHINEPEN) sb->pen_bar_bg = sb->dri->dri_Pens[SHINEPEN];
        if (sb->dri->dri_NumPens > BARDETAILPEN) sb->pen_bar_fg = sb->dri->dri_Pens[BARDETAILPEN];
        else if (sb->dri->dri_NumPens > SHADOWPEN) sb->pen_bar_fg = sb->dri->dri_Pens[SHADOWPEN];
    }

    tags[0].ti_Tag = OBP_Precision; tags[0].ti_Data = PRECISION_IMAGE;
    tags[1].ti_Tag = OBP_FailIfBad; tags[1].ti_Data = FALSE;
    tags[2].ti_Tag = TAG_DONE;      tags[2].ti_Data = 0;
    p = ObtainBestPenA(cm, 0x38383838UL, 0x78787878UL, 0xD8D8D8D8UL, tags);
    if (p >= 0) {
        sb->pen_accent = p;
        sb->accent_alloc = TRUE;
    } else {
        sb->pen_accent = sb->pen_fill;
        sb->accent_alloc = FALSE;
    }
}

static void sb_free_pens(McScreenBar *sb) {
    if (sb->scr && sb->accent_alloc && sb->pen_accent >= 0) {
        ReleasePen(sb->scr->ViewPort.ColorMap, (ULONG)sb->pen_accent);
        sb->accent_alloc = FALSE;
    }
    if (sb->dri && sb->scr) {
        FreeScreenDrawInfo(sb->scr, sb->dri);
        sb->dri = NULL;
    }
}

/* The buttons to show. A bar with nothing on it gets the Ops button, or there
 * would be nothing to right-click. */
static UBYTE sb_icons(const McScreenBar *sb) {
    UBYTE icons = (UBYTE)(sb->cfg->screenbar_icons & (MC_BAR_OPS | MC_BAR_THUMBS | MC_BAR_MAP));
    return (icons || sb->plug_total) ? icons : MC_BAR_OPS;
}

static int sb_icon_count(const McScreenBar *sb) {
    UBYTE icons = sb_icons(sb);
    return (icons & 1) + ((icons >> 1) & 1) + ((icons >> 2) & 1);
}

static WORD sb_btn_width(const McScreenBar *sb, WORD bar_h) {
    WORD w = (WORD)(bar_h + 5);
    if (sb->sys_w) {                               /* spaced like window gadgets */
        w = (WORD)(sb->sys_w + 6);
        return (WORD)(sb->pictures && w < bar_h + 1 ? bar_h + 1 : w);
    }
    if (w < 17) w = 17;
    if (sb_icon_count(sb) < 2 && w < 19) w = 19;
    return w;
}

/* ---- *.mcbar plugins ------------------------------------------------- */

static BOOL has_mcbar_suffix(const char *name) {
    ULONG n = rt_strlen(name);
    return n > 6 && n < 32 && rt_stricmp(name + n - 6, ".mcbar") == 0;
}

/* Is this plugin file named in the comma separated list of hidden ones? */
static BOOL plugin_hidden(const char *list, const char *file) {
    ULONG base = rt_strlen(file) - 6; /* without ".mcbar" */
    while (*list) {
        const char *end = list;
        while (*end && *end != ',') end++;
        if ((ULONG)(end - list) == base && rt_strnicmp(list, file, base) == 0) return TRUE;
        list = *end ? end + 1 : end;
    }
    return FALSE;
}

/* Loads PROGDIR:Plugins/#?.mcbar, ordered by file name. */
static void plugins_load(McScreenBar *sb) {
    char names[MC_MAX_BAR_PLUGINS][32];
    char dir[200], path[240];
    struct FileInfoBlock *fib;
    BPTR lock;
    int count = 0, i, j;

    if (sb->plug_loaded) return;
    sb->plug_loaded = TRUE;

    lock = Lock((CONST_STRPTR)"PROGDIR:Plugins", ACCESS_READ);
    if (!lock) return;
    fib = (struct FileInfoBlock *)AllocDosObject(DOS_FIB, NULL);
    /* The library loader runs in another process, where PROGDIR: would mean
     * something else, so build a full path. */
    if (fib && NameFromLock(lock, (STRPTR)dir, sizeof(dir)) && Examine(lock, fib)) {
        while (ExNext(lock, fib)) {
            const char *n = (const char *)fib->fib_FileName;
            if (fib->fib_DirEntryType > 0 || !has_mcbar_suffix(n)) continue;
            for (i = 0; i < count && rt_stricmp(names[i], n) < 0; i++) { }
            if (i >= MC_MAX_BAR_PLUGINS) continue;
            if (count < MC_MAX_BAR_PLUGINS) count++;
            for (j = count - 1; j > i; j--) rt_strncpy(names[j], names[j - 1], 32);
            rt_strncpy(names[i], n, 32);
        }
    }
    if (fib) FreeDosObject(DOS_FIB, fib);
    UnLock(lock);

    for (i = 0; i < count; i++) {
        struct Library *lib;
        McBarSlot *s;
        rt_strncpy(path, dir, sizeof(path));
        if (!AddPart((STRPTR)path, (CONST_STRPTR)names[i], sizeof(path))) continue;
        lib = OpenLibrary((CONST_STRPTR)path, 0);
        if (!lib) continue;
        if (plug_call(lib, MCBAR_LVO_QUERY, 0, 0, 0) != MCBAR_API_VERSION) {
            CloseLibrary(lib);
            continue;
        }
        s = &sb->plug[sb->plug_count++];
        s->lib = lib;
        rt_strncpy(s->name, names[i], sizeof(s->name));
    }
}

static void plugins_unload(McScreenBar *sb) {
    int i;
    for (i = 0; i < sb->plug_count; i++) {
        struct Library *lib;
        CloseLibrary(sb->plug[i].lib);
        /* Flush it now, so a replaced file is picked up on the next start. */
        Forbid();
        lib = (struct Library *)FindName(&SysBase->LibList, (CONST_STRPTR)sb->plug[i].name);
        if (lib && lib->lib_OpenCnt == 0) RemLibrary(lib);
        Permit();
    }
    sb->plug_count = 0;
    sb->plug_loaded = FALSE;
}

static struct TextFont *sb_font(const McScreenBar *sb) {
    return (sb->dri && sb->dri->dri_Font) ? sb->dri->dri_Font : sb->scr->RastPort.Font;
}

static void plugins_create(McScreenBar *sb) {
    struct McBarInfo info;
    struct RastPort meas;
    WORD bar_h = (WORD)(sb->scr->BarHeight + 1);
    WORD x = 3;
    int i;

    if (bar_h < 12) bar_h = 12;
    if (bar_h > 28) bar_h = 28;
    info.struct_size = sizeof(info);
    info.api_version = MCBAR_API_VERSION;
    info.screen = sb->scr;
    info.dri = sb->dri;
    info.height = (UWORD)bar_h;
    info.pen_bg = sb->pen_bar_bg;
    info.pen_fg = sb->pen_bar_fg;
    info.pen_shine = sb->pen_shine;
    info.pen_shadow = sb->pen_shadow;
    info.pen_fill = sb->pen_fill;

    InitRastPort(&meas);
    SetFont(&meas, sb_font(sb));
    rt_strncpy(sb->last_hide, sb->cfg->screenbar_hide, sizeof(sb->last_hide));

    for (i = 0; i < sb->plug_count; i++) {
        McBarSlot *s = &sb->plug[i];
        ULONG w;
        s->x = x;
        s->w = 0;
        s->inst = 0;
        if (plugin_hidden(sb->cfg->screenbar_hide, s->name)) continue;
        s->inst = plug_call(s->lib, MCBAR_LVO_CREATE, (ULONG)&info, 0, 0);
        if (!s->inst) continue;
        w = plug_call(s->lib, MCBAR_LVO_WIDTH, s->inst, (ULONG)&meas, 0);
        /* Never let plugins take more than half of the title bar. */
        if (w == 0 || (ULONG)(x - 3) + w > (ULONG)(sb->scr->Width / 2)) continue;
        s->w = (WORD)w;
        x = (WORD)(x + s->w);
    }
    sb->plug_total = (WORD)(x - 3);
}

static void plugins_dispose(McScreenBar *sb) {
    int i;
    for (i = 0; i < sb->plug_count; i++) {
        McBarSlot *s = &sb->plug[i];
        if (s->inst) plug_call(s->lib, MCBAR_LVO_DISPOSE, s->inst, 0, 0);
        s->inst = 0;
        s->w = 0;
    }
    sb->plug_total = 0;
}

static void plugin_draw(McScreenBar *sb, McBarSlot *s) {
    struct RastPort *rp = sb->win->RPort;
    if (!s->w) return;
    sb_rect(rp, s->x, 0, (WORD)(s->x + s->w - 1), (WORD)(sb->win->Height - 2), sb->pen_bar_bg);
    SetFont(rp, sb_font(sb));
    SetDrMd(rp, JAM1);
    plug_call(s->lib, MCBAR_LVO_RENDER, s->inst, (ULONG)rp, (ULONG)s->x);
}

static void plugins_tick(McScreenBar *sb) {
    struct DateStamp ds;
    LONG sec;
    int i;

    DateStamp(&ds);
    sec = ds.ds_Minute * 60 + ds.ds_Tick / TICKS_PER_SECOND;
    if (sec == sb->plug_last_sec) return;
    sb->plug_last_sec = sec;

    for (i = 0; i < sb->plug_count; i++) {
        McBarSlot *s = &sb->plug[i];
        if (s->w && plug_call(s->lib, MCBAR_LVO_TICK, s->inst, 0, 0)) plugin_draw(sb, s);
    }
}

/* Passes a left click to the plugin under mx; FALSE if there is none. */
static BOOL plugins_click(McScreenBar *sb, WORD mx) {
    int i;
    for (i = 0; i < sb->plug_count; i++) {
        McBarSlot *s = &sb->plug[i];
        if (!s->w || mx < s->x || mx >= s->x + s->w) continue;
        if (plug_call(s->lib, MCBAR_LVO_CLICK, s->inst, 0, (ULONG)(mx - s->x))) plugin_draw(sb, s);
        return TRUE;
    }
    return FALSE;
}

static void compute_sb_geometry(const McScreenBar *sb, struct Screen *scr,
                                WORD *out_x, WORD *out_y, WORD *out_w, WORD *out_h) {
    WORD bar_h = (WORD)(scr->BarHeight + 1);
    WORD bw;
    WORD sb_w;
    WORD right_limit = (WORD)(scr->Width - 26);
    struct Gadget *gg;

    if (bar_h < 12) bar_h = 12;
    if (bar_h > 28) bar_h = 28;
    bw = sb_btn_width(sb, bar_h);
    {
        int n = sb_icon_count(sb);
        sb_w = (WORD)(n ? n * (bw + 2) + 2 : 4);
    }
    sb_w = (WORD)(sb_w + sb->plug_total);

    for (gg = scr->FirstGadget; gg != NULL; gg = gg->NextGadget) {
        if ((gg->GadgetType & GTYP_SYSTYPEMASK) == GTYP_SDEPTH) {
            WORD gx = (gg->Flags & GFLG_RELRIGHT) ? (WORD)(scr->Width + gg->LeftEdge) : gg->LeftEdge;
            if (gx > scr->Width / 2) {
                right_limit = (WORD)(gx - 2);
            }
            break;
        }
    }

    right_limit = (WORD)(right_limit - (WORD)sb->cfg->screenbar_offset);
    *out_w = sb_w;
    *out_h = bar_h;
    *out_x = (WORD)(right_limit - sb_w);
    *out_y = 0;
    if (*out_x < 40) *out_x = 40;
}

/* ---- plain symbols, for any palette and bar height ---------------------- */

static void sb_frame(struct RastPort *rp, WORD x0, WORD y0, WORD x1, WORD y1, ULONG pen) {
    sb_rect(rp, x0, y0, x1, y0, pen);
    sb_rect(rp, x0, y1, x1, y1, pen);
    sb_rect(rp, x0, y0, x0, y1, pen);
    sb_rect(rp, x1, y0, x1, y1, pen);
}

/* Drawn in the title bar's own text and background pens, so it is as readable as
 * the screen title. The button under the mouse gets a frame. */
static void draw_symbol(const McScreenBar *sb, struct RastPort *rp, int bit,
                        WORD x, WORD bw, WORD bar_h) {
    ULONG fg = sb->pen_bar_fg;
    ULONG bg = sb->pen_bar_bg;
    WORD h = (WORD)((bar_h * 9 / 16) | 1);
    WORD w = (WORD)((h * 5 / 4) | 1);
    WORD x0, y0, x1, y1, t;

    if (sb->scr->Width > 2 * sb->scr->Height) w = (WORD)((w * 3 / 2) | 1);   /* tall pixels */
    if (w > bw - 4) w = (WORD)((bw - 5) | 1);
    x0 = (WORD)(x + (bw - w) / 2);
    y0 = (WORD)((bar_h - 1 - h) / 2);
    x1 = (WORD)(x0 + w - 1);
    y1 = (WORD)(y0 + h - 1);
    t = (WORD)(h / 6);                       /* title bar below the frame line */

    if (sb->hover_btn == bit) sb_frame(rp, x, 0, (WORD)(x + bw - 1), (WORD)(bar_h - 2), fg);

    if (bit == MC_BAR_OPS) {                 /* two windows, one over the other */
        WORD sx = (WORD)(w / 3), sy = (WORD)(h / 3);
        sb_frame(rp, x0, y0, (WORD)(x1 - sx), (WORD)(y1 - sy), fg);
        sb_rect(rp, x0, y0, (WORD)(x1 - sx), (WORD)(y0 + t), fg);
        sb_rect(rp, (WORD)(x0 + sx - 1), (WORD)(y0 + sy - 1), x1, y1, bg);
        sb_frame(rp, (WORD)(x0 + sx), (WORD)(y0 + sy), x1, y1, fg);
        sb_rect(rp, (WORD)(x0 + sx), (WORD)(y0 + sy), x1, (WORD)(y0 + sy + t), fg);
    } else if (bit == MC_BAR_THUMBS) {       /* four thumbnails */
        WORD gap = (WORD)(h >= 13 ? 3 : 1);
        WORD cw = (WORD)((w - gap) / 2), ch = (WORD)((h - gap) / 2);
        sb_rect(rp, x0, y0, (WORD)(x0 + cw - 1), (WORD)(y0 + ch - 1), fg);
        sb_rect(rp, (WORD)(x1 - cw + 1), y0, x1, (WORD)(y0 + ch - 1), fg);
        sb_rect(rp, x0, (WORD)(y1 - ch + 1), (WORD)(x0 + cw - 1), y1, fg);
        sb_rect(rp, (WORD)(x1 - cw + 1), (WORD)(y1 - ch + 1), x1, y1, fg);
    } else {                                 /* the screen with windows on it */
        WORD ix0 = (WORD)(x0 + 2), iy0 = (WORD)(y0 + 2), ix1 = (WORD)(x1 - 2), iy1 = (WORD)(y1 - 2);
        WORD iw = (WORD)(ix1 - ix0 + 1), ih = (WORD)(iy1 - iy0 + 1);
        sb_frame(rp, x0, y0, x1, y1, fg);
        sb_rect(rp, ix0, iy0, (WORD)(ix0 + iw / 2 - 1), (WORD)(iy0 + ih / 2 - 1), fg);
        sb_rect(rp, (WORD)(ix1 - iw / 2 + 1), (WORD)(iy1 - ih / 2 + 1), ix1, iy1, fg);
    }
}

/* ---- buttons that look like the system gadgets ------------------------- */

static WORD rgb_diff(const UBYTE *a, const UBYTE *b) {
    WORD d = 0;
    int i;
    for (i = 0; i < 3; i++) d = (WORD)(d + (a[i] > b[i] ? a[i] - b[i] : b[i] - a[i]));
    return d;
}

static WORD sys_symbol_size(const McScreenBar *sb) {
    WORD d = sb->sys_w < sb->sys_h ? sb->sys_w : sb->sys_h;
    return (WORD)((d * 7 / 15) | 1);
}

/* Takes the look of the screen's depth gadget, whatever draws it. Only a gadget that
 * is a closed, symmetrical button can hold another symbol; the classic one cannot. */
static void sys_button_load(McScreenBar *sb) {
    struct Gadget *gg;
    struct Image *im;
    struct BitMap *bm;
    struct RastPort rp;
    UBYTE *px = NULL, *bg;
    WORD w, h, x, y, x0, y0, x1, y1, bw, bh, k, sx, sy;
    ULONG diff = 0, size, depth;
    int i;

    sb->sys_w = 0;
    sb->last_plain = sb->cfg->screenbar_plain;
    if (sb->cfg->screenbar_plain) return;
    if (!sb->dri || !gfx_is_rtg_truecolor(sb->scr->RastPort.BitMap)) return;
    for (gg = sb->scr->FirstGadget; gg; gg = gg->NextGadget) {
        if ((gg->GadgetType & GTYP_SYSTYPEMASK) == GTYP_SDEPTH) break;
    }
    if (!gg || !(gg->Flags & GFLG_GADGIMAGE) || !gg->GadgetRender) return;
    im = (struct Image *)gg->GadgetRender;
    w = im->Width;
    h = (WORD)(sb->scr->BarHeight + 1);
    if (im->Depth != CUSTOMIMAGEDEPTH || w < 9 || w > 64 || h < 9 || h > MC_SYSBTN_H + 4) return;

    depth = GetBitMapAttr(sb->scr->RastPort.BitMap, BMA_DEPTH);
    bm = AllocBitMap((ULONG)w, (ULONG)h, depth, BMF_MINPLANES | BMF_CLEAR, sb->scr->RastPort.BitMap);
    if (!bm) return;
    size = (ULONG)w * h * 3 + 3;
    px = (UBYTE *)AllocMem(size, MEMF_ANY | MEMF_CLEAR);
    if (!px) { FreeBitMap(bm); return; }
    bg = px + size - 3;
    InitRastPort(&rp);
    rp.BitMap = bm;
    SetFont(&rp, sb->scr->RastPort.Font);
    SetAPen(&rp, sb->pen_bar_bg);
    RectFill(&rp, 0, 0, w - 1, h - 1);
    WaitBlit();
    gfx_read_rgb(bg, 3, &rp, 0, 0, 1, 1);
    DrawImageState(&rp, im, -im->LeftEdge, gg->TopEdge, IDS_NORMAL, sb->dri);
    WaitBlit();
    gfx_read_rgb(px, (UWORD)(w * 3), &rp, 0, 0, (UWORD)w, (UWORD)h);
    FreeBitMap(bm);

    x0 = w; y0 = h; x1 = y1 = -1;
    for (y = 0; y < h - 1; y++) {
        for (x = 0; x < w; x++) {
            if (rgb_diff(px + ((ULONG)y * w + x) * 3, bg) < 24) continue;
            if (x < x0) x0 = x;
            if (x > x1) x1 = x;
            if (y < y0) y0 = y;
            if (y > y1) y1 = y;
        }
    }
    bw = (WORD)(x1 - x0 + 1);
    bh = (WORD)(y1 - y0 + 1);
    if (bw >= 11 && bh >= 11 && bw <= MC_SYSBTN_W && bh <= MC_SYSBTN_H && bw <= 2 * bh) {
        for (y = 0; y < bh; y++) {
            const UBYTE *row = px + ((ULONG)(y0 + y) * w + x0) * 3;
            for (i = 0; i < 3; i++) diff += (ULONG)rgb_diff(row + i * 3, row + (bw - 1 - i) * 3);
        }
        if (diff / (ULONG)(bh * 3) < 40) {
            sb->sys_w = bw;
            sb->sys_h = bh;
            sb->sys_y = y0;
            for (y = 0; y < bh; y++) {
                memcpy(sb->sys_rgb + (ULONG)y * bw * 3, px + ((ULONG)(y0 + y) * w + x0) * 3, (ULONG)bw * 3);
            }
            /* wipe the symbol with the color beside it, row by row */
            k = sys_symbol_size(sb);
            sx = (WORD)((bw - k) / 2);
            sy = (WORD)((bh - k) / 2);
            for (y = sy; y < sy + k; y++) {
                UBYTE *row = sb->sys_rgb + (ULONG)y * bw * 3;
                for (x = sx; x < sx + k; x++) memcpy(row + x * 3, row + (sx - 1) * 3, 3);
            }
        }
    }
    FreeMem(px, size);
}

static void sys_box(UBYTE *px, WORD w, WORD x0, WORD y0, WORD x1, WORD y1, UBYTE v) {
    WORD x, y;
    for (y = y0; y <= y1; y++) {
        for (x = x0; x <= x1; x++) {
            UBYTE *p = px + ((ULONG)y * w + x) * 3;
            p[0] = p[1] = p[2] = v;
        }
    }
}

static void sys_button_draw(McScreenBar *sb, struct RastPort *rp, int bit, WORD x) {
    static UBYTE px[MC_SYSBTN_W * MC_SYSBTN_H * 3];
    WORD w = sb->sys_w, h = sb->sys_h;
    WORD k = sys_symbol_size(sb);
    WORD l = (WORD)((w - k) / 2), t = (WORD)((h - k) / 2);
    WORD r = (WORD)(l + k - 1), b = (WORD)(t + k - 1);
    WORD c = (WORD)((k - 1) / 2);
    ULONG i, n = (ULONG)w * h * 3;

    const UBYTE *mid = sb->sys_rgb + ((ULONG)(h / 2) * w + w / 2) * 3;
    BOOL light = (mid[0] * 2 + mid[1] * 5 + mid[2] > 128 * 8);
    UBYTE ink = light ? 0 : 255;

    memcpy(px, sb->sys_rgb, n);
    if (bit == MC_BAR_THUMBS) {              /* four thumbnails */
        sys_box(px, w, l, t, (WORD)(l + c - 1), (WORD)(t + c - 1), ink);
        sys_box(px, w, (WORD)(r - c + 1), t, r, (WORD)(t + c - 1), ink);
        sys_box(px, w, l, (WORD)(b - c + 1), (WORD)(l + c - 1), b, ink);
        sys_box(px, w, (WORD)(r - c + 1), (WORD)(b - c + 1), r, b, ink);
    } else {
        WORD o = (WORD)(bit == MC_BAR_OPS ? k - 2 : k);   /* a window, or the whole screen */
        WORD y;
        sys_box(px, w, l, t, (WORD)(l + o - 1), t, ink);
        sys_box(px, w, l, (WORD)(t + o - 1), (WORD)(l + o - 1), (WORD)(t + o - 1), ink);
        for (y = t; y < t + o; y++) {
            sys_box(px, w, l, y, l, y, ink);
            sys_box(px, w, (WORD)(l + o - 1), y, (WORD)(l + o - 1), y, ink);
        }
        if (bit == MC_BAR_OPS) sys_box(px, w, (WORD)(l + 2), (WORD)(t + 2), r, b, ink);
        else sys_box(px, w, (WORD)(l + c), (WORD)(t + c), (WORD)(r - 2), (WORD)(b - 2), ink);
    }
    if (sb->hover_btn == bit) {
        /* shade the face; what is near the face color belongs to it */
        for (i = 0; i < n; i += 3) {
            int j;
            if (rgb_diff(px + i, mid) > 180) continue;
            for (j = 0; j < 3; j++) {
                px[i + j] = (UBYTE)(light ? px[i + j] - (px[i + j] >> 2)
                                          : px[i + j] + ((255 - px[i + j]) >> 2));
            }
        }
    }
    gfx_write_rgb(px, (UWORD)(w * 3), rp, (UWORD)x, (UWORD)sb->sys_y, (UWORD)w, (UWORD)h);
}

/* ---- the user's own pictures ------------------------------------------- */

static int sb_index(int bit) {
    return bit == MC_BAR_OPS ? 0 : (bit == MC_BAR_THUMBS ? 1 : 2);
}

static UWORD sb_picture_size(WORD bar_h) {
    return (UWORD)(bar_h - 3);
}

static BOOL file_exists(const char *path) {
    struct Process *me = (struct Process *)FindTask(NULL);
    APTR old = me->pr_WindowPtr;
    BPTR lock;
    me->pr_WindowPtr = (APTR)-1L;
    lock = Lock((CONST_STRPTR)path, ACCESS_READ);
    me->pr_WindowPtr = old;
    if (!lock) return FALSE;
    UnLock(lock);
    return TRUE;
}

/* Which buttons have a picture. A file that is not there leaves the drawn symbol. */
static void pictures_find(McScreenBar *sb) {
    int i;
    sb->pictures = 0;
    for (i = 0; i < 3; i++) {
        rt_strncpy(sb->last_image[i], sb->cfg->bar_image[i], sizeof(sb->last_image[i]));
        if (sb->last_image[i][0] && file_exists(sb->last_image[i])) sb->pictures |= (UBYTE)(1 << i);
    }
}

/* FALSE if the picture cannot be shown. */
static BOOL draw_picture(McScreenBar *sb, struct RastPort *rp, int bit, WORD x, WORD bw, WORD bar_h) {
    static UBYTE px[MC_BTN_MAX_W * MC_SYSBTN_H * 3];
    McCachedIcon ic;
    WORD sz = (WORD)sb_picture_size(bar_h);
    WORD ox = (WORD)((bw - sz) / 2), oy = 1;
    WORD h = (WORD)(bar_h - 1), xx, yy;
    BOOL hover = (sb->hover_btn == bit);
    int c;

    icon_cache_set_picture(TRUE);
    icon_cache_get_by_path_sized(sb->last_image[sb_index(bit)], sb->scr, sb->dri, sb->pen_bar_bg, (UWORD)sz, &ic);
    icon_cache_set_picture(FALSE);
    if (ic.large_sz != (UWORD)sz) return FALSE;

    if (ic.rgba_large && bw <= MC_BTN_MAX_W && h <= MC_SYSBTN_H) {
        ULONG bg[3], fg[3];
        GetRGB32(sb->scr->ViewPort.ColorMap, sb->pen_bar_bg, 1, bg);
        GetRGB32(sb->scr->ViewPort.ColorMap, sb->pen_bar_fg, 1, fg);
        for (c = 0; c < 3; c++) {
            bg[c] >>= 24;
            fg[c] >>= 24;
            if (hover) bg[c] = (bg[c] * 3 + fg[c]) / 4;
        }
        for (yy = 0; yy < h; yy++) {
            UBYTE *d = px + (ULONG)yy * bw * 3;
            for (xx = 0; xx < bw; xx++, d += 3) {
                const UBYTE *s = NULL;
                if (xx >= ox && xx < ox + sz && yy >= oy && yy < oy + sz) {
                    s = ic.rgba_large + ((ULONG)(yy - oy) * sz + (xx - ox)) * 4;
                }
                for (c = 0; c < 3; c++) {
                    ULONG v = s ? s[c] + rt_div255(bg[c] * (255UL - s[3])) : bg[c];
                    d[c] = (UBYTE)(v > 255UL ? 255UL : v);
                }
            }
        }
        gfx_write_rgb(px, (UWORD)(bw * 3), rp, (UWORD)x, 0, (UWORD)bw, (UWORD)h);
        return TRUE;
    }
    if (!ic.bm_large) return FALSE;
    if (ic.mask_large && ic.mask_large->Planes[0]) {
        BltMaskBitMapRastPort(ic.bm_large, 0, 0, rp, x + ox, oy, sz, sz, 0xE2, ic.mask_large->Planes[0]);
    } else {
        BltBitMapRastPort(ic.bm_large, 0, 0, rp, x + ox, oy, sz, sz, 0xC0);
    }
    if (hover) sb_frame(rp, x, 0, (WORD)(x + bw - 1), (WORD)(h - 1), sb->pen_bar_fg);
    return TRUE;
}

static void screenbar_render(McScreenBar *sb) {
    struct RastPort *rp;
    WORD W, H, bw;

    if (!sb->is_open || !sb->win) return;
    rp = sb->win->RPort;
    W = sb->win->Width;
    H = sb->win->Height;
    bw = sb_btn_width(sb, H);

    /* Match Workbench screen title bar fill + 1px bottom border line */
    sb_rect(rp, 0, 0, (WORD)(W - 1), (WORD)(H - 2), sb->pen_bar_bg);
    sb_rect(rp, 0, (WORD)(H - 1), (WORD)(W - 1), (WORD)(H - 1), sb->pen_trim);

    {
        WORD x = (WORD)(3 + sb->plug_total);
        int bit;
        for (bit = MC_BAR_OPS; bit <= MC_BAR_MAP; bit <<= 1) {
            if (!(sb_icons(sb) & bit)) continue;
            if ((sb->pictures & bit) && draw_picture(sb, rp, bit, x, bw, H)) {
                x = (WORD)(x + bw + 1);
                continue;
            }
            if (sb->sys_w) {
                sys_button_draw(sb, rp, bit, (WORD)(x + (bw - sb->sys_w) / 2));
                x = (WORD)(x + bw + 1);
                continue;
            }
            draw_symbol(sb, rp, bit, x, bw, H);
            x = (WORD)(x + bw + 1);
        }
    }

    {
        int i;
        for (i = 0; i < sb->plug_count; i++) plugin_draw(sb, &sb->plug[i]);
    }
}

/* The MC_BAR_#? button under the mouse, -1 if none. */
static int sb_hit_btn(const McScreenBar *sb, WORD mx, WORD my) {
    WORD H, bw, x = 3;
    int bit;
    if (!sb->is_open || !sb->win) return -1;
    H = sb->win->Height;
    if (my < 0 || my >= H) return -1;
    bw = sb_btn_width(sb, H);
    mx = (WORD)(mx - sb->plug_total);
    for (bit = MC_BAR_OPS; bit <= MC_BAR_MAP; bit <<= 1) {
        if (!(sb_icons(sb) & bit)) continue;
        if (mx >= x && mx < x + bw) return bit;
        x = (WORD)(x + bw + 1);
    }
    return -1;
}

void screenbar_init(McScreenBar *sb, McConfig *cfg) {
    memset(sb, 0, sizeof(*sb));
    sb->cfg = cfg;
    sb->hover_btn = -1;
    popup_menu_init(&sb->popup);
}

void screenbar_toggle_plugin(McScreenBar *sb, int idx) {
    char list[96], name[32];
    int i;
    BOOL hide;
    BOOL any = FALSE;

    if (idx < 0 || idx >= sb->plug_count) return;
    hide = !plugin_hidden(sb->cfg->screenbar_hide, sb->plug[idx].name);
    list[0] = '\0';
    /* rebuilt from the installed plugins, so no stale names pile up */
    for (i = 0; i < sb->plug_count; i++) {
        if (i == idx ? !hide : !plugin_hidden(sb->cfg->screenbar_hide, sb->plug[i].name)) {
            any = TRUE;
            continue;
        }
        rt_strncpy(name, sb->plug[i].name, sizeof(name));
        if (rt_strlen(name) > 6) name[rt_strlen(name) - 6] = '\0';
        if (list[0]) rt_strcat_safe(list, ",", sizeof(list));
        rt_strcat_safe(list, name, sizeof(list));
    }
    rt_strncpy(sb->cfg->screenbar_hide, list, sizeof(sb->cfg->screenbar_hide));
    if (!any && !sb->cfg->screenbar_icons) sb->cfg->screenbar_icons = MC_BAR_OPS;   /* never empty */
}

void screenbar_shutdown(McScreenBar *sb) {
    popup_menu_shutdown(&sb->popup);
    screenbar_close(sb);
    plugins_unload(sb);
}

BOOL screenbar_open(McScreenBar *sb) {
    struct Screen *scr;
    struct TagItem tags[11];
    WORD sx, sy, sw, sh;
    ULONG lock;

    if (sb->is_open) return TRUE;
    if (!sb->cfg || sb->cfg->screenbar_mode == MC_SCRBAR_OFF) return FALSE;

    scr = win_mgr_home_screen(sb->cfg->all_screens);
    lock = LockIBase(0);
    if (scr != IntuitionBase->FirstScreen) scr = NULL;   /* a bar behind is no use */
    UnlockIBase(lock);
    if (!scr) return FALSE;
    if (!(scr->Flags & SHOWTITLE)) return FALSE;

    sb->scr = scr;
    sb_alloc_pens(sb);
    sys_button_load(sb);
    pictures_find(sb);
    plugins_load(sb);
    plugins_create(sb);
    compute_sb_geometry(sb, scr, &sx, &sy, &sw, &sh);

    tags[0].ti_Tag  = WA_CustomScreen;  tags[0].ti_Data  = (ULONG)scr;
    tags[1].ti_Tag  = WA_Left;          tags[1].ti_Data  = (ULONG)sx;
    tags[2].ti_Tag  = WA_Top;           tags[2].ti_Data  = (ULONG)sy;
    tags[3].ti_Tag  = WA_Width;         tags[3].ti_Data  = (ULONG)sw;
    tags[4].ti_Tag  = WA_Height;        tags[4].ti_Data  = (ULONG)sh;
    tags[5].ti_Tag  = WA_Borderless;    tags[5].ti_Data  = TRUE;
    tags[6].ti_Tag  = WA_Activate;      tags[6].ti_Data  = FALSE;
    tags[7].ti_Tag  = WA_RMBTrap;       tags[7].ti_Data  = TRUE;
    tags[8].ti_Tag  = WA_SimpleRefresh; tags[8].ti_Data  = TRUE;
    tags[9].ti_Tag  = WA_IDCMP;
    tags[9].ti_Data = IDCMP_MOUSEBUTTONS | IDCMP_REFRESHWINDOW | IDCMP_INACTIVEWINDOW;
    tags[10].ti_Tag = TAG_DONE;         tags[10].ti_Data = 0;

    sb->win = rt_open_window(tags);
    if (!sb->win) {
        plugins_dispose(sb);
        sb_free_pens(sb);
        sb->scr = NULL;
        return FALSE;
    }

    /* The native title bar lies behind windows that reach into it, so the bar
     * does too: it must not cut the top off a window. */
    WindowToBack(sb->win);
    sb->is_open = TRUE;
    sb->last_icons = sb->cfg->screenbar_icons;
    sb->last_offset = sb->cfg->screenbar_offset;
    sb->hover_btn = -1;
    screenbar_render(sb);
    rmb_trap_watch_bar(sb->win);
    return TRUE;
}

void screenbar_close(McScreenBar *sb) {
    popup_menu_close(&sb->popup);
    if (!sb->is_open) return;
    rmb_trap_watch_bar(NULL);
    if (sb->win) {
        rt_close_window(sb->win);
        sb->win = NULL;
    }
    plugins_dispose(sb);
    sb_free_pens(sb);
    sb->scr = NULL;
    sb->is_open = FALSE;
    sb->hover_btn = -1;
}

static BOOL pictures_changed(const McScreenBar *sb) {
    int i;
    for (i = 0; i < 3; i++) {
        if (rt_strcmp(sb->last_image[i], sb->cfg->bar_image[i]) != 0) return TRUE;
    }
    return FALSE;
}

void screenbar_reapply(McScreenBar *sb) {
    if (!sb->cfg || sb->cfg->screenbar_mode == MC_SCRBAR_OFF) {
        screenbar_close(sb);
        return;
    }
    if (!sb->is_open) {
        screenbar_open(sb);
        return;
    }
    if (sb->last_icons != sb->cfg->screenbar_icons ||
        sb->last_offset != sb->cfg->screenbar_offset ||
        sb->last_plain != sb->cfg->screenbar_plain || pictures_changed(sb) ||
        rt_strcmp(sb->last_hide, sb->cfg->screenbar_hide) != 0) {
        screenbar_close(sb);
        screenbar_open(sb);
        return;
    }
    screenbar_render(sb);
}

void screenbar_tick(McScreenBar *sb, struct Window *ov_win, struct Window *prefs_win) {
    ULONG lock;
    struct Screen *scr;
    BOOL visible_wb = FALSE;
    int new_hover = -1;

    if (!sb->cfg || sb->cfg->screenbar_mode == MC_SCRBAR_OFF) {
        if (sb->is_open) screenbar_close(sb);
        return;
    }

    {
        struct Screen *home = win_mgr_home_screen(sb->cfg->all_screens);
        lock = LockIBase(0);
        scr = IntuitionBase->FirstScreen;
        if (scr != home) scr = NULL;
    }
    if (scr && (scr->Flags & SHOWTITLE)) {
        visible_wb = TRUE;
    }
    if (sb->is_open && sb->win && visible_wb && scr == sb->scr) {
        WORD sx0 = sb->win->LeftEdge;
        WORD sx1 = (WORD)(sx0 + sb->win->Width);
        WORD sy1 = sb->win->Height;

        if (!ov_win && !sb->popup.is_open &&
            scr->MouseX >= sx0 && scr->MouseX < sx1 &&
            scr->MouseY >= 0 && scr->MouseY < sy1) {
            new_hover = sb_hit_btn(sb, (WORD)(scr->MouseX - sx0), scr->MouseY);
        }
    }
    UnlockIBase(lock);

    if (!visible_wb) {
        if (sb->is_open) screenbar_close(sb);
        return;
    }
    if (!sb->is_open) {
        screenbar_open(sb);
        return;
    }
    if (scr != sb->scr) {
        screenbar_close(sb);
        screenbar_open(sb);
        return;
    }
    if (new_hover != sb->hover_btn) {
        sb->hover_btn = new_hover;
        screenbar_render(sb);
    }
    plugins_tick(sb);
    rmb_trap_watch_bar(sb->is_open ? sb->win : NULL);
}

static void sb_open_menu(McScreenBar *sb, WORD mx) {
    McPopupContext ctx;
    memset(&ctx, 0, sizeof(ctx));
    ctx.is_screenbar = TRUE;
    ctx.active_mode = sb->cfg->mode;
    ctx.dock_enabled = sb->cfg->dock_enabled;
    {
        int i;
        for (i = 0; i < sb->plug_count && i < 6; i++) {
            ctx.bar_plug_name[i] = sb->plug[i].name;
            ctx.bar_plug_on[i] = !plugin_hidden(sb->cfg->screenbar_hide, sb->plug[i].name);
        }
        ctx.bar_plug_count = i;
    }
    popup_menu_open(&sb->popup, sb->scr,
                    (WORD)(sb->win->LeftEdge + mx),
                    (WORD)(sb->win->Height + 1),
                    sb->cfg, &ctx);
}

void screenbar_handle_rmb(McScreenBar *sb) {
    WORD mx, my;
    if (sb->is_open && rmb_trap_take(sb->win, &mx, &my, NULL)) sb_open_menu(sb, mx);
}

void screenbar_handle_events(McScreenBar *sb, McScreenBarActions *out_act) {
    struct IntuiMessage *im;
    if (out_act) {
        memset(out_act, 0, sizeof(*out_act));
        out_act->force_mode = -1;
        out_act->toggle_plugin = -1;
    }
    if (!sb->is_open || !sb->win) return;

    while (sb->is_open && (im = (struct IntuiMessage *)GetMsg(sb->win->UserPort)) != NULL) {
        ULONG cls = im->Class;
        UWORD code = im->Code;
        WORD mx = im->MouseX;
        WORD my = im->MouseY;
        ReplyMsg((struct Message *)im);

        if (cls == IDCMP_REFRESHWINDOW) {
            BeginRefresh(sb->win);
            screenbar_render(sb);
            EndRefresh(sb->win, TRUE);
        } else if (cls == IDCMP_INACTIVEWINDOW) {
            if (sb->hover_btn != -1) {
                sb->hover_btn = -1;
                screenbar_render(sb);
            }
        } else if (cls == IDCMP_MOUSEBUTTONS) {
            int btn = sb_hit_btn(sb, mx, my);
            if (code == SELECTDOWN && plugins_click(sb, mx)) {
                continue;
            }
            if (code == SELECTDOWN && btn >= 0) {
                if (out_act) {
                    out_act->open_mc = TRUE;
                    out_act->force_mode = (btn == MC_BAR_THUMBS) ? MC_MODE_THUMBNAILS
                                        : (btn == MC_BAR_MAP)    ? MC_MODE_OVERVIEW : -1;
                }
            } else if (code == MENUDOWN) {
                sb_open_menu(sb, mx);
            }
        }
    }
}

void screenbar_handle_popup_events(McScreenBar *sb, McScreenBarActions *out_act) {
    int dummy = -1;
    UBYTE act;
    if (out_act) {
        memset(out_act, 0, sizeof(*out_act));
        out_act->force_mode = -1;
        out_act->toggle_plugin = -1;
    }
    if (!sb->popup.is_open) return;

    act = popup_menu_handle_events(&sb->popup, &dummy);
    if (act == PM_ACT_NONE || !out_act) return;

    switch (act) {
        case PM_ACT_OPEN_MC:
            out_act->open_mc = TRUE;
            out_act->force_mode = -1;
            break;
        case PM_ACT_SB_EXPOSE:
            out_act->open_mc = TRUE;
            out_act->force_mode = MC_MODE_THUMBNAILS;
            break;
        case PM_ACT_SB_OVERVIEW:
            out_act->open_mc = TRUE;
            out_act->force_mode = MC_MODE_OVERVIEW;
            break;
        case PM_ACT_SB_TOGGLE_DOCK:
            out_act->toggle_dock = TRUE;
            break;
        case PM_ACT_ABOUT:
            out_act->about = TRUE;
            break;
        case PM_ACT_OPEN_PREFS:
            out_act->open_prefs = TRUE;
            break;
        case PM_ACT_QUIT_APP:
            out_act->quit_app = TRUE;
            break;
        case PM_ACT_TOGGLE_BAR:
            out_act->toggle_bar = TRUE;
            break;
        default:
            if (act >= PM_ACT_SB_PLUGIN) out_act->toggle_plugin = (BYTE)(act - PM_ACT_SB_PLUGIN);
            break;
    }
}
