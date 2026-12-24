#include "wb_watch.h"
#include "amiga_rt.h"
#include "gfx_scale.h"

#include <dos/dos.h>
#include <dos/notify.h>
#include <graphics/layers.h>
#include <graphics/rastport.h>
#include <intuition/intuition.h>
#include <intuition/screens.h>
#include <utility/hooks.h>
#include <utility/tagitem.h>
#include <workbench/workbench.h>
#include <proto/dos.h>
#include <proto/exec.h>
#include <proto/graphics.h>
#include <proto/intuition.h>
#include <proto/layers.h>
#include <proto/wb.h>

extern struct Library *LayersBase;
extern struct Library *WorkbenchBase;

#define WB_PREFS    "ENV:Sys/wbpattern.prefs"
#define GRID_X      6
#define GRID_Y      4
#define POINTS      (GRID_X * GRID_Y)
#define HIDDEN      0xFFFFFFFFUL
#define WAIT_SECS   8
#define START_SECS  60   /* a program in WBStartup may be there before the backdrop is */

static BOOL st_started;
static LONG st_last_sec = -1;
static struct DateStamp st_date;
static LONG st_size;
static ULONG st_seen[POINTS];   /* the backdrop's colours a second ago */
static WORD st_left;            /* seconds to wait for the new backdrop at most */
static BOOL st_moved;
static WORD st_young = START_SECS;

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

/* Reads the backdrop where no window covers it. FALSE if the layers are locked:
 * Workbench and Opus hold them for a whole icon drag, and waiting here would
 * stop the Dock until the icon is dropped. */
static BOOL look(ULONG *out) {
    struct Screen *scr = LockPubScreen((CONST_STRPTR)"Workbench");
    struct RastPort rp;
    int i;

    for (i = 0; i < POINTS; i++) out[i] = HIDDEN;
    if (!scr) return TRUE;
    if (gfx_is_rtg_truecolor(scr->RastPort.BitMap)) {
        InitRastPort(&rp);
        rp.BitMap = scr->RastPort.BitMap;
        for (i = 0; i < POINTS; i++) {
            WORD x = (WORD)((ULONG)scr->Width * (2 * (i % GRID_X) + 1) / (2 * GRID_X));
            WORD y = (WORD)((ULONG)scr->Height * (2 * (i / GRID_X) + 1) / (2 * GRID_Y));
            struct Layer *l;
            BOOL bare;

            if (!AttemptSemaphore(&scr->LayerInfo.Lock)) {
                UnlockPubScreen(NULL, scr);
                return FALSE;
            }
            l = WhichLayer(&scr->LayerInfo, x, y);
            bare = (BOOL)!l;
            if (l && l->Window) {
                ULONG f = ((struct Window *)l->Window)->Flags;
                bare = (BOOL)((f & WFLG_BACKDROP) && (f & WFLG_WBENCHWINDOW));
            }
            ReleaseSemaphore(&scr->LayerInfo.Lock);
            if (bare) {
                UBYTE px[4];
                gfx_read_rgb(px, 3, &rp, (UWORD)x, (UWORD)y, 1, 1);
                out[i] = ((ULONG)px[0] << 16) | ((ULONG)px[1] << 8) | px[2];
            }
        }
    }
    UnlockPubScreen(NULL, scr);
    return TRUE;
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

void wbwatch_start(void) {
    if (!look(st_seen)) return;
    prefs_changed();
    st_started = TRUE;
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

    if (!look(now)) return FALSE;
    if (prefs_changed()) {
        st_left = WAIT_SECS;
        st_moved = FALSE;
    }
    if (st_young > 0 && st_left == 0) {
        differs = (BOOL)(st_started && recoloured(st_seen, now));
        if (differs) st_moved = TRUE;
        else if (st_moved) {
            st_moved = FALSE;
            done = TRUE;
        }
        st_young--;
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

/* ---- Workbench V45+ Setup/Cleanup Hook + ENV:Sys prefs notify ---- */

extern void mc_wb_sc_entry(void);

static const char *const g_sys_prefs_files[] = {
    "ENV:Sys/ScreenMode.prefs",
    "ENV:Sys/Font.prefs",
    "ENV:Sys/gui.prefs",
    "ENV:Sys/palette.prefs",
    "ENV:Sys/fullpalette.prefs",
    "ENV:Sys/IControl.prefs",
    "ENV:Sys/Reaction.prefs"
};
#define NUM_SYS_PREFS ((int)(sizeof(g_sys_prefs_files) / sizeof(g_sys_prefs_files[0])))

static struct NotifyRequest g_nr[NUM_SYS_PREFS];
static BOOL g_nr_active[NUM_SYS_PREFS];
static ULONG g_nr_hash[NUM_SYS_PREFS];
static BOOL g_nr_valid[NUM_SYS_PREFS];
static BYTE g_sig_prefs = -1;

static struct Hook g_sc_hook;
static struct Task *g_sc_task = NULL;
static BYTE g_sig_cleanup = -1;
static BYTE g_sig_setup = -1;
static BOOL g_sc_installed = FALSE;
static volatile BOOL g_sc_has_windows = FALSE;
static volatile BOOL g_sc_pending_cleanup = FALSE;
static volatile BOOL g_sc_pending_setup = FALSE;

static BOOL hash_file(const char *path, ULONG *out_hash) {
    BPTR fh;
    UBYTE buf[256];
    LONG n, i;
    ULONG h = 2166136261UL;

    fh = Open((CONST_STRPTR)path, MODE_OLDFILE);
    if (!fh) {
        *out_hash = 0;
        return FALSE;
    }
    while ((n = Read(fh, buf, sizeof(buf))) > 0) {
        for (i = 0; i < n; i++) {
            h ^= (ULONG)buf[i];
            h *= 16777619UL;
        }
    }
    Close(fh);
    *out_hash = h;
    return TRUE;
}

/* Called on the Workbench task! Do not call CloseWindow/RemoveAppWindow here. */
__attribute__((used)) LONG mc_wb_sc_c(struct Hook *hook, APTR reserved,
                                      struct SetupCleanupHookMsg *msg) {
    (void)hook;
    (void)reserved;
    if (!msg || msg->schm_Length < sizeof(struct SetupCleanupHookMsg)) return 0;

    if (msg->schm_State == SCHMSTATE_TryCleanup || msg->schm_State == SCHMSTATE_Cleanup) {
        if (g_sc_task && g_sig_cleanup >= 0) {
            g_sc_pending_setup = FALSE;
            g_sc_pending_cleanup = TRUE;
            Signal(g_sc_task, 1UL << g_sig_cleanup);
        }
        return 0;
    }

    if (msg->schm_State == SCHMSTATE_Setup) {
        if (g_sc_task && g_sig_setup >= 0) {
            g_sc_pending_cleanup = FALSE;
            g_sc_pending_setup = TRUE;
            Signal(g_sc_task, 1UL << g_sig_setup);
        }
    }
    return 0;
}

BOOL wbwatch_sc_install(void) {
    int i;
    g_sc_task = FindTask(NULL);

    /* 1. DOS StartNotify on ENV:Sys display/GUI prefs files (OS 2.x/3.x) */
    g_sig_prefs = AllocSignal(-1);
    if (g_sig_prefs >= 0) {
        for (i = 0; i < NUM_SYS_PREFS; i++) {
            g_nr_valid[i] = hash_file(g_sys_prefs_files[i], &g_nr_hash[i]);
            memset(&g_nr[i], 0, sizeof(g_nr[i]));
            g_nr[i].nr_Name = (STRPTR)g_sys_prefs_files[i];
            g_nr[i].nr_Flags = NRF_SEND_SIGNAL;
            g_nr[i].nr_stuff.nr_Signal.nr_Task = g_sc_task;
            g_nr[i].nr_stuff.nr_Signal.nr_SignalNum = (UBYTE)g_sig_prefs;
            g_nr_active[i] = StartNotify(&g_nr[i]) ? TRUE : FALSE;
        }
    }

    /* 2. Workbench V45+ Setup/Cleanup hook (OS 3.5+/3.2) */
    if (!g_sc_installed && WorkbenchBase && WorkbenchBase->lib_Version >= 45) {
        g_sig_cleanup = AllocSignal(-1);
        g_sig_setup = AllocSignal(-1);
        if (g_sig_cleanup >= 0 && g_sig_setup >= 0) {
            struct TagItem tags[2];
            g_sc_pending_cleanup = FALSE;
            g_sc_pending_setup = FALSE;
            memset(&g_sc_hook, 0, sizeof(g_sc_hook));
            g_sc_hook.h_Entry = (ULONG (*)(void))mc_wb_sc_entry;
            tags[0].ti_Tag = WBCTRLA_AddSetupCleanupHook;
            tags[0].ti_Data = (ULONG)&g_sc_hook;
            tags[1].ti_Tag = TAG_DONE;
            tags[1].ti_Data = 0;
            if (WorkbenchControlA(NULL, tags)) {
                g_sc_installed = TRUE;
            }
        }
        if (!g_sc_installed) {
            if (g_sig_cleanup >= 0) { FreeSignal(g_sig_cleanup); g_sig_cleanup = -1; }
            if (g_sig_setup >= 0)   { FreeSignal(g_sig_setup);   g_sig_setup = -1; }
        }
    }
    return (BOOL)(g_sc_installed || g_sig_prefs >= 0);
}

void wbwatch_sc_remove(void) {
    int i;
    for (i = 0; i < NUM_SYS_PREFS; i++) {
        if (g_nr_active[i]) {
            EndNotify(&g_nr[i]);
            g_nr_active[i] = FALSE;
        }
    }
    if (g_sig_prefs >= 0) { FreeSignal(g_sig_prefs); g_sig_prefs = -1; }

    if (g_sc_installed && WorkbenchBase) {
        struct TagItem tags[2];
        tags[0].ti_Tag = WBCTRLA_RemSetupCleanupHook;
        tags[0].ti_Data = (ULONG)&g_sc_hook;
        tags[1].ti_Tag = TAG_DONE;
        tags[1].ti_Data = 0;
        WorkbenchControlA(NULL, tags);
        g_sc_installed = FALSE;
    }
    g_sc_task = NULL;
    g_sc_pending_cleanup = FALSE;
    g_sc_pending_setup = FALSE;
    if (g_sig_cleanup >= 0) { FreeSignal(g_sig_cleanup); g_sig_cleanup = -1; }
    if (g_sig_setup >= 0)   { FreeSignal(g_sig_setup);   g_sig_setup = -1; }
}

ULONG wbwatch_sc_sigmask(void) {
    ULONG m = 0;
    if (g_sig_prefs >= 0)   m |= (1UL << g_sig_prefs);
    if (g_sig_cleanup >= 0) m |= (1UL << g_sig_cleanup);
    if (g_sig_setup >= 0)   m |= (1UL << g_sig_setup);
    return m;
}

void wbwatch_sc_set_active(BOOL has_windows) {
    g_sc_has_windows = has_windows;
}

void wbwatch_sc_take(ULONG sigs, BOOL *do_cleanup, BOOL *do_setup) {
    BOOL c = FALSE, s = FALSE;

    Forbid();
    c = g_sc_pending_cleanup;
    s = g_sc_pending_setup;
    g_sc_pending_cleanup = FALSE;
    g_sc_pending_setup = FALSE;
    Permit();

    if (g_sig_prefs >= 0 && (sigs & (1UL << g_sig_prefs))) {
        int i;
        BOOL changed = FALSE;
        for (i = 0; i < NUM_SYS_PREFS; i++) {
            ULONG h = 0;
            BOOL v = hash_file(g_sys_prefs_files[i], &h);
            if (v != g_nr_valid[i] || (v && h != g_nr_hash[i])) {
                g_nr_valid[i] = v;
                g_nr_hash[i] = h;
                changed = TRUE;
            }
        }
        if (changed) c = TRUE;
    }

    if (do_cleanup) *do_cleanup = c;
    if (do_setup) *do_setup = s;
}

BOOL wbwatch_wb_is_open(void) {
    struct Screen *scr = LockPubScreen((CONST_STRPTR)"Workbench");
    if (!scr) return FALSE;
    UnlockPubScreen(NULL, scr);
    return TRUE;
}
