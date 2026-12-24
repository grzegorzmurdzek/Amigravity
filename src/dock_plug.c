#include "dock_plug.h"
#include "plug_call.h"
#include "ops_icon.h"
#include "gfx_scale.h"
#include "amiga_rt.h"
#include "../sdk/mcdock.h"

#include <dos/dos.h>
#include <exec/execbase.h>
#include <exec/memory.h>
#include <graphics/gfx.h>
#include <proto/dos.h>
#include <proto/exec.h>
#include <proto/graphics.h>

extern struct ExecBase *SysBase;

BOOL dplug_opens_program(const char *path) {
    static const char *const own[] = {
        "Ops", "Loupe", "Reboot", "Monitor", "Disks", "Screenshot", "Timer", "Trash", "Clipboard", "Note"
    };
    const char *file = path;
    char name[32];
    int i;

    for (; *path; path++) if (*path == '/' || *path == ':') file = path + 1;
    for (i = 0; i < (int)(sizeof(own) / sizeof(own[0])); i++) {
        rt_strncpy(name, own[i], sizeof(name));
        rt_strcat_safe(name, ".mcdock", sizeof(name));
        if (rt_stricmp(file, name) == 0) return FALSE;
    }
    return TRUE;
}

BOOL dplug_is_plugin(const char *path) {
    ULONG n = rt_strlen(path);
    return (BOOL)(n > 7 && rt_stricmp(path + n - 7, ".mcdock") == 0);
}

static void load(McDockPlug *p) {
    char full[240];
    BPTR lock = Lock((CONST_STRPTR)p->path, ACCESS_READ);
    BOOL named;

    if (!lock) return;
    /* The library loader runs in another process, where PROGDIR: would mean
     * something else, so give it a full path. */
    named = (BOOL)(NameFromLock(lock, (STRPTR)full, sizeof(full)) != 0);
    UnLock(lock);
    if (!named) return;
    p->lib = OpenLibrary((CONST_STRPTR)full, 0);
    if (!p->lib) return;
    p->api = (UWORD)plug_call(p->lib, MCDOCK_LVO_QUERY, 0, 0, 0);
    if (p->api >= 1 && p->api <= MCDOCK_API_VERSION) {
        p->inst = plug_call(p->lib, MCDOCK_LVO_CREATE, 0, 0, 0);
    }
    if (!p->inst) {
        CloseLibrary(p->lib);
        p->lib = NULL;
        return;
    }
    p->wait_ms = (p->api >= 2) ? 1 : 0;
}

McDockPlug *dplug_get(McDockPlugs *t, const char *path) {
    McDockPlug *p;
    int i;

    for (i = 0; i < t->count; i++) {
        if (rt_stricmp(t->slot[i].path, path) == 0) {
            return t->slot[i].lib ? &t->slot[i] : NULL;
        }
    }
    if (t->count >= MC_MAX_DOCK_PLUGINS) return NULL;
    p = &t->slot[t->count++];
    memset(p, 0, sizeof(*p));
    rt_strncpy(p->path, path, sizeof(p->path));
    p->ink = t->ink;
    p->owner = t;
    load(p);
    return p->lib ? p : NULL;
}

static void free_pictures(McDockPlug *p) {
    if (p->bm || p->bm_small) WaitBlit();
    if (p->bm) FreeBitMap(p->bm);
    if (p->bm_small) FreeBitMap(p->bm_small);
    if (p->rgba) FreeVec(p->rgba);
    if (p->rgba_small) FreeVec(p->rgba_small);
    if (p->under) FreeVec(p->under);
    p->under = NULL;
    p->under_cap = 0;
    p->live_ok = FALSE;
    p->bm = p->bm_small = NULL;
    p->rgba = p->rgba_small = NULL;
    p->size = 0;
    p->drawn = p->drawn_small = p->pens_ok = FALSE;
}

/* The plugin may look different from now on. */
static void changed(McDockPlug *p) {
    p->drawn = p->drawn_small = p->pens_ok = FALSE;
}

static void draw(McDockPlug *p, UBYTE *rgba, UWORD size) {
    struct McDockCanvas c;
    c.rgba = rgba;
    c.size = size;
    c.ink = p->ink ? p->ink : 0xFFFFFFFFUL;
    p->pictures++;
    memset(rgba, 0, (ULONG)size * size * 4UL);
    if (p->builtin_ops) {
        ops_icon_render(rgba, size, p->selected);
        return;
    }
    plug_call(p->lib, MCDOCK_LVO_DRAW, p->inst, (ULONG)&c, 0);
}

/* The pen for a colour, obtained when it is first needed. */
static UBYTE pen_for(McDockPlugs *t, struct ColorMap *cm, ULONG r, ULONG g, ULONG b, UBYTE none) {
    ULONG hi = r > g ? r : g, lo = r < g ? r : g, k;
    struct TagItem tags[3];
    LONG pen;

    if (b > hi) hi = b;
    if (b < lo) lo = b;
    if (hi - lo < 28) {
        k = (hi + lo) >> 5;
        r = g = b = k * 17;
    } else {
        ULONG r5 = (r + 32) >> 6, g5 = (g + 32) >> 6, b5 = (b + 32) >> 6;
        k = 16 + r5 * 25 + g5 * 5 + b5;
        r = r5 > 3 ? 255 : r5 << 6;
        g = g5 > 3 ? 255 : g5 << 6;
        b = b5 > 3 ? 255 : b5 << 6;
    }
    if (t->pen[k]) return (UBYTE)(t->pen[k] - 1);
    tags[0].ti_Tag = OBP_Precision; tags[0].ti_Data = PRECISION_ICON;
    tags[1].ti_Tag = OBP_FailIfBad; tags[1].ti_Data = FALSE;
    tags[2].ti_Tag = TAG_DONE;      tags[2].ti_Data = 0;
    pen = ObtainBestPenA(cm, r * 0x01010101UL, g * 0x01010101UL, b * 0x01010101UL, tags);
    if (pen < 0) return none;
    t->pen[k] = (UWORD)(pen + 1);
    return (UBYTE)pen;
}

void dplug_free_pens(McDockPlugs *t, struct ColorMap *cm) {
    int i;
    for (i = 0; i < MC_PLUG_PENS; i++) {
        if (t->pen[i]) ReleasePen(cm, (ULONG)t->pen[i] - 1);
        t->pen[i] = 0;
    }
    for (i = 0; i < t->count; i++) t->slot[i].pens_ok = FALSE;
}

/* A picture in the pens of the screen, on the colour of the Dock. */
static struct BitMap *with_pens(McDockPlugs *t, const UBYTE *rgba, UWORD size, struct Screen *scr, ULONG bg_pen) {
    struct ColorMap *cm = scr->ViewPort.ColorMap;
    ULONG depth = GetBitMapAttr(scr->RastPort.BitMap, BMA_DEPTH), bg[3];
    struct BitMap *bm = AllocBitMap(size, size, depth, 0, scr->RastPort.BitMap);
    struct BitMap *line = AllocBitMap((ULONG)size + 32, 1, depth, 0, NULL);
    UBYTE *row = (UBYTE *)AllocVec((ULONG)size + 32, MEMF_PUBLIC | MEMF_CLEAR);
    struct RastPort rp, tmp;
    UWORD x, y;

    if (!bm || !line || !row) {
        if (bm) FreeBitMap(bm);
        bm = NULL;
    } else {
        InitRastPort(&rp);
        rp.BitMap = bm;
        InitRastPort(&tmp);
        tmp.BitMap = line;
        GetRGB32(cm, bg_pen, 1, bg);
        for (y = 0; y < size; y++) {
            for (x = 0; x < size; x++, rgba += 4) {
                ULONG back = 255UL - rgba[3];
                if (back == 255) { row[x] = (UBYTE)bg_pen; continue; }
                row[x] = pen_for(t, cm, rgba[0] + (((bg[0] >> 24) * back) >> 8),
                                 rgba[1] + (((bg[1] >> 24) * back) >> 8),
                                 rgba[2] + (((bg[2] >> 24) * back) >> 8), (UBYTE)bg_pen);
            }
            WritePixelLine8(&rp, 0, y, size, row, &tmp);
        }
        WaitBlit();
    }
    if (row) FreeVec(row);
    if (line) FreeBitMap(line);
    return bm;
}

void dplug_icon(McDockPlug *p, UWORD size, BOOL flat, struct Screen *scr, ULONG bg_pen,
                McCachedIcon *out) {
    memset(out, 0, sizeof(*out));
    if (p->size != size) {
        free_pictures(p);
        p->rgba = (UBYTE *)AllocVec((ULONG)size * size * 4UL, MEMF_PUBLIC);
        p->rgba_small = (UBYTE *)AllocVec((ULONG)MC_ICON_SMALL_SZ * MC_ICON_SMALL_SZ * 4UL, MEMF_PUBLIC);
        p->size = size;
    }
    if (!p->rgba || !p->rgba_small) return;
    if (p->builtin_ops && p->selected != p->drawn_selected) changed(p);
    p->drawn_selected = p->selected;
    if (!p->drawn) draw(p, p->rgba, size);
    if (!p->drawn_small) draw(p, p->rgba_small, MC_ICON_SMALL_SZ);
    p->drawn = p->drawn_small = TRUE;
    if (!gfx_is_rtg_truecolor(scr->RastPort.BitMap)) {
        out->large_sz = size;
        if (!p->owner) return;
        if (!p->pens_ok) {
            if (p->bm || p->bm_small) WaitBlit();
            if (p->bm) FreeBitMap(p->bm);
            if (p->bm_small) FreeBitMap(p->bm_small);
            p->bm = with_pens(p->owner, p->rgba, size, scr, bg_pen);
            p->bm_small = with_pens(p->owner, p->rgba_small, MC_ICON_SMALL_SZ, scr, bg_pen);
            p->pens_ok = TRUE;
        }
        out->bm_large = p->bm;
        out->bm_small = p->bm_small;
        out->has_icon = (BOOL)(p->bm != NULL);
        return;
    }
    out->rgba_large = p->rgba;
    out->rgba_small = p->rgba_small;
    out->large_sz = size;
    out->has_icon = TRUE;
    if (flat) {
        if (p->bm || p->bm_small) WaitBlit();
        if (p->bm) FreeBitMap(p->bm);
        if (p->bm_small) FreeBitMap(p->bm_small);
        p->bm = icon_flatten_rgba(p->rgba, size, scr, bg_pen);
        p->bm_small = icon_flatten_rgba(p->rgba_small, MC_ICON_SMALL_SZ, scr, bg_pen);
        out->bm_large = p->bm;
        out->bm_small = p->bm_small;
    }
}

ULONG dplug_click(McDockPlug *p) {
    ULONG r = plug_call(p->lib, MCDOCK_LVO_CLICK, p->inst, 0, 0);
    changed(p);
    if (p->api >= 2) p->wait_ms = 1;
    return r;
}

void dplug_menu(McDockPlug *p, struct McDockMenu *menu) {
    memset(menu, 0, sizeof(*menu));
    if (p->api < 2) return;
    plug_call(p->lib, MCDOCK_LVO_MENU, p->inst, (ULONG)menu, 0);
    if (menu->count > MCDOCK_MENU_MAX) menu->count = MCDOCK_MENU_MAX;
}

void dplug_pick(McDockPlug *p, ULONG entry) {
    if (p->api < 2) return;
    plug_call(p->lib, MCDOCK_LVO_PICK, p->inst, 0, entry);
    changed(p);
    p->wait_ms = 1;
}

void dplug_set_ink(McDockPlugs *t, ULONG argb) {
    int i;
    t->ink = argb;
    for (i = 0; i < t->count; i++) {
        if (t->slot[i].ink == argb) continue;
        t->slot[i].ink = argb;
        if (t->slot[i].api >= 3) changed(&t->slot[i]);
    }
}

BOOL dplug_takes(McDockPlug *p) {
    struct McDockDrop d;
    if (!p || p->api < 3) return FALSE;
    d.count = 0;
    d.args = NULL;
    return (BOOL)(plug_call(p->lib, MCDOCK_LVO_DROP, p->inst, (ULONG)&d, 0) != 0);
}

BOOL dplug_is_trash(McDockPlug *p) {
    struct McDockDrop d;
    if (!p || p->api < 3) return FALSE;
    d.count = MCDOCK_DROP_OWN;
    d.args = NULL;
    return (BOOL)(plug_call(p->lib, MCDOCK_LVO_DROP, p->inst, (ULONG)&d, 0) != 0);
}

void dplug_drop(McDockPlug *p, const struct WBArg *args, LONG count) {
    struct McDockDrop d;
    d.count = count;
    d.args = args;
    plug_call(p->lib, MCDOCK_LVO_DROP, p->inst, (ULONG)&d, 0);
    p->wait_ms = 1;
}

BOOL dplug_open(McDockPlug *p, char *buf, ULONG size) {
    if (!p->lib || p->api < 3) return FALSE;
    buf[0] = '\0';
    return (BOOL)(plug_call(p->lib, MCDOCK_LVO_OPEN, p->inst, (ULONG)buf, size) != 0 && buf[0]);
}

ULONG dplug_next_ms(const McDockPlugs *t) {
    ULONG next = 0xFFFFUL;
    int i;
    for (i = 0; i < t->count; i++) {
        const McDockPlug *p = &t->slot[i];
        ULONG left;
        if (!p->lib || !p->wait_ms) continue;
        left = (p->since_ms < p->wait_ms) ? (ULONG)(p->wait_ms - p->since_ms) : 0;
        if (left < next) next = left;
    }
    return next;
}

BOOL dplug_awake(const McDockPlugs *t) {
    int i;
    for (i = 0; i < t->count; i++) {
        if (t->slot[i].lib && t->slot[i].wait_ms) return TRUE;
    }
    return FALSE;
}

void dplug_live(McDockPlugs *t, ULONG ms, struct McDockFrame *f, WORD win_x, WORD win_y) {
    int i;
    for (i = 0; i < t->count; i++) {
        McDockPlug *p = &t->slot[i];
        ULONG r;
        if (!p->lib || !p->wait_ms) continue;
        p->since_ms = (UWORD)(p->since_ms + ms);
        if (p->since_ms < p->wait_ms) continue;
        f->icon_x = (WORD)(win_x + p->live_x);
        f->icon_y = (WORD)(win_y + p->live_y);
        f->icon_size = (f->screen && p->live_sz) ? p->live_sz : 0;
        f->ms = p->since_ms;
        p->since_ms = 0;
        r = plug_call(p->lib, MCDOCK_LVO_LIVE, p->inst, (ULONG)f, 0);
        p->wait_ms = (UWORD)(r & 0xFFFFUL);
        if (r & MCDOCK_LIVE_REDRAW) {
            p->dirty = TRUE;
            changed(p);
        }
    }
}

const UBYTE *dplug_redraw(McDockPlug *p) {
    UBYTE *to = (p->live_sz == p->size) ? p->rgba : (p->live_sz == MC_ICON_SMALL_SZ) ? p->rgba_small : NULL;
    if (to) draw(p, to, p->live_sz);
    changed(p);
    if (to && to == p->rgba) p->drawn = TRUE;
    else if (to) p->drawn_small = TRUE;
    return to;
}

void dplug_text(McDockPlug *p, char *buf, ULONG size) {
    plug_call(p->lib, MCDOCK_LVO_TEXT, p->inst, (ULONG)buf, size);
}

BOOL dplug_tick(McDockPlugs *t) {
    struct DateStamp ds;
    BOOL redraw = FALSE;
    LONG sec;
    int i;

    if (!t->count) return FALSE;
    DateStamp(&ds);
    sec = ds.ds_Minute * 60 + ds.ds_Tick / TICKS_PER_SECOND;
    if (sec == t->last_sec) return FALSE;
    t->last_sec = sec;
    for (i = 0; i < t->count; i++) {
        McDockPlug *p = &t->slot[i];
        if (p->lib && plug_call(p->lib, MCDOCK_LVO_TICK, p->inst, 0, 0)) {
            changed(p);
            redraw = TRUE;
        }
    }
    return redraw;
}

void dplug_free_icon(McDockPlug *p) {
    free_pictures(p);
}

static void let_go(McDockPlug *p) {
    struct Library *lib;
    free_pictures(p);
    if (!p->lib) return;
    plug_call(p->lib, MCDOCK_LVO_DISPOSE, p->inst, 0, 0);
    CloseLibrary(p->lib);
    p->lib = NULL;
    /* Flush it now, so a replaced file is picked up on the next start. */
    Forbid();
    lib = (struct Library *)FindName(&SysBase->LibList, (CONST_STRPTR)FilePart((CONST_STRPTR)p->path));
    if (lib && lib->lib_OpenCnt == 0) RemLibrary(lib);
    Permit();
}

void dplug_unload(McDockPlugs *t, int i) {
    if (i < 0 || i >= t->count) return;
    let_go(&t->slot[i]);
    t->count--;
    for (; i < t->count; i++) t->slot[i] = t->slot[i + 1];
}

void dplug_free(McDockPlugs *t) {
    int i;
    for (i = 0; i < t->count; i++) let_go(&t->slot[i]);
    t->count = 0;
}
