#include "dock_plug.h"
#include "plug_call.h"
#include "ops_icon.h"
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
    p->drawn = p->drawn_small = FALSE;
}

/* The plugin may look different from now on. */
static void changed(McDockPlug *p) {
    p->drawn = p->drawn_small = FALSE;
}

static void draw(McDockPlug *p, UBYTE *rgba, UWORD size) {
    struct McDockCanvas c;
    c.rgba = rgba;
    c.size = size;
    p->pictures++;
    memset(rgba, 0, (ULONG)size * size * 4UL);
    if (p->builtin_ops) {
        ops_icon_render(rgba, size, p->selected);
        return;
    }
    plug_call(p->lib, MCDOCK_LVO_DRAW, p->inst, (ULONG)&c, 0);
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

void dplug_free(McDockPlugs *t) {
    int i;

    for (i = 0; i < t->count; i++) {
        McDockPlug *p = &t->slot[i];
        struct Library *lib;
        free_pictures(p);
        if (!p->lib) continue;
        plug_call(p->lib, MCDOCK_LVO_DISPOSE, p->inst, 0, 0);
        CloseLibrary(p->lib);
        /* Flush it now, so a replaced file is picked up on the next start. */
        Forbid();
        lib = (struct Library *)FindName(&SysBase->LibList, (CONST_STRPTR)FilePart((CONST_STRPTR)p->path));
        if (lib && lib->lib_OpenCnt == 0) RemLibrary(lib);
        Permit();
    }
    t->count = 0;
}
