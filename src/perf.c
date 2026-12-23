#include "perf.h"
#include "version.h"
#include "amiga_rt.h"

#include <devices/timer.h>
#include <dos/dos.h>
#include <exec/execbase.h>
#include <graphics/gfx.h>
#include <intuition/intuitionbase.h>
#include <intuition/screens.h>
#include <proto/dos.h>
#include <proto/exec.h>
#include <proto/graphics.h>
#include <proto/intuition.h>

extern struct ExecBase *SysBase;
extern struct IntuitionBase *IntuitionBase;

#define SLOW_MS   60            /* drawing the Dock takes longer: a slow Amiga */
#define PERF_MARK "PROGDIR:Timing.on"
#define PERF_FILE "RAM:Amigravity-times.txt"

static struct Device *g_timer;
static const McConfig *g_cfg;
static ULONG g_per_ms = 709;
static BOOL g_write;
static UWORD g_ticks;
static ULONG g_notes, g_written;
static struct { ULONG n, sum, max, last, four[4]; } g_t[PERF_COUNT];

static __inline__ ULONG read_eclock(struct EClockVal *ev) {
    register struct EClockVal *_a0 __asm__("a0") = ev;
    register ULONG _d0 __asm__("d0");
    __asm__ __volatile__(
        "move.l %%a6,-(%%sp)\n\t"
        "move.l %2,%%a6\n\t"
        "jsr -60(%%a6)\n\t"
        "move.l (%%sp)+,%%a6"
        : "=r"(_d0), "+r"(_a0)
        : "d"(g_timer)
        : "d1", "a1", "cc", "memory");
    return _d0;
}

void perf_init(struct Device *timer, const McConfig *cfg) {
    BPTR lock;

    g_cfg = cfg;
    g_timer = timer;
    if (timer) {
        struct EClockVal ev;
        ULONG f = read_eclock(&ev);
        if (f >= 1000) g_per_ms = f / 1000;
    }
    lock = Lock((CONST_STRPTR)PERF_MARK, ACCESS_READ);
    if (lock) {
        UnLock(lock);
        g_write = TRUE;
    }
}

ULONG perf_now(void) {
    struct EClockVal ev;
    if (!g_timer) return 0;
    read_eclock(&ev);
    return ev.ev_lo;
}

ULONG perf_ms(ULONG since) {
    return g_timer ? (perf_now() - since) / g_per_ms : 0;
}

ULONG perf_end(int what, ULONG since) {
    ULONG ms = perf_ms(since);

    g_t[what].four[g_t[what].n & 3] = ms;
    g_t[what].n++;
    g_t[what].sum += ms;
    g_t[what].last = ms;
    if (ms > g_t[what].max) g_t[what].max = ms;
    if (what != PERF_TICK) g_notes++;
    return ms;
}

/* Slow means each of the last times: the first ones load icons from disk, and
 * another program may have had the processor. */
static BOOL slow(int what, ULONG times) {
    ULONG i;
    if (g_t[what].n < times) return FALSE;
    for (i = 1; i <= times; i++) {
        if (g_t[what].four[(g_t[what].n - i) & 3] <= SLOW_MS) return FALSE;
    }
    return TRUE;
}

BOOL perf_quick(void) {
    return (g_cfg && g_cfg->fast_draw) || slow(PERF_DOCK, 4);
}

BOOL perf_quick_thumbs(void) {
    return (g_cfg && g_cfg->fast_draw) || slow(PERF_THUMB, 2);
}

static void put(char *out, ULONG size, const char *name, ULONG v) {
    char num[12];
    rt_strcat_safe(out, name, size);
    rt_fmt_u32(num, v);
    rt_strcat_safe(out, num, size);
}

void perf_times(char *out, ULONG size) {
    static const char *const names[PERF_COUNT] = {
        "Menu:             ", "  what is behind: ", "Dock drawn:       ", "  some icons:     ", "Dock changed:     ",
        "  one step:       ", "Window picture:   ", "Timer tick:       "
    };
    int i;

    for (i = 0; i < PERF_COUNT; i++) {
        put(out, size, names[i], g_t[i].n);
        put(out, size, " times, average ", g_t[i].n ? g_t[i].sum / g_t[i].n : 0);
        put(out, size, ", longest ", g_t[i].max);
        put(out, size, ", last ", g_t[i].last);
        rt_strcat_safe(out, "\n", size);
    }
}

static void write_times(void) {
    static char out[1200];
    UWORD fl = SysBase->AttnFlags;
    WORD w = 0, h = 0;
    ULONG depth = 0, lock;
    struct Screen *scr;
    BPTR fh;

    lock = LockIBase(0);
    scr = IntuitionBase->FirstScreen;
    if (scr) { w = scr->Width; h = scr->Height; }
    UnlockIBase(lock);
    scr = LockPubScreen(NULL);
    if (scr) {
        depth = GetBitMapAttr(scr->RastPort.BitMap, BMA_DEPTH);
        UnlockPubScreen(NULL, scr);
    }

    rt_strncpy(out, "Amigravity " MC_VERSION ", times in ms\n", sizeof(out));
    put(out, sizeof(out), "CPU: 680", (fl & 0x80) ? 60 : (fl & AFF_68040) ? 40 : (fl & AFF_68030) ? 30 : 20);
    put(out, sizeof(out), "  Screen: ", (ULONG)w);
    put(out, sizeof(out), "x", (ULONG)h);
    put(out, sizeof(out), "x", depth);
    if (g_cfg) {
        put(out, sizeof(out), "\nOpacity: Dock ", g_cfg->dock_bg_opacity);
        put(out, sizeof(out), ", menu ", g_cfg->menu_opacity);
        put(out, sizeof(out), "  Fast drawing: ", g_cfg->fast_draw ? 1 : 0);
        put(out, sizeof(out), ", in use ", perf_quick() ? 1 : 0);
        put(out, sizeof(out), "/", perf_quick_thumbs() ? 1 : 0);
    }
    rt_strcat_safe(out, "\n\n", sizeof(out));
    perf_times(out, sizeof(out));
    fh = Open((CONST_STRPTR)PERF_FILE, MODE_NEWFILE);
    if (!fh) return;
    Write(fh, out, (LONG)rt_strlen(out));
    Close(fh);
}

void perf_tick(void) {
    if (!g_write || ++g_ticks < 50) return;
    g_ticks = 0;
    if (g_notes == g_written) return;
    g_written = g_notes;
    write_times();
}

void perf_exit(void) {
    if (g_write && g_notes) write_times();
    g_timer = NULL;
}
