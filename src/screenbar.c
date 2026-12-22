#include "screenbar.h"
#include "plug_call.h"
#include "amiga_rt.h"
#include "win_mgr.h"
#include "../sdk/mcbar.h"
#include "rmb_trap.h"

#include <dos/dos.h>
#include <exec/execbase.h>
#include <proto/dos.h>

#include <proto/exec.h>
#include <proto/intuition.h>
#include <proto/graphics.h>
#include <intuition/intuitionbase.h>
#include <intuition/screens.h>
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

static void sb_bevel(struct RastPort *rp, WORD x0, WORD y0, WORD x1, WORD y1, ULONG tl, ULONG br) {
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

static void sb_alloc_pens(McScreenBar *sb) {
    struct ColorMap *cm = sb->scr->ViewPort.ColorMap;
    struct TagItem tags[3];
    LONG p;

    sb->pen_bar_bg = 2;
    sb->pen_bar_fg = 1;
    sb->pen_shine  = 2;
    sb->pen_shadow = 1;
    sb->pen_fill   = 3;

    sb->dri = GetScreenDrawInfo(sb->scr);
    if (sb->dri && sb->dri->dri_NumPens > 0) {
        if (sb->dri->dri_NumPens > SHINEPEN)     sb->pen_shine  = sb->dri->dri_Pens[SHINEPEN];
        if (sb->dri->dri_NumPens > SHADOWPEN)    sb->pen_shadow = sb->dri->dri_Pens[SHADOWPEN];
        if (sb->dri->dri_NumPens > FILLPEN)      sb->pen_fill   = sb->dri->dri_Pens[FILLPEN];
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

static void draw_mini_mc_mosaic(const McScreenBar *sb, struct RastPort *rp,
                                WORD x, WORD y, WORD w, WORD h) {
    WORD ix = (WORD)(x + 2);
    WORD iy = (WORD)(y + 1);
    WORD iw = (WORD)(w - 4);
    WORD ih = (WORD)(h - 2);
    WORD mw, mh;
    if (iw < 10 || ih < 8) return;
    mw = (WORD)((iw - 2) / 2);
    mh = (WORD)((ih - 2) / 2);
    if (mw < 4) mw = 4;
    if (mh < 3) mh = 3;

    /* Top-left mini window */
    sb_rect(rp, ix, iy, (WORD)(ix + mw), (WORD)(iy + mh), sb->pen_shine);
    sb_rect(rp, ix, iy, (WORD)(ix + mw), (WORD)(iy + 1), (ULONG)sb->pen_accent);
    sb_bevel(rp, ix, iy, (WORD)(ix + mw), (WORD)(iy + mh), sb->pen_bar_fg, sb->pen_bar_fg);

    /* Top-right mini window */
    sb_rect(rp, (WORD)(ix + iw - mw), iy, (WORD)(ix + iw - 1), (WORD)(iy + mh), sb->pen_shine);
    sb_rect(rp, (WORD)(ix + iw - mw), iy, (WORD)(ix + iw - 1), (WORD)(iy + 1), (ULONG)sb->pen_accent);
    sb_bevel(rp, (WORD)(ix + iw - mw), iy, (WORD)(ix + iw - 1), (WORD)(iy + mh), sb->pen_bar_fg, sb->pen_bar_fg);

    /* Bottom centered mini window */
    {
        WORD bx0 = (WORD)(ix + (iw - mw - 2) / 2);
        WORD by0 = (WORD)(iy + ih - mh - 1);
        sb_rect(rp, bx0, by0, (WORD)(bx0 + mw + 1), (WORD)(by0 + mh), sb->pen_shine);
        sb_rect(rp, bx0, by0, (WORD)(bx0 + mw + 1), (WORD)(by0 + 1), (ULONG)sb->pen_accent);
        sb_bevel(rp, bx0, by0, (WORD)(bx0 + mw + 1), (WORD)(by0 + mh), sb->pen_bar_fg, sb->pen_bar_fg);
    }
}

static void draw_mini_expose_grid(const McScreenBar *sb, struct RastPort *rp,
                                  WORD x, WORD y, WORD w, WORD h) {
    WORD ix = (WORD)(x + 2);
    WORD iy = (WORD)(y + 1);
    WORD iw = (WORD)(w - 4);
    WORD ih = (WORD)(h - 2);
    WORD cw = (WORD)((iw - 2) / 2);
    WORD ch = (WORD)((ih - 2) / 2);
    if (cw < 4) cw = 4;
    if (ch < 3) ch = 3;

    sb_rect(rp, ix, iy, (WORD)(ix + cw - 1), (WORD)(iy + ch - 1), (ULONG)sb->pen_accent);
    sb_bevel(rp, ix, iy, (WORD)(ix + cw - 1), (WORD)(iy + ch - 1), sb->pen_shine, sb->pen_shadow);

    sb_rect(rp, (WORD)(ix + iw - cw), iy, (WORD)(ix + iw - 1), (WORD)(iy + ch - 1), (ULONG)sb->pen_accent);
    sb_bevel(rp, (WORD)(ix + iw - cw), iy, (WORD)(ix + iw - 1), (WORD)(iy + ch - 1), sb->pen_shine, sb->pen_shadow);

    sb_rect(rp, ix, (WORD)(iy + ih - ch), (WORD)(ix + cw - 1), (WORD)(iy + ih - 1), (ULONG)sb->pen_accent);
    sb_bevel(rp, ix, (WORD)(iy + ih - ch), (WORD)(ix + cw - 1), (WORD)(iy + ih - 1), sb->pen_shine, sb->pen_shadow);

    sb_rect(rp, (WORD)(ix + iw - cw), (WORD)(iy + ih - ch), (WORD)(ix + iw - 1), (WORD)(iy + ih - 1), (ULONG)sb->pen_accent);
    sb_bevel(rp, (WORD)(ix + iw - cw), (WORD)(iy + ih - ch), (WORD)(ix + iw - 1), (WORD)(iy + ih - 1), sb->pen_shine, sb->pen_shadow);
}

static void draw_mini_overview(const McScreenBar *sb, struct RastPort *rp,
                               WORD x, WORD y, WORD w, WORD h) {
    WORD ix = (WORD)(x + 2);
    WORD iy = (WORD)(y + 1);
    WORD iw = (WORD)(w - 4);
    WORD ih = (WORD)(h - 2);
    if (iw < 10 || ih < 8) return;

    /* Outer monitor/desktop frame */
    sb_bevel(rp, ix, iy, (WORD)(ix + iw - 1), (WORD)(iy + ih - 1), sb->pen_shadow, sb->pen_shine);
    /* Back overlapping window */
    sb_rect(rp, (WORD)(ix + 2), (WORD)(iy + 2), (WORD)(ix + iw - 5), (WORD)(iy + ih - 4), sb->pen_fill);
    /* Front window */
    sb_rect(rp, (WORD)(ix + 4), (WORD)(iy + 4), (WORD)(ix + iw - 3), (WORD)(iy + ih - 3), sb->pen_shine);
    sb_rect(rp, (WORD)(ix + 4), (WORD)(iy + 4), (WORD)(ix + iw - 3), (WORD)(iy + 5), (ULONG)sb->pen_accent);
    sb_bevel(rp, (WORD)(ix + 4), (WORD)(iy + 4), (WORD)(ix + iw - 3), (WORD)(iy + ih - 3), sb->pen_bar_fg, sb->pen_bar_fg);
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
    sb_rect(rp, 0, (WORD)(H - 1), (WORD)(W - 1), (WORD)(H - 1), sb->pen_bar_fg);

    /* MorphOS-style subtle engraved divider groove on the left */
    SetAPen(rp, sb->pen_shadow);
    Move(rp, 0, 2); Draw(rp, 0, (WORD)(H - 3));
    SetAPen(rp, sb->pen_shine);
    Move(rp, 1, 2); Draw(rp, 1, (WORD)(H - 3));

    {
        WORD x = (WORD)(3 + sb->plug_total);
        int bit;
        for (bit = MC_BAR_OPS; bit <= MC_BAR_MAP; bit <<= 1) {
            if (!(sb_icons(sb) & bit)) continue;
            if (sb->hover_btn == bit) {
                sb_bevel(rp, x, 1, (WORD)(x + bw - 1), (WORD)(H - 2), sb->pen_shine, sb->pen_shadow);
            }
            if (bit == MC_BAR_OPS) draw_mini_mc_mosaic(sb, rp, x, 1, bw, (WORD)(H - 2));
            else if (bit == MC_BAR_THUMBS) draw_mini_expose_grid(sb, rp, x, 1, bw, (WORD)(H - 2));
            else draw_mini_overview(sb, rp, x, 1, bw, (WORD)(H - 2));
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

    lock = LockIBase(0);
    scr = IntuitionBase->FirstScreen;
    UnlockIBase(lock);
    if (!scr) return FALSE;
    if ((scr->Flags & SCREENTYPE) != WBENCHSCREEN) return FALSE;
    if (!(scr->Flags & SHOWTITLE)) return FALSE;

    sb->scr = scr;
    sb_alloc_pens(sb);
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

    lock = LockIBase(0);
    scr = IntuitionBase->FirstScreen;
    if (scr && (scr->Flags & SCREENTYPE) == WBENCHSCREEN && (scr->Flags & SHOWTITLE)) {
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
