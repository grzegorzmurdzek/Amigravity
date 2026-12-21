#include "app_ctl.h"
#include "amiga_rt.h"
#include "win_mgr.h"

#include <exec/execbase.h>
#include <exec/memory.h>
#include <intuition/intuitionbase.h>
#include <intuition/screens.h>
#include <rexx/storage.h>
#include <proto/dos.h>
#include <proto/exec.h>
#include <proto/intuition.h>

extern struct ExecBase *SysBase;
extern struct IntuitionBase *IntuitionBase;
extern struct DosLibrary *DOSBase;

#define MAX_HIDDEN 8

static struct Library *RexxBase;
static struct MsgPort *g_rexx_port;
static struct MsgPort *g_close_port;
static int g_rexx_pending;
static int g_close_pending;

static struct {
    char key[160];
    char port[APP_PORT_LEN];
} g_hidden[MAX_HIDDEN];
static int g_hidden_next;

/* ---- rexxsyslib.library (no inline headers in this toolchain) --------- */

static ULONG rexx_call(LONG lvo, ULONG arg_a0, ULONG arg_a1, ULONG arg_d0) {
    register ULONG d0 __asm__("d0") = arg_d0;
    register ULONG a0 __asm__("a0") = arg_a0;
    register ULONG a1 __asm__("a1") = arg_a1;
    register UBYTE *a2 __asm__("a2") = (UBYTE *)RexxBase - lvo;
    __asm__ volatile ("move.l %%a6,-(%%sp)\n\t"
                      "move.l %[base],%%a6\n\t"
                      "jsr (%%a2)\n\t"
                      "move.l (%%sp)+,%%a6"
                      : "+d" (d0), "+a" (a0), "+a" (a1)
                      : "a" (a2), [base] "r" (RexxBase)
                      : "d1", "cc", "memory");
    return d0;
}

#define CreateArgstring_(s, n)  ((STRPTR)rexx_call(126, (ULONG)(s), 0, (n)))
#define DeleteArgstring_(s)     rexx_call(132, (ULONG)(s), 0, 0)
#define CreateRexxMsg_(port)    ((struct RexxMsg *)rexx_call(144, (ULONG)(port), 0, 0))
#define DeleteRexxMsg_(m)       rexx_call(150, (ULONG)(m), 0, 0)

/* ---- messages --------------------------------------------------------- */

static void free_rexx_msg(struct RexxMsg *m) {
    if ((m->rm_Action & RXFF_RESULT) && m->rm_Result1 == 0 && m->rm_Result2) {
        DeleteArgstring_(m->rm_Result2);
    }
    DeleteArgstring_(m->rm_Args[0]);
    DeleteRexxMsg_(m);
}

static struct RexxMsg *send_rexx(const char *port, const char *command, ULONG flags) {
    struct RexxMsg *m;
    struct MsgPort *dest;
    BOOL sent = FALSE;

    if (!RexxBase || !g_rexx_port || !port || !port[0]) return NULL;
    m = CreateRexxMsg_(g_rexx_port);
    if (!m) return NULL;
    m->rm_Action = RXCOMM | flags;
    m->rm_Args[0] = CreateArgstring_(command, rt_strlen(command));
    if (!m->rm_Args[0]) {
        DeleteRexxMsg_(m);
        return NULL;
    }
    Forbid();
    dest = FindPort((CONST_STRPTR)port);
    if (dest) {
        PutMsg(dest, &m->rm_Node);
        sent = TRUE;
    }
    Permit();
    if (!sent) {
        free_rexx_msg(m);
        return NULL;
    }
    g_rexx_pending++;
    return m;
}

void app_ctl_poll(void) {
    struct Message *msg;
    if (g_rexx_port) {
        while ((msg = GetMsg(g_rexx_port)) != NULL) {
            free_rexx_msg((struct RexxMsg *)msg);
            g_rexx_pending--;
        }
    }
    if (g_close_port) {
        while ((msg = GetMsg(g_close_port)) != NULL) {
            FreeVec(msg);
            g_close_pending--;
        }
    }
}

void app_ctl_init(void) {
    RexxBase = OpenLibrary((CONST_STRPTR)"rexxsyslib.library", 36);
    g_rexx_port = CreateMsgPort();
    g_close_port = CreateMsgPort();
}

/* A port with replies still on the way must stay in memory. */
static void release_port(struct MsgPort **port, int pending) {
    if (!*port) return;
    if (pending > 0) (*port)->mp_Flags = PA_IGNORE;
    else DeleteMsgPort(*port);
    *port = NULL;
}

void app_ctl_shutdown(void) {
    int i;
    for (i = 0; i < 25; i++) {
        app_ctl_poll();
        if (g_rexx_pending <= 0 && g_close_pending <= 0) break;
        Delay(2);
    }
    release_port(&g_rexx_port, g_rexx_pending);
    release_port(&g_close_port, g_close_pending);
    if (RexxBase && g_rexx_pending <= 0) CloseLibrary(RexxBase);
    RexxBase = NULL;
}

/* ---- windows ---------------------------------------------------------- */

/* Task serving the window's messages; NULL if the window is gone. */
static struct Task *window_task(struct Window *win, BOOL *close_gadget) {
    struct Screen *s;
    struct Window *w;
    struct Task *task = NULL;
    ULONG lock = LockIBase(0);

    if (close_gadget) *close_gadget = FALSE;
    for (s = IntuitionBase->FirstScreen; s != NULL; s = s->NextScreen) {
        for (w = s->FirstWindow; w != NULL; w = w->NextWindow) {
            if (w != win) continue;
            if (close_gadget) *close_gadget = (w->Flags & WFLG_CLOSEGADGET) != 0;
            if (w->UserPort && (w->UserPort->mp_Flags & PF_ACTION) == PA_SIGNAL) {
                task = (struct Task *)w->UserPort->mp_SigTask;
            }
        }
    }
    UnlockIBase(lock);
    return task;
}

BOOL app_ctl_is_workbench(struct Window *win) {
    struct Task *t = window_task(win, NULL);
    return t && t->tc_Node.ln_Name && rt_stricmp(t->tc_Node.ln_Name, "Workbench") == 0;
}

BOOL app_ctl_has_close_gadget(struct Window *win) {
    BOOL has;
    window_task(win, &has);
    return has;
}

/* ARexx host ports are upper case by convention. */
static BOOL looks_like_rexx_port(const char *name) {
    ULONG i;
    for (i = 0; name[i]; i++) {
        if ((name[i] >= 'a' && name[i] <= 'z') || name[i] == ' ' || i >= APP_PORT_LEN - 1) {
            return FALSE;
        }
    }
    return i > 1 && rt_strcmp(name, "REXX") != 0 && rt_strcmp(name, "AREXX") != 0 &&
           rt_strcmp(name, "WORKBENCH") != 0;
}

/* TRUE if the port answers MUI's "info base" within about half a second. */
static BOOL answers_like_mui(const char *port) {
    struct RexxMsg *sent = send_rexx(port, "info base", RXFF_RESULT);
    int i;
    if (!sent) return FALSE;
    for (i = 0; i < 13; i++) {
        struct Message *msg;
        while ((msg = GetMsg(g_rexx_port)) != NULL) {
            struct RexxMsg *m = (struct RexxMsg *)msg;
            BOOL mine = (m == sent);
            BOOL ok = (m->rm_Result1 == 0 && m->rm_Result2 != 0);
            free_rexx_msg(m);
            g_rexx_pending--;
            if (mine) return ok;
        }
        Delay(2);
    }
    return FALSE; /* a late reply is collected by app_ctl_poll() */
}

BOOL app_ctl_find_mui(struct Window *win, char *port, ULONG len) {
    char names[3][APP_PORT_LEN];
    struct Task *task = window_task(win, NULL);
    struct Node *n;
    int count = 0, i;

    port[0] = '\0';
    /* Never ask ourselves: the reply would need this very task. */
    if (!task || task == FindTask(NULL)) return FALSE;

    Forbid();
    for (n = SysBase->PortList.lh_Head; n->ln_Succ && count < 3; n = n->ln_Succ) {
        struct MsgPort *p = (struct MsgPort *)n;
        if (p->mp_SigTask != task || !n->ln_Name || !looks_like_rexx_port(n->ln_Name)) continue;
        rt_strncpy(names[count++], n->ln_Name, APP_PORT_LEN);
    }
    Permit();

    for (i = 0; i < count; i++) {
        if (answers_like_mui(names[i])) {
            rt_strncpy(port, names[i], len);
            return TRUE;
        }
    }
    return FALSE;
}

BOOL app_ctl_command(const char *port, const char *command) {
    return send_rexx(port, command, 0) != NULL;
}

void app_ctl_close_windows(struct Window *const *wins, int count) {
    int i;
    if (!g_close_port) return;
    for (i = 0; i < count; i++) {
        if (win_mgr_close_window(wins[i], g_close_port)) g_close_pending++;
    }
}

/* ---- hidden applications ---------------------------------------------- */

void app_ctl_remember_hidden(const char *key, const char *port) {
    int i;
    if (!key || !key[0]) return;
    for (i = 0; i < MAX_HIDDEN; i++) {
        if (rt_stricmp(g_hidden[i].key, key) == 0) break;
    }
    if (i == MAX_HIDDEN) {
        i = g_hidden_next;
        g_hidden_next = (g_hidden_next + 1) % MAX_HIDDEN;
    }
    rt_strncpy(g_hidden[i].key, key, sizeof(g_hidden[i].key));
    rt_strncpy(g_hidden[i].port, port, sizeof(g_hidden[i].port));
}

const char *app_ctl_hidden_port(const char *key) {
    int i;
    if (!key || !key[0]) return NULL;
    for (i = 0; i < MAX_HIDDEN; i++) {
        BOOL alive;
        if (!g_hidden[i].port[0] || rt_stricmp(g_hidden[i].key, key) != 0) continue;
        Forbid();
        alive = FindPort((CONST_STRPTR)g_hidden[i].port) != NULL;
        Permit();
        return alive ? g_hidden[i].port : NULL;
    }
    return NULL;
}
