#include "rmb_trap.h"
#include "win_mgr.h"

#include <devices/input.h>
#include <devices/inputevent.h>
#include <exec/interrupts.h>
#include <exec/io.h>
#include <graphics/clip.h>
#include <intuition/intuitionbase.h>
#include <intuition/screens.h>
#include <proto/exec.h>
#include <proto/layers.h>

extern struct IntuitionBase *IntuitionBase;
extern struct Library *LayersBase;

static struct {
    struct Window *win; /* only compared by the input handler */
    struct Screen *scr;
    WORD x0, y0, x1, y1;
} g_zones[2 + 4 + 5];   /* the main Dock, the screen bar, extra Docks, their open groups */
#define ZONE_SUB 6
#define ZONES ((int)(sizeof(g_zones) / sizeof(g_zones[0])))

static struct Task *g_task;
static BYTE g_sigbit = -1;
static volatile BOOL g_eat_up;
static volatile BOOL g_eat_mid_up;
static volatile BOOL g_hit_middle;
static volatile BOOL g_pending;
static volatile BOOL g_lmb;
static volatile BOOL g_lmb_own;   /* pressed on one of our Docks: a click, not a drop */
static volatile ULONG g_input;   /* uses of the mouse and the keyboard */
static volatile BOOL g_wake;     /* the main task sleeps longer: wake it at the next one */
static struct Window *volatile g_hit_win;
static volatile WORD g_hit_x, g_hit_y;

/* Above the commodities handler (53) and Intuition (50). */
#define TRAP_PRIORITY 60

static struct MsgPort *g_port;
static struct IOStdReq *g_req;
static struct Interrupt g_handler;
static BOOL g_installed;

/* TRUE if this event is a right button press or release that the Dock takes. */
static BOOL takes_event(const struct InputEvent *ie) {
    struct Screen *scr;
    WORD x, y;

    BOOL middle;

    if (ie->ie_Class != IECLASS_RAWMOUSE) return FALSE;
    if (ie->ie_Code == (IECODE_RBUTTON | IECODE_UP_PREFIX)) {
        BOOL eat = g_eat_up;
        g_eat_up = FALSE;
        return eat;
    }
    if (ie->ie_Code == (IECODE_MBUTTON | IECODE_UP_PREFIX)) {
        BOOL eat = g_eat_mid_up;
        g_eat_mid_up = FALSE;
        return eat;
    }
    if (ie->ie_Code != IECODE_RBUTTON && ie->ie_Code != IECODE_MBUTTON) return FALSE;

    middle = (ie->ie_Code == IECODE_MBUTTON);
    if (middle) g_eat_mid_up = FALSE;
    else g_eat_up = FALSE;
    scr = IntuitionBase->FirstScreen;
    {
        int i;
        for (i = 0; i < ZONES; i++) {
            const __typeof__(g_zones[0]) *z = &g_zones[i];
            if (!z->win || scr != z->scr || IntuitionBase->ActiveWindow == z->win) continue;
            if (middle && (i == 1 || i >= ZONE_SUB)) continue; /* no middle action there */
            x = scr->MouseX;
            y = scr->MouseY;
            if (x < z->x0 || x >= z->x1 || y < z->y0 || y >= z->y1) continue;
            break;
        }
        if (i == ZONES) return FALSE;
        g_hit_win = g_zones[i].win;
        g_hit_x = (WORD)(x - g_zones[i].x0);
        g_hit_y = (WORD)(y - g_zones[i].y0);
    }
    g_pending = TRUE;
    g_hit_middle = middle;
    if (middle) g_eat_mid_up = TRUE;
    else g_eat_up = TRUE;
    Signal(g_task, 1UL << g_sigbit);
    return TRUE;
}

static BOOL pointer_on_zone(void) {
    struct Screen *scr = IntuitionBase->FirstScreen;
    int i;
    if (!scr) return FALSE;
    for (i = 0; i < ZONES; i++) {
        const __typeof__(g_zones[0]) *z = &g_zones[i];
        if (z->win && scr == z->scr &&
            scr->MouseX >= z->x0 && scr->MouseX < z->x1 &&
            scr->MouseY >= z->y0 && scr->MouseY < z->y1) return TRUE;
    }
    return FALSE;
}

/* Runs on the input.device task: no locks and no waiting here. */
__attribute__((used)) static void trap_scan(struct InputEvent *list) {
    for (; list != NULL; list = list->ie_NextEvent) {
        if (list->ie_Class == IECLASS_RAWMOUSE || list->ie_Class == IECLASS_RAWKEY ||
            list->ie_Class == IECLASS_POINTERPOS || list->ie_Class == IECLASS_NEWPOINTERPOS) {
            g_input++;
            if (g_wake) {
                g_wake = FALSE;
                Signal(g_task, 1UL << g_sigbit);
            }
        }
        if (list->ie_Class == IECLASS_RAWMOUSE) {
            if (list->ie_Code == IECODE_LBUTTON) {
                g_lmb_own = pointer_on_zone();
                g_lmb = TRUE;
            } else if (list->ie_Code == (IECODE_LBUTTON | IECODE_UP_PREFIX)) g_lmb = FALSE;
        }
        if (takes_event(list)) list->ie_Class = IECLASS_NULL;
    }
}

/* An input handler gets the event list in a0 and returns it in d0. */
extern void trap_entry(void);
__asm__("\t.text\n"
        "\t.even\n"
        "trap_entry:\n"
        "\tmove.l %a0,-(%sp)\n"
        "\tjsr trap_scan\n"
        "\tmove.l (%sp)+,%d0\n"
        "\trts\n");

void rmb_trap_send_close(struct Window *win) {
    static struct InputEvent ie;

    if (!g_installed) return;
    ie.ie_NextEvent = NULL;
    ie.ie_Class = IECLASS_CLOSEWINDOW;
    ie.ie_EventAddress = win;
    g_req->io_Command = IND_WRITEEVENT;
    g_req->io_Data = &ie;
    g_req->io_Length = sizeof(ie);
    DoIO((struct IORequest *)g_req);
}

BOOL rmb_trap_install(void) {
    g_sigbit = AllocSignal(-1);
    if (g_sigbit < 0) return FALSE;
    g_task = FindTask(NULL);

    g_port = CreateMsgPort();
    if (!g_port) return FALSE;
    g_req = (struct IOStdReq *)CreateIORequest(g_port, sizeof(struct IOStdReq));
    if (!g_req) return FALSE;
    if (OpenDevice((CONST_STRPTR)"input.device", 0, (struct IORequest *)g_req, 0) != 0) {
        DeleteIORequest((struct IORequest *)g_req);
        g_req = NULL;
        return FALSE;
    }

    g_handler.is_Node.ln_Type = NT_INTERRUPT;
    g_handler.is_Node.ln_Pri = TRAP_PRIORITY;
    g_handler.is_Node.ln_Name = (char *)"Amigravity";
    g_handler.is_Data = NULL;
    g_handler.is_Code = (void (*)(void))trap_entry;
    g_req->io_Command = IND_ADDHANDLER;
    g_req->io_Data = &g_handler;
    g_installed = DoIO((struct IORequest *)g_req) == 0;
    return g_installed;
}

void rmb_trap_remove(void) {
    if (g_req) {
        if (g_installed) {
            g_req->io_Command = IND_REMHANDLER;
            g_req->io_Data = &g_handler;
            DoIO((struct IORequest *)g_req);
            g_installed = FALSE;
        }
        CloseDevice((struct IORequest *)g_req);
        DeleteIORequest((struct IORequest *)g_req);
        g_req = NULL;
    }
    if (g_port) {
        DeleteMsgPort(g_port);
        g_port = NULL;
    }
    if (g_sigbit >= 0) FreeSignal(g_sigbit);
    g_sigbit = -1;
}

BOOL rmb_trap_lmb_from_outside(void) {
    return g_installed && g_lmb && !g_lmb_own;
}

BOOL rmb_trap_lmb_down(void) {
    return g_installed && g_lmb;
}

BOOL rmb_trap_input(ULONG *count) {
    *count = g_input;
    return g_installed;
}

void rmb_trap_wake_me(BOOL wake) {
    g_wake = (BOOL)(wake && g_installed);
}

ULONG rmb_trap_signal(void) {
    return g_sigbit >= 0 ? (1UL << g_sigbit) : 0;
}

/* Under the pointer the window must be on top; elsewhere it is enough that
 * nothing covers it, so a quick move onto it and a click still count. */
static BOOL visible_for_click(struct Window *win) {
    struct Screen *scr = win->WScreen;
    WORD x = scr->MouseX;
    WORD y = scr->MouseY;
    struct Layer *top;

    if (x < win->LeftEdge || x >= win->LeftEdge + win->Width ||
        y < win->TopEdge || y >= win->TopEdge + win->Height) {
        return !win_mgr_is_covered(win);
    }
    LockLayerInfo(&scr->LayerInfo);
    top = WhichLayer(&scr->LayerInfo, x, y);
    UnlockLayerInfo(&scr->LayerInfo);
    return top == win->WLayer;
}

static void watch_zone(int slot, struct Window *win) {
    BOOL armed = win && win->WScreen && visible_for_click(win);

    Forbid();
    if (armed) {
        g_zones[slot].win = win;
        g_zones[slot].scr = win->WScreen;
        g_zones[slot].x0 = win->LeftEdge;
        g_zones[slot].y0 = win->TopEdge;
        g_zones[slot].x1 = (WORD)(win->LeftEdge + win->Width);
        g_zones[slot].y1 = (WORD)(win->TopEdge + win->Height);
    } else {
        g_zones[slot].win = NULL;
    }
    Permit();
}

void rmb_trap_watch(int dock_id, struct Window *win) {
    watch_zone(dock_id ? 1 + dock_id : 0, win);
}

void rmb_trap_watch_sub(int dock_id, struct Window *win) {
    watch_zone(ZONE_SUB + dock_id, win);
}

void rmb_trap_watch_bar(struct Window *win) {
    watch_zone(1, win);
}

BOOL rmb_trap_take(struct Window *win, WORD *mx, WORD *my, BOOL *middle) {
    BOOL ok;

    Forbid();
    ok = g_pending && win && g_hit_win == win;
    if (ok) g_pending = FALSE;
    *mx = g_hit_x;
    *my = g_hit_y;
    if (middle) *middle = g_hit_middle;
    Permit();
    return ok;
}
