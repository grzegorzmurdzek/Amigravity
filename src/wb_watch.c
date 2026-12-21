#include "wb_watch.h"
#include "amiga_rt.h"
#include "gfx_scale.h"

#include <dos/dos.h>
#include <graphics/layers.h>
#include <graphics/rastport.h>
#include <intuition/intuition.h>
#include <intuition/screens.h>
#include <proto/dos.h>
#include <proto/exec.h>
#include <proto/graphics.h>
#include <proto/intuition.h>
#include <proto/layers.h>

extern struct Library *LayersBase;

#define WB_PREFS    "ENV:Sys/wbpattern.prefs"
#define GRID_X      6
#define GRID_Y      4
#define POINTS      (GRID_X * GRID_Y)
#define HIDDEN      0xFFFFFFFFUL
#define WAIT_SECS   8

static BOOL st_started;
static LONG st_last_sec = -1;
static struct DateStamp st_date;
static LONG st_size;
static ULONG st_seen[POINTS];   /* the backdrop's colours a second ago */
static WORD st_left;            /* seconds to wait for the new backdrop at most */
static BOOL st_moved;

/* TRUE when the preferences file is not what it was at the last call. */
static BOOL prefs_changed(void) {
    struct FileInfoBlock *fib;
    struct DateStamp date;
    LONG size = -1;
    BPTR lock;
    BOOL changed;

    memset(&date, 0, sizeof(date));
    fib = (struct FileInfoBlock *)AllocDosObject(DOS_FIB, NULL);
    if (!fib) return FALSE;
    lock = Lock((CONST_STRPTR)WB_PREFS, ACCESS_READ);
    if (lock) {
        if (Examine(lock, fib)) {
            date = fib->fib_Date;
            size = fib->fib_Size;
        }
        UnLock(lock);
    }
    FreeDosObject(DOS_FIB, fib);
    changed = (BOOL)(st_started &&
                     (size != st_size || date.ds_Days != st_date.ds_Days ||
                      date.ds_Minute != st_date.ds_Minute || date.ds_Tick != st_date.ds_Tick));
    st_date = date;
    st_size = size;
    return changed;
}

/* Reads the backdrop where no window covers it. */
static void look(ULONG *out) {
    struct Screen *scr = LockPubScreen((CONST_STRPTR)"Workbench");
    struct RastPort rp;
    int i;

    for (i = 0; i < POINTS; i++) out[i] = HIDDEN;
    if (!scr) return;
    if (gfx_is_rtg_truecolor(scr->RastPort.BitMap)) {
        InitRastPort(&rp);
        rp.BitMap = scr->RastPort.BitMap;
        for (i = 0; i < POINTS; i++) {
            WORD x = (WORD)((ULONG)scr->Width * (2 * (i % GRID_X) + 1) / (2 * GRID_X));
            WORD y = (WORD)((ULONG)scr->Height * (2 * (i / GRID_X) + 1) / (2 * GRID_Y));
            struct Layer *l;
            BOOL bare;

            LockLayerInfo(&scr->LayerInfo);
            l = WhichLayer(&scr->LayerInfo, x, y);
            bare = (BOOL)!l;
            if (l && l->Window) {
                ULONG f = ((struct Window *)l->Window)->Flags;
                bare = (BOOL)((f & WFLG_BACKDROP) && (f & WFLG_WBENCHWINDOW));
            }
            UnlockLayerInfo(&scr->LayerInfo);
            if (bare) {
                UBYTE px[4];
                gfx_read_rgb(px, 3, &rp, (UWORD)x, (UWORD)y, 1, 1);
                out[i] = ((ULONG)px[0] << 16) | ((ULONG)px[1] << 8) | px[2];
            }
        }
    }
    UnlockPubScreen(NULL, scr);
}

/* A moved window only hides points; a new backdrop recolours many of them. */
static BOOL recoloured(const ULONG *a, const ULONG *b) {
    int i, both = 0, differ = 0;

    for (i = 0; i < POINTS; i++) {
        if (a[i] == HIDDEN || b[i] == HIDDEN) continue;
        both++;
        if (a[i] != b[i]) differ++;
    }
    return (BOOL)(differ >= 2 && differ * 4 >= both);
}

BOOL wbwatch_tick(void) {
    struct DateStamp ds;
    ULONG now[POINTS];
    BOOL differs, done = FALSE;
    LONG sec;
    int i;

    DateStamp(&ds);
    sec = ds.ds_Minute * 60 + ds.ds_Tick / TICKS_PER_SECOND;
    if (sec == st_last_sec) return FALSE;
    st_last_sec = sec;

    look(now);
    if (prefs_changed()) {
        st_left = WAIT_SECS;
        st_moved = FALSE;
    }
    st_started = TRUE;
    if (st_left > 0) {
        differs = recoloured(st_seen, now);
        if (differs) st_moved = TRUE;
        /* done when it has changed and settled, or after a while anyway */
        if ((st_moved && !differs) || --st_left == 0) {
            st_left = 0;
            done = TRUE;
        }
    }
    for (i = 0; i < POINTS; i++) st_seen[i] = now[i];
    return done;
}
