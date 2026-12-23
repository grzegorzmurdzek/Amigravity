/* Reboot.mcdock: ways to start the Amiga again. A click only opens a panel; there one
 * chooses, and then a countdown still gives time to change one's mind. Needs API 2.
 *
 * Built with -DDRY_RUN it writes to RAM:reboot.txt what it would have done. */
#include "mcdock.h"

#include <devices/timer.h>
#include <dos/dos.h>
#include <dos/dosextens.h>
#include <dos/dostags.h>
#include <exec/execbase.h>
#include <exec/memory.h>
#include <exec/resident.h>
#include <intuition/classes.h>
#include <intuition/intuition.h>
#include <intuition/screens.h>
#include <libraries/mui.h>
#include <proto/dos.h>
#include <proto/exec.h>
#include <proto/intuition.h>
#include <proto/muimaster.h>
#include <proto/utility.h>

extern struct ExecBase *SysBase;
struct DosLibrary *DOSBase;
struct IntuitionBase *IntuitionBase;
struct Library *UtilityBase;
struct Library *MUIMasterBase;

const char mcdock_name[] = "Reboot.mcdock";
const char mcdock_id[] = "Reboot.mcdock 1.1 (23.12.2026)\r\n";

enum { WAY_DOCK, WAY_WARM, WAY_CLEAN, WAY_QUIT, WAYS };
enum { ST_IDLE, ST_WANTED, ST_PANEL, ST_COUNT, ST_GO };

enum { SAY_NOTHING, SAY_NEXT, SAY_CANCEL, SAY_FAILED };

/* The window has a process of its own: MUI allows one application in a task, and the
 * Dock's may be busy with the settings. That process only shows things and says what was
 * pressed; the Dock's side decides, counts and restarts. */
typedef struct Reboot {
    volatile UWORD state;
    UWORD way;
    LONG left, total;           /* ms */
    LONG clock;                 /* ticks of the day at the last look */
    LONG shown;                 /* what the icon shows: 48ths left */
    struct Screen *scr;
    LONG patience;              /* looks left for the window to go before a restart */
    /* between the two; the process is there as long as `alive' */
    volatile BOOL alive, quit;
    volatile UWORD say, pick;
    struct Task *volatile task;
} Reboot;

static BOOL g_polish;
static UWORD g_ways;            /* without an emulator there is one less */

/* sin * 256, 48 steps to a turn */
static const WORD sine[48] = { 0,33,66,98,128,156,181,203,222,237,247,254,256,254,247,237,222,203,181,156,128,98,66,33,0,-33,-66,-98,-128,-156,-181,-203,-222,-237,-247,-254,-256,-254,-247,-237,-222,-203,-181,-156,-128,-98,-66,-33 };
#define SIN(i) sine[(i) % 48]
#define COS(i) sine[((i) + 12) % 48]

static const ULONG colour[WAYS] = { 0xFF3D7FBF, 0xFF4B9A52, 0xFFD08A2C, 0xFFC04848 };

/* Polish texts are in ISO-8859-2, as in the Dock's own catalog. */
static const char *const name_en[WAYS] = {
    "Restart the Dock", "Restart", "Clean restart", "Quit the emulator" };
static const char *const name_pl[WAYS] = {
    "Restart Docka", "Zwyk\263y restart", "Czysty restart", "Zamknij emulator" };
static const char *const info_en[WAYS] = {
    "Only Amigravity ends and starts again", "Like Ctrl-Amiga-Amiga: RAD: stays",
    "RAD: and all that survives a reset goes too", "Ends UAE itself" };
static const char *const info_pl[WAYS] = {
    "Ko\361czy i uruchamia ponownie tylko Amigravity", "Jak Ctrl-Amiga-Amiga, RAD: zostaje",
    "Usuwa te\277 RAD: i programy odporne na restart", "Ko\361czy prac\352 UAE" };

static const char *way_name(int w) { return g_polish ? name_pl[w] : name_en[w]; }
static const char *way_info(int w) { return g_polish ? info_pl[w] : info_en[w]; }
static const char *note(int w) {
    if (w == WAY_DOCK) return g_polish ? "Otwarte programy dzia\263aj\261 dalej." : "Open programs keep running.";
    return g_polish ? "Niezapisane dokumenty przepadn\261!" : "Unsaved documents will be lost!";
}
#define TXT_TITLE  (g_polish ? "Restart" : "Restart")
#define TXT_WAYS   (g_polish ? "Spos\363b" : "How")
#define TXT_CANCEL (g_polish ? "_Anuluj" : "C_ancel")
#define TXT_NEXT   (g_polish ? "_Dalej" : "_Continue")

static ULONG len(const char *s) { ULONG n = 0; while (s[n]) n++; return n; }

/* ---- the emulator -------------------------------------------------------- */

/* UAE answers calls to an A-line trap at the end of its boot ROM. */
typedef ULONG (*UaeCall)(ULONG func);

static UaeCall uae_call(void) {
    UBYTE *res = (UBYTE *)OpenResource((CONST_STRPTR)"uae.resource");
    ULONG rom, at;

    if (!res) return NULL;
    rom = *(ULONG *)(res + 42);
    if (!rom || (rom & 0xFFFF)) return NULL;
    at = rom + 0xFF60;
    if ((*(UWORD *)at & 0xF000) != 0xA000 || *(UWORD *)(at + 2) != 0x4E75) return NULL;
    return (UaeCall)at;
}

/* ---- library ------------------------------------------------------------- */

void mcdock_lib_exit(void) {
    if (UtilityBase) CloseLibrary(UtilityBase);
    if (IntuitionBase) CloseLibrary((struct Library *)IntuitionBase);
    if (DOSBase) CloseLibrary((struct Library *)DOSBase);
    UtilityBase = NULL; IntuitionBase = NULL; DOSBase = NULL;
}

ULONG mcdock_lib_init(void) {
    DOSBase = (struct DosLibrary *)OpenLibrary((CONST_STRPTR)"dos.library", 39);
    IntuitionBase = (struct IntuitionBase *)OpenLibrary((CONST_STRPTR)"intuition.library", 39);
    UtilityBase = OpenLibrary((CONST_STRPTR)"utility.library", 39);
    if (!DOSBase || !IntuitionBase || !UtilityBase) {
        mcdock_lib_exit();
        return 0;
    }
    g_polish = mcdock_polish();
    g_ways = uae_call() ? WAYS : WAYS - 1;
    return 1;
}

ULONG mcdock_create(void) {
    Reboot *r = AllocVec(sizeof(Reboot), MEMF_PUBLIC | MEMF_CLEAR);
    if (r) r->way = WAY_WARM;
    return (ULONG)r;
}

/* ---- pictures ------------------------------------------------------------ */

static void arc(struct McDockCanvas *c, LONG cx, LONG cy, LONG rad, int from, int to, LONG w, ULONG argb) {
    int i;
    for (i = from; i < to; i++) {
        md_line(c, cx + SIN(i) * rad / 256, cy - COS(i) * rad / 256,
                cx + SIN(i + 1) * rad / 256, cy - COS(i + 1) * rad / 256, w, argb);
    }
}

static void power_sign(struct McDockCanvas *c, ULONG argb) {
    arc(c, 128, 134, 58, 6, 42, 22, argb);
    md_line(c, 128, 64, 128, 124, 22, argb);
}

static void digits(LONG n, char *t) {
    if (n > 9) *t++ = (char)('0' + n / 10 % 10);
    *t++ = (char)('0' + n % 10);
    *t = '\0';
}

void mcdock_draw(ULONG inst, struct McDockCanvas *c) {
    Reboot *r = (Reboot *)inst;

    md_round_rect(c, 8, 10, 248, 250, 58, 0x50000000);
    if (r->state == ST_COUNT) {
        char t[3];
        md_round_rect(c, 8, 6, 248, 246, 58, colour[r->way]);
        arc(c, 128, 126, 92, 0, (int)r->shown, 16, 0xFFFFFFFF);
        digits((r->left + 999) / 1000, t);
        md_text(c, 128, 126, 96, t, 0xFFFFFFFF);
    } else {
        md_round_rect(c, 8, 6, 248, 246, 58, 0xFF8E2F33);
        md_round_rect(c, 14, 12, 242, 240, 52, 0xFFC04848);
        power_sign(c, 0xFFFFFFFF);
    }
}

/* ---- the window, in its own process --------------------------------------- */

enum { ID_NEXT = 1, ID_CANCEL, ID_WAY };

static Reboot *g_start;         /* for the process just being started */

static void set_attr(APTR o, ULONG tag, ULONG value) {
    struct TagItem t[2];
    t[0].ti_Tag = tag;      t[0].ti_Data = value;
    t[1].ti_Tag = TAG_DONE; t[1].ti_Data = 0;
    SetAttrsA(o, t);
}

static ULONG get_attr(APTR o, ULONG tag) {
    ULONG v = 0;
    GetAttr(tag, o, &v);
    return v;
}

static ULONG method(APTR o, APTR msg) {
    return CallHookPkt(&OCLASS(o)->cl_Dispatcher, o, msg);
}

static void notify(APTR o, ULONG attr, ULONG value, APTR app, ULONG id) {
    ULONG m[7];
    m[0] = MUIM_Notify; m[1] = attr; m[2] = value; m[3] = (ULONG)app;
    m[4] = 2; m[5] = MUIM_Application_ReturnID; m[6] = id;
    method(o, m);
}

static APTR button(const char *txt) {
    ULONG p[1];
    APTR b;
    p[0] = (ULONG)txt;
    b = MUI_MakeObjectA(MUIO_Button, p);
    if (b) set_attr(b, MUIA_CycleChain, 1);
    return b;
}

/* Name and seconds for the gauge. */
static void count_text(const Reboot *r, char *d) {
    const char *a = way_name(r->way), *b = g_polish ? " za " : " in ";
    while (*a) *d++ = *a++;
    while (*b) *d++ = *b++;
    digits((r->left + 999) / 1000, d);
    d += len(d);
    *d++ = ' '; *d++ = 's'; *d = '\0';
}

static BOOL mui_window(Reboot *r) {
    const char *names[WAYS + 1];
    char info[WAYS][120], text[64];
    struct TagItem t[12];
    APTR radio, how, pages, gauge, next, cancel, buttons, root, win, app;
    LONG i, k, sec = -1, bar = -1;
    BOOL counting = FALSE, ok;
    ULONG sigs = 0;

    for (i = 0; i < g_ways; i++) {
        const char *a = way_info(i), *b = note(i);
        char *d = info[i];
        names[i] = way_name(i);
        while (*a) *d++ = *a++;
        *d++ = '\n';
        while (*b) *d++ = *b++;
        *d = '\0';
    }
    names[g_ways] = NULL;

    t[0].ti_Tag = MUIA_Radio_Entries; t[0].ti_Data = (ULONG)names;
    t[1].ti_Tag = MUIA_Radio_Active;  t[1].ti_Data = r->way;
    t[2].ti_Tag = MUIA_CycleChain;    t[2].ti_Data = 1;
    t[3].ti_Tag = TAG_DONE;           t[3].ti_Data = 0;
    radio = MUI_NewObjectA(MUIC_Radio, t);

    t[0].ti_Tag = TAG_DONE;           t[0].ti_Data = 0;
    how = MUI_NewObjectA(MUIC_Rectangle, t);
    t[0].ti_Tag = MUIA_Group_Horiz;   t[0].ti_Data = TRUE;
    t[1].ti_Tag = MUIA_Frame;         t[1].ti_Data = MUIV_Frame_Group;
    t[2].ti_Tag = MUIA_FrameTitle;    t[2].ti_Data = (ULONG)TXT_WAYS;
    t[3].ti_Tag = MUIA_Background;    t[3].ti_Data = MUII_GroupBack;
    t[4].ti_Tag = MUIA_Group_Child;   t[4].ti_Data = (ULONG)radio;
    t[5].ti_Tag = MUIA_Group_Child;   t[5].ti_Data = (ULONG)how;
    t[6].ti_Tag = TAG_DONE;           t[6].ti_Data = 0;
    how = MUI_NewObjectA(MUIC_Group, t);

    /* A page for each way, so the window is wide enough for all, and one for the count. */
    t[0].ti_Tag = MUIA_Frame;         t[0].ti_Data = MUIV_Frame_Gauge;
    t[1].ti_Tag = MUIA_Gauge_Horiz;   t[1].ti_Data = TRUE;
    t[2].ti_Tag = MUIA_Gauge_Max;     t[2].ti_Data = 50;
    t[3].ti_Tag = MUIA_Gauge_InfoText; t[3].ti_Data = (ULONG)"";
    t[4].ti_Tag = TAG_DONE;           t[4].ti_Data = 0;
    gauge = MUI_NewObjectA(MUIC_Gauge, t);
    k = 0;
    {
        struct TagItem p[WAYS + 4], x[5];
        p[k].ti_Tag = MUIA_Group_PageMode;   p[k++].ti_Data = TRUE;
        p[k].ti_Tag = MUIA_Group_ActivePage; p[k++].ti_Data = r->way;
        for (i = 0; i < g_ways; i++) {
            x[0].ti_Tag = MUIA_Text_Contents; x[0].ti_Data = (ULONG)info[i];
            x[1].ti_Tag = MUIA_Frame;         x[1].ti_Data = MUIV_Frame_Text;
            x[2].ti_Tag = MUIA_Background;    x[2].ti_Data = MUII_TextBack;
            x[3].ti_Tag = MUIA_Text_SetMax;   x[3].ti_Data = FALSE;
            x[4].ti_Tag = TAG_DONE;           x[4].ti_Data = 0;
            p[k].ti_Tag = MUIA_Group_Child;
            p[k++].ti_Data = (ULONG)MUI_NewObjectA(MUIC_Text, x);
        }
        p[k].ti_Tag = MUIA_Group_Child; p[k++].ti_Data = (ULONG)gauge;
        p[k].ti_Tag = TAG_DONE;         p[k].ti_Data = 0;
        pages = MUI_NewObjectA(MUIC_Group, p);
    }

    next = button(TXT_NEXT);
    cancel = button(TXT_CANCEL);
    t[0].ti_Tag = MUIA_Group_Horiz;    t[0].ti_Data = TRUE;
    t[1].ti_Tag = MUIA_Group_SameSize; t[1].ti_Data = TRUE;
    t[2].ti_Tag = MUIA_Group_Child;    t[2].ti_Data = (ULONG)next;
    t[3].ti_Tag = MUIA_Group_Child;    t[3].ti_Data = (ULONG)cancel;
    t[4].ti_Tag = TAG_DONE;            t[4].ti_Data = 0;
    buttons = MUI_NewObjectA(MUIC_Group, t);

    t[0].ti_Tag = MUIA_Group_Child;    t[0].ti_Data = (ULONG)how;
    t[1].ti_Tag = MUIA_Group_Child;    t[1].ti_Data = (ULONG)pages;
    t[2].ti_Tag = MUIA_Group_Child;    t[2].ti_Data = (ULONG)buttons;
    t[3].ti_Tag = TAG_DONE;            t[3].ti_Data = 0;
    root = MUI_NewObjectA(MUIC_Group, t);

    t[0].ti_Tag = MUIA_Window_Title;      t[0].ti_Data = (ULONG)TXT_TITLE;
    t[1].ti_Tag = MUIA_Window_ID;         t[1].ti_Data = 0x4D435242UL;
    t[2].ti_Tag = MUIA_Window_Screen;     t[2].ti_Data = (ULONG)r->scr;
    t[3].ti_Tag = MUIA_Window_RootObject; t[3].ti_Data = (ULONG)root;
    t[4].ti_Tag = TAG_DONE;               t[4].ti_Data = 0;
    win = MUI_NewObjectA(MUIC_Window, t);

    /* The same base as the settings: what the user set in MUI for them holds here too. */
    t[0].ti_Tag = MUIA_Application_Title;  t[0].ti_Data = (ULONG)"Amigravity Restart";
    t[1].ti_Tag = MUIA_Application_Base;   t[1].ti_Data = (ULONG)"AMIGRAVITY";
    t[2].ti_Tag = MUIA_Application_UseCommodities; t[2].ti_Data = FALSE;
    t[3].ti_Tag = MUIA_Application_Window; t[3].ti_Data = (ULONG)win;
    t[4].ti_Tag = TAG_DONE;                t[4].ti_Data = 0;
    app = MUI_NewObjectA(MUIC_Application, t);
    if (!app) return FALSE;      /* MUI has disposed of the rest */

    notify(win, MUIA_Window_CloseRequest, TRUE, app, ID_CANCEL);
    notify(cancel, MUIA_Pressed, FALSE, app, ID_CANCEL);
    notify(next, MUIA_Pressed, FALSE, app, ID_NEXT);
    notify(radio, MUIA_Radio_Active, MUIV_EveryTime, app, ID_WAY);
    set_attr(win, MUIA_Window_DefaultObject, (ULONG)next);
    set_attr(win, MUIA_Window_ActiveObject, (ULONG)radio);
    set_attr(win, MUIA_Window_Open, TRUE);
    ok = (BOOL)(get_attr(win, MUIA_Window_Open) != 0);

    while (ok && !r->quit) {
        struct MUIP_Application_NewInput ni;
        LONG id;

        ni.MethodID = MUIM_Application_NewInput;
        ni.signal = (LONGBITS *)&sigs;
        id = (LONG)method(app, &ni);
        if (id == ID_CANCEL || id == MUIV_Application_ReturnID_Quit) {
            r->say = SAY_CANCEL;
            break;
        }
        if (id == ID_WAY && !counting) {
            i = (LONG)get_attr(radio, MUIA_Radio_Active);
            if (i >= 0 && i < g_ways) {
                r->pick = (UWORD)i;
                set_attr(pages, MUIA_Group_ActivePage, i);
            }
        }
        if (id == ID_NEXT && !counting) r->say = SAY_NEXT;

        if (r->state == ST_COUNT) {
            LONG left = r->left, now = 50 - left * 50 / r->total;
            if ((left + 999) / 1000 != sec) {
                sec = (left + 999) / 1000;
                count_text(r, text);
                set_attr(gauge, MUIA_Gauge_InfoText, (ULONG)text);
            }
            if (now != bar) { bar = now; set_attr(gauge, MUIA_Gauge_Current, now); }
            if (!counting) {
                counting = TRUE;
                set_attr(radio, MUIA_Disabled, TRUE);
                set_attr(next, MUIA_Disabled, TRUE);
                set_attr(pages, MUIA_Group_ActivePage, g_ways);
            }
        }
        if (sigs && !id) sigs = Wait(sigs | SIGBREAKF_CTRL_C | SIGBREAKF_CTRL_F);
    }
    set_attr(win, MUIA_Window_Open, FALSE);
    MUI_DisposeObject(app);
    return ok;
}

/* Without MUI: the system's own requester; the count is then seen in the icon only. */
static void plain_window(Reboot *r) {
    struct EasyStruct es;
    char gads[120], *d = gads;
    struct Window *w;
    LONG i, got = -2;

    for (i = 0; i <= g_ways; i++) {
        const char *a = i < g_ways ? way_name(i) : (g_polish ? "Anuluj" : "Cancel");
        while (*a) *d++ = *a++;
        *d++ = '|';
    }
    d[-1] = '\0';
    es.es_StructSize = sizeof(es);
    es.es_Flags = 0;
    es.es_Title = (UBYTE *)TXT_TITLE;
    es.es_TextFormat = (UBYTE *)(g_polish ? "Jak uruchomi\346 ponownie?\nNiezapisane dokumenty mog\261 przepa\266\346!"
                                          : "How to start again?\nUnsaved documents may be lost!");
    es.es_GadgetFormat = (UBYTE *)gads;
    w = BuildEasyRequestArgs(NULL, &es, 0, NULL);
    if (!w || w == (struct Window *)1) { r->say = SAY_FAILED; return; }
    while (got == -2 && !r->quit) {
        Wait((1UL << w->UserPort->mp_SigBit) | SIGBREAKF_CTRL_C);
        got = SysReqHandler(w, NULL, FALSE);
    }
    FreeSysRequest(w);
    if (got > 0 && !r->quit) {
        r->pick = (UWORD)(got - 1);
        r->say = SAY_NEXT;
        while (!r->quit) Wait(SIGBREAKF_CTRL_C | SIGBREAKF_CTRL_F);
    } else r->say = SAY_CANCEL;
}

static void window_process(void) {
    Reboot *r = g_start;
    struct Library *mui;

    r->task = FindTask(NULL);
    g_start = NULL;
    mui = OpenLibrary((CONST_STRPTR)"muimaster.library", 19);
    if (mui) {
        MUIMasterBase = mui;     /* the same for all, so it may stay after the end */
        if (!mui_window(r)) r->say = SAY_FAILED;
        CloseLibrary(mui);
    } else plain_window(r);
    Forbid();                    /* until this code is left: then it may be unloaded */
    r->task = NULL;
    r->alive = FALSE;
}

/* ---- the Dock's side of it ------------------------------------------------ */

static BOOL open_window(Reboot *r) {
    struct TagItem t[5];

    if (g_start) return FALSE;
    r->say = SAY_NOTHING;
    r->pick = r->way;
    r->quit = FALSE;
    r->alive = TRUE;
    g_start = r;
    t[0].ti_Tag = NP_Entry;     t[0].ti_Data = (ULONG)window_process;
    t[1].ti_Tag = NP_Name;      t[1].ti_Data = (ULONG)MCDOCK_PROCESS_NAME;
    t[2].ti_Tag = NP_StackSize; t[2].ti_Data = 32768;
    t[3].ti_Tag = NP_Priority;  t[3].ti_Data = 0;
    t[4].ti_Tag = TAG_DONE;     t[4].ti_Data = 0;
    if (!CreateNewProc(t)) {
        g_start = NULL;
        r->alive = FALSE;
        return FALSE;
    }
    return TRUE;
}

static void wake_window(Reboot *r, ULONG sig) {
    Forbid();
    if (r->alive && r->task) Signal(r->task, sig);
    Permit();
}

static void close_window(Reboot *r) {
    r->quit = TRUE;
    wake_window(r, SIGBREAKF_CTRL_C);
}

/* ---- doing it ------------------------------------------------------------ */

/* Asks every file system with a disk to write out what it holds. Not for ever: one
 * that hangs must not stop the reset, which may be the very reason for it. */
static LONG flush_disks(void) {
    enum { MOST = 24 };
    struct MsgPort *to[MOST];
    struct StandardPacket *sp;
    struct MsgPort *reply;
    struct DosList *dl = NULL;
    LONG n = 0, back = 0, i, k;

    for (i = 0; i < 20 && !dl; i++) {
        dl = AttemptLockDosList(LDF_VOLUMES | LDF_READ);
        if ((ULONG)dl <= 1) { dl = NULL; Delay(2); }
    }
    if (!dl) return 0;
    while (n < MOST && (dl = NextDosEntry(dl, LDF_VOLUMES)) != NULL) {
        if (!dl->dol_Task) continue;
        for (k = 0; k < n && to[k] != dl->dol_Task; k++) { }
        if (k == n) to[n++] = dl->dol_Task;
    }
    UnLockDosList(LDF_VOLUMES | LDF_READ);
    if (!n) return 0;
    /* never freed when some answer is missing: the machine starts again anyway */
    reply = AllocVec(sizeof(*reply) + n * sizeof(*sp), MEMF_PUBLIC | MEMF_CLEAR);
    if (!reply) return 0;
    reply->mp_Node.ln_Type = NT_MSGPORT;
    reply->mp_Flags = PA_IGNORE;
    reply->mp_MsgList.lh_Head = (struct Node *)&reply->mp_MsgList.lh_Tail;
    reply->mp_MsgList.lh_TailPred = (struct Node *)&reply->mp_MsgList.lh_Head;
    sp = (struct StandardPacket *)(reply + 1);
    for (i = 0; i < n; i++) {
        sp[i].sp_Msg.mn_Node.ln_Name = (char *)&sp[i].sp_Pkt;
        sp[i].sp_Pkt.dp_Link = &sp[i].sp_Msg;
        sp[i].sp_Pkt.dp_Type = ACTION_FLUSH;
        SendPkt(&sp[i].sp_Pkt, to[i], reply);
    }
    for (i = 0; i < 40 && back < n; i++) {
        Delay(5);
        while (GetMsg(reply)) back++;
    }
    if (back == n) FreeVec(reply);
    Delay(25);                   /* the drive itself */
    return back;
}

/* The Dock ends as on Ctrl-C; a Shell of its own starts it again a little later. */
static BOOL restart_dock(void) {
    static char cmd[300];
    struct TagItem t[4];
    BPTR in, out;
    LONG n;
    const char *a = "Wait 3\n\"";

    memcpy(cmd, a, len(a));
    if (!NameFromLock(GetProgramDir(), (STRPTR)cmd + len(a), 240)) return FALSE;
    if (!AddPart((STRPTR)cmd + len(a), (CONST_STRPTR)"Amigravity", 250)) return FALSE;
    n = len(cmd);
    cmd[n++] = '"'; cmd[n++] = '\n'; cmd[n] = '\0';
#ifdef DRY_RUN
    return TRUE;
#endif
    in = Open((CONST_STRPTR)"NIL:", MODE_OLDFILE);
    out = Open((CONST_STRPTR)"NIL:", MODE_NEWFILE);
    t[0].ti_Tag = SYS_Input;  t[0].ti_Data = (ULONG)in;
    t[1].ti_Tag = SYS_Output; t[1].ti_Data = (ULONG)out;
    t[2].ti_Tag = SYS_Asynch; t[2].ti_Data = TRUE;
    t[3].ti_Tag = TAG_DONE;   t[3].ti_Data = 0;
    if (!in || !out || SystemTagList((CONST_STRPTR)cmd, t) == -1) {
        if (in) Close(in);
        if (out) Close(out);
        return FALSE;
    }
    Signal(FindTask(NULL), SIGBREAKF_CTRL_C);
    return TRUE;
}

/* UAE does not get to its end while a program waits inside its bsdsocket.library: such
 * a wait ends on Ctrl-C. Only those that wait for Ctrl-C get it. */
static void break_waiting(void) {
    struct Task *me = FindTask(NULL), *t, *to[64];
    LONG n = 0, i;

    Disable();
    for (t = (struct Task *)SysBase->TaskWait.lh_Head; t->tc_Node.ln_Succ && n < 64;
         t = (struct Task *)t->tc_Node.ln_Succ) {
        if (t != me && t->tc_Node.ln_Type == NT_PROCESS && (t->tc_SigWait & SIGBREAKF_CTRL_C)) to[n++] = t;
    }
    for (i = 0; i < n; i++) Signal(to[i], SIGBREAKF_CTRL_C);
    Enable();
    if (n) Delay(50);
}

static void go(int way) {
    LONG flushed;

    if (way == WAY_DOCK) {
#ifdef DRY_RUN
        BPTR h = Open((CONST_STRPTR)"RAM:reboot.txt", MODE_NEWFILE);
        LONG a[1]; a[0] = restart_dock();
        VFPrintf(h, (CONST_STRPTR)"dock %ld\n", a); Close(h);
#else
        restart_dock();
#endif
        return;
    }
    flushed = flush_disks();
#ifdef DRY_RUN
    {
        BPTR h = Open((CONST_STRPTR)"RAM:reboot.txt", MODE_NEWFILE);
        LONG a[3]; a[0] = way; a[1] = flushed; a[2] = uae_call() ? (LONG)uae_call()(0) : 0;
        VFPrintf(h, (CONST_STRPTR)"way %ld, disks %ld, uae %08lx\n", a); Close(h);
    }
    return;
#endif
    (void)flushed;
    if (way == WAY_QUIT) {
        UaeCall uae = uae_call();
        if (uae) {
            break_waiting();
            flush_disks();       /* what they still wrote on their way out */
            uae(13);             /* ExitEmu */
        }
        return;
    }
    CacheClearU();
    if (way == WAY_CLEAN) {
        Disable();
        SysBase->ColdCapture = SysBase->CoolCapture = SysBase->WarmCapture = NULL;
        SysBase->KickMemPtr = NULL;
        SysBase->KickTagPtr = NULL;
        SysBase->KickCheckSum = NULL;
        SysBase->ChkBase = 0;    /* exec finds its base spoiled and builds all anew */
        CacheClearU();
    }
    ColdReboot();
}

/* ---- events -------------------------------------------------------------- */

static LONG ticks(void) {
    struct DateStamp ds;
    DateStamp(&ds);
    return ds.ds_Minute * 60 * TICKS_PER_SECOND + ds.ds_Tick;
}

static void start_count(Reboot *r) {
    r->clock = ticks();
    r->total = r->left = (r->way == WAY_DOCK) ? 3000 : 5000;
    r->shown = 48;
    r->state = ST_COUNT;        /* last: the window looks at it */
}

ULONG mcdock_live(ULONG inst, struct McDockFrame *f) {
    Reboot *r = (Reboot *)inst;
    ULONG redraw = 0;
    UWORD say;

    if (r->state == ST_GO) {     /* once the window has gone from the screen */
        if (r->alive && r->patience-- > 0) {
            close_window(r);
            return 40;
        }
        r->state = ST_IDLE;
        go(r->way);
        return MCDOCK_LIVE_REDRAW;
    }
    if (r->state == ST_IDLE) return 0;
    if (r->state == ST_WANTED) {
        if (!f->screen) return 200;
        if (r->alive) return 40; /* the one before is still closing */
        r->scr = f->screen;
        if (!open_window(r)) {
            r->state = ST_IDLE;
            DisplayBeep(f->screen);
            return 0;
        }
        r->state = ST_PANEL;
        return 40;
    }

    say = r->say;
    if (say == SAY_CANCEL || say == SAY_FAILED || !r->alive) {
        if (say == SAY_FAILED && f->screen) DisplayBeep(f->screen);
        r->state = ST_IDLE;
        return MCDOCK_LIVE_REDRAW;
    }
    if (r->state == ST_PANEL) {
        r->way = r->pick;
        if (say != SAY_NEXT) return 40;
        start_count(r);
        redraw = MCDOCK_LIVE_REDRAW;
    } else {
        LONG shown, now = ticks(), gone = (now - r->clock) * (1000 / TICKS_PER_SECOND);
        /* Not more than this at once: while the Dock stands still, so does the count,
         * and the last second is always there to be seen. */
        r->left -= (gone >= 0 && gone < 300) ? gone : 300;
        r->clock = now;
        if (r->left <= 0) {
            r->left = 0;
            r->state = ST_GO;
            r->patience = 75;
            close_window(r);
            return MCDOCK_LIVE_REDRAW | 200;
        }
        shown = (r->left * 48 + r->total - 1) / r->total;
        if (shown != r->shown) {
            r->shown = shown;
            redraw = MCDOCK_LIVE_REDRAW;
        }
    }
    wake_window(r, SIGBREAKF_CTRL_F);
    return redraw | 40;
}

void mcdock_dispose(ULONG inst) {
    Reboot *r = (Reboot *)inst;
    while (r->alive) {           /* its code is in here */
        close_window(r);
        Delay(2);
    }
    FreeVec(r);
}

ULONG mcdock_tick(ULONG inst) {
    return 0;
}

/* The first click opens the panel; one more takes everything back. */
ULONG mcdock_click(ULONG inst) {
    Reboot *r = (Reboot *)inst;
    if (r->state == ST_IDLE) {
        r->state = ST_WANTED;
        return MCDOCK_CLICK_NONE;
    }
    close_window(r);
    r->state = ST_IDLE;
    return MCDOCK_CLICK_REDRAW;
}

void mcdock_menu(ULONG inst, struct McDockMenu *m) {
}

void mcdock_pick(ULONG inst, ULONG entry) {
}

void mcdock_text(ULONG inst, char *buf, ULONG size) {
    Reboot *r = (Reboot *)inst;
    const char *s = r->state == ST_COUNT ? (g_polish ? "Kliknij, aby anulowa\346" : "Click to cancel")
                                         : (g_polish ? "Restart: wyb\363r sposobu" : "Restart: choose how");
    while (size > 1 && *s) { *buf++ = *s++; size--; }
    *buf = '\0';
}
