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
    if (plug_call(p->lib, MCDOCK_LVO_QUERY, 0, 0, 0) == MCDOCK_API_VERSION) {
        p->inst = plug_call(p->lib, MCDOCK_LVO_CREATE, 0, 0, 0);
    }
    if (!p->inst) {
        CloseLibrary(p->lib);
        p->lib = NULL;
    }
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
    p->bm = p->bm_small = NULL;
    p->rgba = p->rgba_small = NULL;
    p->size = 0;
}

static void draw(McDockPlug *p, UBYTE *rgba, UWORD size) {
    struct McDockCanvas c;
    c.rgba = rgba;
    c.size = size;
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
    draw(p, p->rgba, size);
    draw(p, p->rgba_small, MC_ICON_SMALL_SZ);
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
    return plug_call(p->lib, MCDOCK_LVO_CLICK, p->inst, 0, 0);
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
        if (p->lib && plug_call(p->lib, MCDOCK_LVO_TICK, p->inst, 0, 0)) redraw = TRUE;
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
