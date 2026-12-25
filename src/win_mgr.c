#include "win_mgr.h"
#include "../sdk/mcdock.h"

#include <graphics/clip.h>
#include <graphics/layers.h>
#include <proto/layers.h>
#include "gfx_scale.h"
#include "amiga_rt.h"
#include "rmb_trap.h"
#include "perf.h"

#include <proto/exec.h>
#include <proto/dos.h>
#include <proto/intuition.h>
#include <proto/graphics.h>
#include <proto/layers.h>
#include <dos/dosextens.h>
#include <exec/memory.h>
#include <graphics/clip.h>
#include <graphics/scale.h>
#include <intuition/intuitionbase.h>
#include <intuition/screens.h>

extern struct ExecBase *SysBase;
extern struct IntuitionBase *IntuitionBase;
extern struct GfxBase *GfxBase;
extern struct Library *LayersBase;

typedef struct ThumbCacheEntry {
    BOOL used;
    struct Window *win;
    struct Screen *scr;
    struct BitMap *friend_bm;
    WORD win_w, win_h;
    UWORD thumb_w, thumb_h;
    UWORD depth;
    struct BitMap *bm;
    BOOL full_capture;
    ULONG stamp;
} ThumbCacheEntry;

static ThumbCacheEntry g_cache[MC_MAX_CACHE];
static ULONG g_stamp = 1;
static struct BitMap *g_scratch_bm = NULL;
static struct BitMap *g_scratch_friend = NULL;
static UWORD g_scratch_w = 0;
static UWORD g_scratch_h = 0;
static UWORD g_scratch_depth = 0;

static struct Window *g_bg_last_win = NULL;
static WORD g_bg_last_w = 0;
static WORD g_bg_last_h = 0;
static int g_bg_cooldown = 0;
static ULONG g_thumb_ms;        /* how long the last picture took */
static struct Window *g_own_ov_win = NULL;
static struct Window *g_own_dock_win = NULL;
static struct Task *g_own_task = NULL;
static struct Window *g_listed_win = NULL;

void win_mgr_set_listed_window(struct Window *win) {
    g_listed_win = win;
}

/* A Dock plugin with a window in a process of its own gives it this name (sdk/mcdock.h). */
static BOOL is_plugin_task(const struct Task *t) {
    const char *n = (const char *)t->tc_Node.ln_Name;
    const char *want = MCDOCK_PROCESS_NAME;
    if (!n) return FALSE;
    while (*want && *n == *want) { n++; want++; }
    return (BOOL)(*n == *want);
}

static BOOL is_own_window(struct Window *w) {
    BOOL own = FALSE;
    if (!w || w == g_listed_win) return FALSE;
    if (w == g_own_ov_win || w == g_own_dock_win) return TRUE;
    if (g_own_task) {
        Forbid();
        if (w->UserPort &&
            (w->UserPort->mp_Flags & PF_ACTION) == PA_SIGNAL &&
            w->UserPort->mp_SigTask &&
            (w->UserPort->mp_SigTask == g_own_task || is_plugin_task(w->UserPort->mp_SigTask))) {
            own = TRUE;
        }
        Permit();
    }
    return own;
}

void win_mgr_set_own_windows(struct Window *ov_win, struct Window *dock_win) {
    if (!g_own_task) g_own_task = FindTask(NULL);
    g_own_ov_win = ov_win;
    g_own_dock_win = dock_win;
}

static BOOL is_dock_or_ignored_unlocked(struct Window *w, BOOL include_docks, const char *ignore_titles);

static void free_cache_entry(ThumbCacheEntry *e) {
    if (e->bm) {
        WaitBlit();
        FreeBitMap(e->bm);
        e->bm = NULL;
    }
    memset(e, 0, sizeof(*e));
}

static void free_scratch_bm(void) {
    if (g_scratch_bm) {
        WaitBlit();
        FreeBitMap(g_scratch_bm);
        g_scratch_bm = NULL;
    }
    g_scratch_friend = NULL;
    g_scratch_w = 0;
    g_scratch_h = 0;
    g_scratch_depth = 0;
}

void win_mgr_init(void) {
    g_own_task = FindTask(NULL);
    memset(g_cache, 0, sizeof(g_cache));
    g_stamp = 1;
    g_scratch_bm = NULL;
}

void win_mgr_shutdown(void) {
    int i;
    for (i = 0; i < MC_MAX_CACHE; i++) {
        if (g_cache[i].used) {
            free_cache_entry(&g_cache[i]);
        }
    }
    free_scratch_bm();
}

static BOOL is_public_screen(const struct Screen *scr) {
    struct List *list = LockPubScreenList();
    struct Node *n;
    BOOL found = FALSE;
    for (n = list->lh_Head; n->ln_Succ; n = n->ln_Succ) {
        const struct PubScreenNode *p = (const struct PubScreenNode *)n;
        if (p->psn_Screen == scr && !(p->psn_Flags & PSNF_PRIVATE)) {
            found = TRUE;
            break;
        }
    }
    UnlockPubScreenList();
    return found;
}

struct Screen *win_mgr_home_screen(BOOL all_screens) {
    struct Screen *front, *s, *wb = NULL;
    ULONG lock = LockIBase(0);
    front = IntuitionBase->FirstScreen;
    for (s = front; s != NULL; s = s->NextScreen) {
        if ((s->Flags & SCREENTYPE) == WBENCHSCREEN) { wb = s; break; }
    }
    UnlockIBase(lock);
    if (all_screens || !front || front == wb || is_public_screen(front)) return front;
    return wb;
}

BOOL win_mgr_layers_busy(void) {
    BOOL busy = FALSE;
    ULONG lock = LockIBase(0);
    struct Screen *scr = IntuitionBase->FirstScreen;
    if (scr) {
        if (AttemptSemaphore(&scr->LayerInfo.Lock)) ReleaseSemaphore(&scr->LayerInfo.Lock);
        else busy = TRUE;
    }
    UnlockIBase(lock);
    return busy;
}

BOOL win_mgr_is_covered(struct Window *win) {
    struct Screen *scr;
    struct Layer *me, *l;
    struct Task *self = FindTask(NULL);
    BOOL covered = FALSE;

    if (!win || !win->WLayer || !win->WScreen) return FALSE;
    scr = win->WScreen;
    me = win->WLayer;

    LockLayerInfo(&scr->LayerInfo);
    for (l = me->front; l != NULL; l = l->front) {
        struct Window *w = (struct Window *)l->Window;
        if (!w || (l->Flags & LAYERHIDDEN)) continue; /* e.g. the title bar */
        if (w != g_listed_win && w->UserPort && (w->UserPort->mp_Flags & PF_ACTION) == PA_SIGNAL &&
            w->UserPort->mp_SigTask == self) continue;
        if (l->bounds.MinX <= me->bounds.MaxX && l->bounds.MaxX >= me->bounds.MinX &&
            l->bounds.MinY <= me->bounds.MaxY && l->bounds.MaxY >= me->bounds.MinY) {
            covered = TRUE;
            break;
        }
    }
    UnlockLayerInfo(&scr->LayerInfo);
    return covered;
}

struct Window *win_mgr_window_behind(struct Window *win) {
    struct Screen *scr;
    struct Layer *l;
    struct Task *self = FindTask(NULL);
    struct Window *behind = NULL;

    if (!win || !win->WLayer || !win->WScreen) return NULL;
    scr = win->WScreen;

    LockLayerInfo(&scr->LayerInfo);
    for (l = win->WLayer->back; l != NULL; l = l->back) {
        struct Window *w = (struct Window *)l->Window;
        if (!w) continue;
        /* Our own popups are about to close, so they cannot mark a place. */
        if (w != g_listed_win && w->UserPort && (w->UserPort->mp_Flags & PF_ACTION) == PA_SIGNAL &&
            w->UserPort->mp_SigTask == self) continue;
        behind = w;
        break;
    }
    UnlockLayerInfo(&scr->LayerInfo);
    return behind;
}

static BOOL window_exists_unlocked(struct Window *target) {
    struct Screen *s;
    struct Window *w;
    for (s = IntuitionBase->FirstScreen; s != NULL; s = s->NextScreen) {
        for (w = s->FirstWindow; w != NULL; w = w->NextWindow) {
            if (w == target) return TRUE;
        }
    }
    return FALSE;
}

static void prune_closed_windows(void) {
    struct Window *alive[MC_MAX_CACHE * 4];
    int n_alive = 0;
    int i, j;
    ULONG lock = LockIBase(0);
    struct Screen *s;
    struct Window *w;

    for (s = IntuitionBase->FirstScreen; s != NULL; s = s->NextScreen) {
        for (w = s->FirstWindow; w != NULL; w = w->NextWindow) {
            if (n_alive < (int)(sizeof(alive) / sizeof(alive[0]))) {
                alive[n_alive++] = w;
            }
        }
    }
    UnlockIBase(lock);

    for (i = 0; i < MC_MAX_CACHE; i++) {
        if (!g_cache[i].used) continue;
        BOOL found = FALSE;
        for (j = 0; j < n_alive; j++) {
            if (alive[j] == g_cache[i].win) {
                found = TRUE;
                break;
            }
        }
        if (!found) {
            free_cache_entry(&g_cache[i]);
        }
    }
}

static ThumbCacheEntry *find_or_alloc_cache(struct Window *win) {
    int i;
    int free_idx = -1;
    int oldest_idx = 0;
    ULONG oldest_stamp = 0xFFFFFFFFUL;

    for (i = 0; i < MC_MAX_CACHE; i++) {
        if (g_cache[i].used) {
            if (g_cache[i].win == win) {
                return &g_cache[i];
            }
            if (g_cache[i].stamp < oldest_stamp) {
                oldest_stamp = g_cache[i].stamp;
                oldest_idx = i;
            }
        } else if (free_idx < 0) {
            free_idx = i;
        }
    }
    if (free_idx >= 0) {
        return &g_cache[free_idx];
    }
    free_cache_entry(&g_cache[oldest_idx]);
    return &g_cache[oldest_idx];
}

static void compute_thumb_size(WORD win_w, WORD win_h, UWORD *out_w, UWORD *out_h) {
    ULONG tw, th;
    if (win_w < 16) win_w = 16;
    if (win_h < 16) win_h = 16;

    /* Scale down preserving aspect ratio within MC_THUMB_MAX_W x MC_THUMB_MAX_H */
    if ((ULONG)win_w * MC_THUMB_MAX_H >= (ULONG)win_h * MC_THUMB_MAX_W) {
        tw = (win_w < MC_THUMB_MAX_W) ? (ULONG)win_w : MC_THUMB_MAX_W;
        th = (tw * (ULONG)win_h) / (ULONG)win_w;
    } else {
        th = (win_h < MC_THUMB_MAX_H) ? (ULONG)win_h : MC_THUMB_MAX_H;
        tw = (th * (ULONG)win_w) / (ULONG)win_h;
    }
    if (tw < 16) tw = 16;
    if (th < 12) th = 12;
    *out_w = (UWORD)tw;
    *out_h = (UWORD)th;
}

static BOOL ensure_scratch_bm(UWORD w, UWORD h, UWORD depth, struct BitMap *friend_bm) {
    if (g_scratch_bm &&
        g_scratch_w >= w &&
        g_scratch_h >= h &&
        g_scratch_depth == depth &&
        g_scratch_friend == friend_bm) {
        return TRUE;
    }
    free_scratch_bm();
    g_scratch_bm = AllocBitMap(w, h, depth, BMF_MINPLANES | BMF_CLEAR, friend_bm);
    if (!g_scratch_bm) return FALSE;
    g_scratch_w = w;
    g_scratch_h = h;
    g_scratch_depth = depth;
    g_scratch_friend = friend_bm;
    return TRUE;
}

#define MAX_VIS_RECTS 32

static void capture_window_internal(struct Window *target_win) {
    struct Screen *scr;
    struct Window *win;
    struct BitMap *friend_bm;
    WORD scr_w, scr_h;
    WORD win_w, win_h;
    WORD cx0, cy0, cx1, cy1, clip_w, clip_h;
    UWORD depth;
    struct Rectangle vis_rects[MAX_VIS_RECTS];
    int n_rects = 0;
    ULONG vis_area = 0;
    ULONG total_area;
    ULONG vis_pct;
    UWORD thumb_w, thumb_h;
    ThumbCacheEntry *entry;
    ULONG lock;

    if (!GfxBase || !IntuitionBase) return;

    lock = LockIBase(0);
    scr = IntuitionBase->FirstScreen;
    if (!scr) {
        UnlockIBase(lock);
        return;
    }
    if (target_win == NULL) {
        win = IntuitionBase->ActiveWindow;
    } else {
        win = target_win;
    }
    if (!win || win->WScreen != scr || (win->Flags & WFLG_BACKDROP) || is_own_window(win)) {
        UnlockIBase(lock);
        return;
    }
    if (is_dock_or_ignored_unlocked(win, FALSE, NULL)) {
        UnlockIBase(lock);
        return;
    }
    /* Verify win is in scr->FirstWindow */
    {
        struct Window *it;
        BOOL ok = FALSE;
        for (it = scr->FirstWindow; it != NULL; it = it->NextWindow) {
            if (it == win) { ok = TRUE; break; }
        }
        if (!ok) {
            UnlockIBase(lock);
            return;
        }
    }

    scr_w = scr->Width;
    scr_h = scr->Height;
    win_w = win->Width;
    win_h = win->Height;
    friend_bm = scr->RastPort.BitMap;
    if (!friend_bm || win_w < 24 || win_h < 24) {
        UnlockIBase(lock);
        return;
    }

    cx0 = win->LeftEdge;
    cy0 = win->TopEdge;
    cx1 = (WORD)(cx0 + win_w - 1);
    cy1 = (WORD)(cy0 + win_h - 1);
    if (cx0 < 0) cx0 = 0;
    if (cy0 < 0) cy0 = 0;
    if (cx1 >= scr_w) cx1 = (WORD)(scr_w - 1);
    if (cy1 >= scr_h) cy1 = (WORD)(scr_h - 1);
    clip_w = (WORD)(cx1 - cx0 + 1);
    clip_h = (WORD)(cy1 - cy0 + 1);
    if (clip_w < 16 || clip_h < 16) {
        UnlockIBase(lock);
        return;
    }

    if (win->WLayer) {
        struct ClipRect *cr;
        if (!AttemptLockLayerRom(win->WLayer)) {
            UnlockIBase(lock);
            return;
        }
        for (cr = win->WLayer->ClipRect; cr != NULL && n_rects < MAX_VIS_RECTS; cr = cr->Next) {
            if (cr->obscured == 0) {
                WORD rx0 = cr->bounds.MinX;
                WORD ry0 = cr->bounds.MinY;
                WORD rx1 = cr->bounds.MaxX;
                WORD ry1 = cr->bounds.MaxY;
                if (rx0 < cx0) rx0 = cx0;
                if (ry0 < cy0) ry0 = cy0;
                if (rx1 > cx1) rx1 = cx1;
                if (ry1 > cy1) ry1 = cy1;
                if (rx1 >= rx0 && ry1 >= ry0) {
                    vis_rects[n_rects].MinX = rx0;
                    vis_rects[n_rects].MinY = ry0;
                    vis_rects[n_rects].MaxX = rx1;
                    vis_rects[n_rects].MaxY = ry1;
                    vis_area += (ULONG)(rx1 - rx0 + 1) * (ULONG)(ry1 - ry0 + 1);
                    n_rects++;
                }
            }
        }
        UnlockLayerRom(win->WLayer);
    }
    UnlockIBase(lock);

    /* Never call graphics/BitMap functions inside LockIBase! */
    depth = (UWORD)GetBitMapAttr(friend_bm, BMA_DEPTH);
    if (depth == 0 || depth > 32) depth = friend_bm->Depth;

    if (n_rects == 0 || vis_area == 0) return;
    total_area = (ULONG)clip_w * (ULONG)clip_h;
    vis_pct = (vis_area * 100UL) / total_area;

    /* Check if we already have a clean full capture and current view is mostly occluded */
    {
        int i;
        for (i = 0; i < MC_MAX_CACHE; i++) {
            if (g_cache[i].used && g_cache[i].win == win) {
                if (g_cache[i].full_capture &&
                    g_cache[i].win_w == win_w &&
                    g_cache[i].win_h == win_h &&
                    g_cache[i].friend_bm == friend_bm &&
                    vis_pct < 85) {
                    g_cache[i].stamp = g_stamp++;
                    return;
                }
                break;
            }
        }
    }
    if (vis_pct < 15) return;

    compute_thumb_size(clip_w, clip_h, &thumb_w, &thumb_h);
    if (!ensure_scratch_bm((UWORD)clip_w, (UWORD)clip_h, depth, friend_bm)) {
        return;
    }

    /* Clear scratch bitmap cleanly, where a part of the window is hidden */
    if (vis_area < total_area) {
        struct RastPort srp;
        InitRastPort(&srp);
        srp.BitMap = g_scratch_bm;
        SetRast(&srp, 0);
    }

    /* Blit visible rectangles OUTSIDE LockIBase to avoid deadlocks with Picasso96/Layers */
    {
        int r;
        for (r = 0; r < n_rects; r++) {
            WORD rx0 = vis_rects[r].MinX;
            WORD ry0 = vis_rects[r].MinY;
            WORD rw = (WORD)(vis_rects[r].MaxX - rx0 + 1);
            WORD rh = (WORD)(vis_rects[r].MaxY - ry0 + 1);
            BltBitMap(friend_bm, rx0, ry0,
                      g_scratch_bm, (WORD)(rx0 - cx0), (WORD)(ry0 - cy0),
                      rw, rh, 0xC0, 0xFF, NULL);
        }
        WaitBlit();
    }

    entry = find_or_alloc_cache(win);
    if (!entry) return;

    /* Allocate/resize destination thumbnail bitmap */
    {
        UWORD req_w = ScalerDiv((UWORD)clip_w, thumb_w, (UWORD)clip_w);
        UWORD req_h = ScalerDiv((UWORD)clip_h, thumb_h, (UWORD)clip_h);
        if (req_w < thumb_w) req_w = thumb_w;
        if (req_h < thumb_h) req_h = thumb_h;

        if (!entry->used || !entry->bm ||
            entry->thumb_w != thumb_w || entry->thumb_h != thumb_h ||
            entry->depth != depth || entry->friend_bm != friend_bm) {
            if (entry->bm) {
                WaitBlit();
                FreeBitMap(entry->bm);
                entry->bm = NULL;
            }
            entry->bm = AllocBitMap(req_w, req_h, depth, BMF_MINPLANES | BMF_CLEAR, friend_bm);
            if (!entry->bm) {
                memset(entry, 0, sizeof(*entry));
                return;
            }
        }
    }

    {
        ULONG t0 = perf_now();
        gfx_quick_scale = perf_quick_thumbs();
        gfx_shrink_scratch(g_scratch_bm, (UWORD)clip_w, (UWORD)clip_h, entry->bm, thumb_w, thumb_h);
        gfx_quick_scale = FALSE;
        g_thumb_ms = perf_end(PERF_THUMB, t0);
    }

    entry->used = TRUE;
    entry->win = win;
    entry->scr = scr;
    entry->friend_bm = friend_bm;
    entry->win_w = win_w;
    entry->win_h = win_h;
    entry->thumb_w = thumb_w;
    entry->thumb_h = thumb_h;
    entry->depth = depth;
    entry->full_capture = (vis_pct >= 85);
    entry->stamp = g_stamp++;
}

void win_mgr_capture_window(struct Window *target_win) {
    if (!target_win) return;
    prune_closed_windows();
    capture_window_internal(target_win);
}

void win_mgr_attach_thumb(McWindowEntry *entry) {
    int c;
    if (!entry || !entry->win) return;
    for (c = 0; c < MC_MAX_CACHE; c++) {
        if (g_cache[c].used && g_cache[c].win == entry->win && g_cache[c].bm) {
            entry->thumb_bm = g_cache[c].bm;
            entry->thumb_w = g_cache[c].thumb_w;
            entry->thumb_h = g_cache[c].thumb_h;
            entry->thumb_full = g_cache[c].full_capture;
            return;
        }
    }
}

void win_mgr_capture_active(BOOL calm) {
    static BOOL calm_done;
    ULONG lock;
    struct Window *aw;
    WORD aw_w = 0, aw_h = 0;

    if (!calm) calm_done = FALSE;
    else if (calm_done) return;

    lock = LockIBase(0);
    aw = IntuitionBase->ActiveWindow;
    if (aw) {
        aw_w = aw->Width;
        aw_h = aw->Height;
    }
    UnlockIBase(lock);

    if (aw && aw == g_bg_last_win && aw_w == g_bg_last_w && aw_h == g_bg_last_h) {
        if (g_bg_cooldown > 0) {
            g_bg_cooldown--;
            return;
        }
    }
    if (perf_quick_thumbs() && (aw != g_bg_last_win || aw_w != g_bg_last_w || aw_h != g_bg_last_h)) {
        /* someone going through windows: wait until one stays */
        g_bg_last_win = aw;
        g_bg_last_w = aw_w;
        g_bg_last_h = aw_h;
        g_bg_cooldown = 1;
        return;
    }
    g_bg_last_win = aw;
    g_bg_last_w = aw_w;
    g_bg_last_h = aw_h;
    /* the longer it takes, the more seldom: about a hundredth of the time at most */
    g_bg_cooldown = (g_thumb_ms > 40) ? (g_thumb_ms < 1200 ? (int)(g_thumb_ms / 10) : 120) : 4;

    calm_done = calm;
    prune_closed_windows();
    capture_window_internal(NULL);
}

void win_mgr_capture_front_screen(struct Window *ignore_win, BOOL enable_snapshots) {
    struct Window *wins[MC_MAX_WINDOWS];
    int count = 0;
    int i;
    ULONG lock;

    prune_closed_windows();
    if (!enable_snapshots) return;

    lock = LockIBase(0);
    if (IntuitionBase->FirstScreen) {
        struct Window *w;
        for (w = IntuitionBase->FirstScreen->FirstWindow; w != NULL && count < MC_MAX_WINDOWS; w = w->NextWindow) {
            if (w != ignore_win && !is_own_window(w) && !(w->Flags & WFLG_BACKDROP)) {
                wins[count++] = w;
            }
        }
    }
    UnlockIBase(lock);

    for (i = 0; i < count; i++) {
        capture_window_internal(wins[i]);
    }
}

static BOOL is_dock_or_ignored_unlocked(struct Window *w, BOOL include_docks, const char *ignore_titles) {
    const char *wtitle = (const char *)w->Title;
    const char *tname = NULL;

    if (w->UserPort && ((w->UserPort->mp_Flags & PF_ACTION) == PA_SIGNAL) && w->UserPort->mp_SigTask) {
        struct Task *t = (struct Task *)w->UserPort->mp_SigTask;
        if (t->tc_Node.ln_Name && t->tc_Node.ln_Name[0]) {
            tname = (const char *)t->tc_Node.ln_Name;
        }
    }

    if (!include_docks) {
        static const char *const dock_names[] = {
            "WBDock", "AmiDock", "PolyDock", "ToolManager", "GoVD", NULL
        };
        int d;
        for (d = 0; dock_names[d] != NULL; d++) {
            if ((wtitle && rt_strcasestr(wtitle, dock_names[d])) ||
                (tname && rt_strcasestr(tname, dock_names[d]))) {
                return TRUE;
            }
        }
        /* Also skip borderless, non-draggable, non-closable desktop widgets */
        if ((w->Flags & WFLG_BORDERLESS) &&
            !(w->Flags & WFLG_DRAGBAR) &&
            !(w->Flags & WFLG_CLOSEGADGET) &&
            !(w->Flags & WFLG_SIZEGADGET)) {
            return TRUE;
        }
    }

    if (ignore_titles && ignore_titles[0]) {
        char pat[48];
        const char *p = ignore_titles;
        while (*p) {
            int plen = 0;
            while (*p == ',' || *p == ' ' || *p == '\t') p++;
            while (*p && *p != ',' && plen + 1 < (int)sizeof(pat)) {
                pat[plen++] = *p++;
            }
            while (plen > 0 && (pat[plen - 1] == ' ' || pat[plen - 1] == '\t')) {
                plen--;
            }
            pat[plen] = '\0';
            if (plen > 0) {
                if ((wtitle && rt_strcasestr(wtitle, pat)) ||
                    (tname && rt_strcasestr(tname, pat))) {
                    return TRUE;
                }
            }
            if (*p == ',') p++;
        }
    }

    return FALSE;
}

void win_mgr_collect(McWindowList *out, struct Window *ignore_win,
                     BOOL include_backdrop, BOOL include_docks,
                     const char *ignore_titles, BOOL front_screen_only) {
    ULONG lock;
    struct Screen *s;
    struct Window *w;
    int i;

    memset(out, 0, sizeof(*out));
    lock = LockIBase(0);

    out->front_screen = IntuitionBase->FirstScreen;
    if (out->front_screen) {
        out->front_w = out->front_screen->Width;
        out->front_h = out->front_screen->Height;
        out->front_bar_h = out->front_screen->BarHeight;
    }

    for (s = IntuitionBase->FirstScreen; s != NULL; s = s->NextScreen) {
        if (front_screen_only && s != IntuitionBase->FirstScreen) {
            break;
        }
        for (w = s->FirstWindow; w != NULL; w = w->NextWindow) {
            McWindowEntry *e;
            const char *wtitle;
            const char *stitle;

            if (w == ignore_win || is_own_window(w)) continue;
            if (!include_backdrop && (w->Flags & WFLG_BACKDROP)) continue;
            if (is_dock_or_ignored_unlocked(w, include_docks, ignore_titles)) continue;
            if (out->count >= MC_MAX_WINDOWS) break;

            e = &out->items[out->count];
            memset(e, 0, sizeof(*e));
            e->win = w;
            e->scr = s;
            e->left = w->LeftEdge;
            e->top = w->TopEdge;
            e->width = w->Width;
            e->height = w->Height;
            e->scr_width = s->Width;
            e->scr_height = s->Height;
            e->scr_bar_height = s->BarHeight;
            e->is_active = (w == IntuitionBase->ActiveWindow);
            e->is_front_screen = (s == IntuitionBase->FirstScreen);
            e->has_close_gadget = (w->Flags & WFLG_CLOSEGADGET) ? TRUE : FALSE;
            e->is_backdrop = (w->Flags & WFLG_BACKDROP) ? TRUE : FALSE;

            wtitle = (const char *)w->Title;
            if (!wtitle || !wtitle[0]) {
                wtitle = (const char *)w->ScreenTitle;
            }
            if (!wtitle || !wtitle[0]) {
                wtitle = "(Bez tytulu)";
            }
            rt_strncpy(e->title, wtitle, sizeof(e->title));
            if (w->ScreenTitle && ((const char *)w->ScreenTitle)[0]) {
                rt_strncpy(e->win_scr_title, (const char *)w->ScreenTitle, sizeof(e->win_scr_title));
            }

            stitle = (const char *)s->Title;
            if (!stitle || !stitle[0]) stitle = (const char *)s->DefaultTitle;
            if (!stitle || !stitle[0]) stitle = "Screen";
            rt_strncpy(e->screen_title, stitle, sizeof(e->screen_title));

            Forbid();
            if (w->UserPort && ((w->UserPort->mp_Flags & PF_ACTION) == PA_SIGNAL) && w->UserPort->mp_SigTask) {
                struct Task *t = (struct Task *)w->UserPort->mp_SigTask;
                e->owner_task = t;
                if (t->tc_Node.ln_Name && t->tc_Node.ln_Name[0]) {
                    rt_strncpy(e->task_name, (const char *)t->tc_Node.ln_Name, sizeof(e->task_name));
                }
                if (t->tc_Node.ln_Type == NT_PROCESS) {
                    struct Process *pr = (struct Process *)t;
                    e->has_home = (BOOL)(pr->pr_HomeDir != 0);
                    if (pr->pr_CLI != 0) {
                        struct CommandLineInterface *cli = (struct CommandLineInterface *)BADDR(pr->pr_CLI);
                        if (cli && cli->cli_CommandName != 0) {
                            const UBYTE *bstr = (const UBYTE *)BADDR(cli->cli_CommandName);
                            if (bstr && bstr[0] > 0) {
                                ULONG clen = bstr[0];
                                if (clen >= sizeof(e->cmd_name)) clen = sizeof(e->cmd_name) - 1;
                                memcpy(e->cmd_name, bstr + 1, clen);
                                e->cmd_name[clen] = '\0';
                            }
                        }
                    }
                }
            }
            Permit();
            if (e->task_name[0] == '\0') {
                rt_strncpy(e->task_name, "AmigaTask", sizeof(e->task_name));
            }
            e->is_wb_drawer = (rt_stricmp(e->task_name, "Workbench") == 0);

            out->count++;
        }
        if (out->count >= MC_MAX_WINDOWS) break;
    }

    UnlockIBase(lock);

    /* Attach cached thumbnails outside IBase lock */
    for (i = 0; i < out->count; i++) {
        int c;
        for (c = 0; c < MC_MAX_CACHE; c++) {
            if (g_cache[c].used && g_cache[c].win == out->items[i].win && g_cache[c].bm) {
                out->items[i].thumb_bm = g_cache[c].bm;
                out->items[i].thumb_w = g_cache[c].thumb_w;
                out->items[i].thumb_h = g_cache[c].thumb_h;
                out->items[i].thumb_full = g_cache[c].full_capture;
                break;
            }
        }
    }
}

ULONG win_mgr_get_state_signature(BOOL include_backdrop, BOOL include_docks,
                                  const char *ignore_titles, BOOL front_screen_only) {
    ULONG lock;
    struct Screen *s;
    struct Window *w;
    ULONG hash = 2166136261UL;
    int cnt = 0;

    lock = LockIBase(0);
    hash ^= (ULONG)IntuitionBase->FirstScreen;
    hash *= 16777619UL;
    hash ^= (ULONG)IntuitionBase->ActiveWindow;
    hash *= 16777619UL;

    for (s = IntuitionBase->FirstScreen; s != NULL; s = s->NextScreen) {
        if (front_screen_only && s != IntuitionBase->FirstScreen) break;
        for (w = s->FirstWindow; w != NULL; w = w->NextWindow) {
            if (is_own_window(w)) continue;
            if (!include_backdrop && (w->Flags & WFLG_BACKDROP)) continue;
            if (is_dock_or_ignored_unlocked(w, include_docks, ignore_titles)) continue;
            hash ^= (ULONG)w;
            hash *= 16777619UL;
            if (w->Title) {
                const char *p = (const char *)w->Title;
                while (*p) {
                    hash ^= (UBYTE)(*p++);
                    hash *= 16777619UL;
                }
            }
            cnt++;
            if (cnt >= MC_MAX_WINDOWS) break;
        }
        if (cnt >= MC_MAX_WINDOWS) break;
    }
    UnlockIBase(lock);
    hash ^= (ULONG)cnt;
    return hash;
}

void win_mgr_restore_depth(struct Window *win, struct Window *behind) {
    ULONG lock;
    BOOL found;

    if (!win) return;
    lock = LockIBase(0);
    found = behind && window_exists_unlocked(behind) && behind->WScreen == win->WScreen;
    UnlockIBase(lock);

    if (found) MoveWindowInFrontOf(win, behind);
    else WindowToBack(win);
}

BOOL win_mgr_switch_to(struct Window *target) {
    ULONG lock;
    struct Screen *scr = NULL;
    BOOL found;

    if (!target) return FALSE;
    lock = LockIBase(0);
    found = window_exists_unlocked(target);
    if (found) {
        scr = target->WScreen;
    }
    UnlockIBase(lock);

    if (!found || !scr) return FALSE;
    if (scr != IntuitionBase->FirstScreen) {
        ScreenToFront(scr);
    }
    WindowToFront(target);
    ActivateWindow(target);
    return TRUE;
}

BOOL win_mgr_bring_group_to_front(struct Window *const *targets, int count) {
    struct Window *valid[MC_MAX_WINDOWS];
    struct Screen *scrs[MC_MAX_WINDOWS];
    int n = 0;
    int i;
    ULONG lock;

    if (!targets || count <= 0) return FALSE;
    if (count > MC_MAX_WINDOWS) count = MC_MAX_WINDOWS;

    lock = LockIBase(0);
    for (i = 0; i < count; i++) {
        if (targets[i] && window_exists_unlocked(targets[i])) {
            valid[n] = targets[i];
            scrs[n] = targets[i]->WScreen;
            n++;
        }
    }
    UnlockIBase(lock);

    if (n == 0) return FALSE;

    /* Bring back-to-front so targets[0] ends up on top and active */
    for (i = n - 1; i >= 0; i--) {
        if (scrs[i] && scrs[i] != IntuitionBase->FirstScreen) {
            ScreenToFront(scrs[i]);
        }
        WindowToFront(valid[i]);
    }
    ActivateWindow(valid[0]);
    return TRUE;
}

void win_mgr_send_group_to_back(struct Window *const *targets, int count) {
    struct Window *valid[MC_MAX_WINDOWS];
    int n = 0;
    int i;
    ULONG lock;

    if (!targets || count <= 0) return;
    if (count > MC_MAX_WINDOWS) count = MC_MAX_WINDOWS;

    lock = LockIBase(0);
    for (i = 0; i < count; i++) {
        if (targets[i] && window_exists_unlocked(targets[i])) {
            valid[n++] = targets[i];
        }
    }
    UnlockIBase(lock);

    for (i = 0; i < n; i++) {
        WindowToBack(valid[i]);
    }
}

BOOL win_mgr_snap(struct Window *target, int snap_mode) {
    ULONG lock;
    struct Screen *scr = NULL;
    WORD sw = 0, sh = 0, bar_h = 0;
    WORD min_w = 80, min_h = 40;
    WORD max_w = 0, max_h = 0;
    WORD cur_w = 0, cur_h = 0;
    WORD nx, ny, nw, nh;
    BOOL found;

    if (!target) return FALSE;
    lock = LockIBase(0);
    found = window_exists_unlocked(target);
    if (found) {
        scr = target->WScreen;
        sw = scr->Width;
        sh = scr->Height;
        bar_h = scr->BarHeight;
        min_w = target->MinWidth;
        min_h = target->MinHeight;
        max_w = target->MaxWidth;
        max_h = target->MaxHeight;
        cur_w = target->Width;
        cur_h = target->Height;
    }
    UnlockIBase(lock);

    if (!found || !scr) return FALSE;

    {
        WORD top_y = (WORD)(bar_h + 1);
        WORD usable_h = (WORD)(sh - top_y);
        if (usable_h < 60) {
            top_y = 0;
            usable_h = sh;
        }

        if (snap_mode == MC_SNAP_LEFT) {
            nx = 0;
            ny = top_y;
            nw = (WORD)(sw / 2);
            nh = usable_h;
        } else if (snap_mode == MC_SNAP_RIGHT) {
            nx = (WORD)(sw / 2);
            ny = top_y;
            nw = (WORD)(sw - nx);
            nh = usable_h;
        } else if (snap_mode == MC_SNAP_MAX) {
            nx = 0;
            ny = top_y;
            nw = sw;
            nh = usable_h;
        } else {
            /* Center keeping current size clamped to usable area */
            nw = (cur_w > sw) ? sw : cur_w;
            nh = (cur_h > usable_h) ? usable_h : cur_h;
            nx = (WORD)((sw - nw) / 2);
            ny = (WORD)(top_y + (usable_h - nh) / 2);
        }

        if (min_w > 0 && nw < min_w) nw = min_w;
        if (min_h > 0 && nh < min_h) nh = min_h;
        if (max_w > 0 && (UWORD)max_w != 0xFFFF && nw > max_w) nw = max_w;
        if (max_h > 0 && (UWORD)max_h != 0xFFFF && nh > max_h) nh = max_h;
        if (nx + nw > sw) nx = (WORD)(sw - nw);
        if (ny + nh > sh) ny = (WORD)(sh - nh);
        if (nx < 0) nx = 0;
        if (ny < 0) ny = 0;
    }

    if (scr != IntuitionBase->FirstScreen) {
        ScreenToFront(scr);
    }
    WindowToFront(target);
    ChangeWindowBox(target, nx, ny, nw, nh);
    ActivateWindow(target);
    return TRUE;
}

static BOOL window_exists(struct Window *target) {
    ULONG lock = LockIBase(0);
    BOOL found = window_exists_unlocked(target);
    UnlockIBase(lock);
    return found;
}

/* A console window has no IDCMP to tell: it reads the close gadget from the
   input stream, and only for the active window. */
static void close_by_input(struct Window *target) {
    struct Window *prev = IntuitionBase->ActiveWindow;
    int i;

    ActivateWindow(target);
    for (i = 0; i < 25 && IntuitionBase->ActiveWindow != target; i++) Delay(1);
    if (IntuitionBase->ActiveWindow != target) return;
    rmb_trap_send_close(target);
    if (prev && prev != target && window_exists(prev)) ActivateWindow(prev);
}

/* TRUE when a message was sent and its reply has to be collected. */
BOOL win_mgr_close_window(struct Window *target, struct MsgPort *reply_port) {
    ULONG lock;
    BOOL can_send = FALSE;
    BOOL by_input = FALSE;
    struct IntuiMessage *imsg;

    if (!target || !reply_port) return FALSE;
    imsg = (struct IntuiMessage *)AllocVec(sizeof(struct ExtIntuiMessage), MEMF_PUBLIC | MEMF_CLEAR);
    if (!imsg) return FALSE;

    lock = LockIBase(0);
    Forbid();
    if (window_exists_unlocked(target) &&
        (target->Flags & WFLG_CLOSEGADGET) &&
        target->UserPort != NULL &&
        (target->IDCMPFlags & IDCMP_CLOSEWINDOW)) {
        imsg->ExecMessage.mn_Node.ln_Type = NT_MESSAGE;
        imsg->ExecMessage.mn_ReplyPort = reply_port;
        imsg->ExecMessage.mn_Length = sizeof(struct IntuiMessage);
        imsg->Class = IDCMP_CLOSEWINDOW;
        imsg->IDCMPWindow = target;
        PutMsg(target->UserPort, &imsg->ExecMessage);
        can_send = TRUE;
    } else if (window_exists_unlocked(target) && (target->Flags & WFLG_CLOSEGADGET)) {
        by_input = TRUE;
    }
    Permit();
    UnlockIBase(lock);

    if (!can_send) {
        FreeVec(imsg);
    }
    if (by_input) close_by_input(target);
    return can_send;
}

void win_mgr_drain_replies(struct MsgPort *reply_port) {
    struct Message *msg;
    if (!reply_port) return;
    while ((msg = GetMsg(reply_port)) != NULL) {
        FreeVec(msg);
    }
}
