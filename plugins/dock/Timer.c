/* Timer.mcdock: counts minutes down in the icon, then rings and says so. A click starts
 * the time used last, another one stops it. At the end it can start something too: a
 * program, a file or a command. Or it counts up, as a stopwatch. Needs API 3. */
#include "mcdock_call.h"
#include "mcdock_proc.h"
#include "mcdock_type.h"

#include <devices/audio.h>
#include <devices/timer.h>
#include <exec/memory.h>
#include <libraries/asl.h>
#include <libraries/mui.h>
#include <proto/asl.h>
#include <proto/dos.h>
#include <proto/exec.h>
#include <proto/intuition.h>
#include <proto/muimaster.h>

struct Device *TimerBase;
struct Library *AslBase;
#define ReadEClock(ev) lib_call(TimerBase, -60, (ULONG)(ev), 0, 0, 0, 0)

const char mcdock_name[] = "Timer.mcdock";
const char mcdock_id[] = "Timer.mcdock 1.0 (24.12.2026)\r\n";

#define VAR_NAME "Amigravity.timer"
#define RUN_VAR "Amigravity.timer.run"
#define RUN_MAX 160
#define PRESETS 7
static const UWORD preset[PRESETS] = { 1, 3, 5, 10, 15, 30, 60 };

/* sin * 256, 48 steps to a turn */
static const WORD sine[48] = { 0,33,66,98,128,156,181,203,222,237,247,254,256,254,247,237,222,203,181,156,128,98,66,33,0,-33,-66,-98,-128,-156,-181,-203,-222,-237,-247,-254,-256,-254,-247,-237,-222,-203,-181,-156,-128,-98,-66,-33 };

#define WATCH_MAX 599900L        /* 99:59, no more fits in the icon */

enum { JOB_RING, JOB_ASK, JOB_RUN };

typedef struct Timer {
    McProc proc;
    UWORD job;
    volatile LONG asked;         /* minutes chosen in the window */
    UWORD minutes;
    BOOL on;
    LONG left, total;            /* 1/100 s */
    ULONG last;                  /* of the E clock */
    LONG drawn;
    BOOL watch;                  /* the stopwatch */
    LONG passed;                 /* its time in 1/100 s, at most WATCH_MAX */
    BOOL open;                   /* the Dock is to start g_run */
} Timer;

static BOOL g_polish;
static char g_run[RUN_MAX];      /* what the end starts, the same for all */
static struct FileRequester *volatile g_asl;
static struct timerequest g_req;
static ULONG g_ticks;            /* of the E clock in 1/100 s */

ULONG mcdock_lib_init(void) {
    struct EClockVal ev;
    if (!mp_libs_open()) return 0;
    if (OpenDevice((CONST_STRPTR)TIMERNAME, UNIT_ECLOCK, &g_req.tr_node, 0) != 0) {
        mp_libs_close();
        return 0;
    }
    TimerBase = g_req.tr_node.io_Device;
    g_ticks = ReadEClock(&ev) / 100;
    g_polish = mcdock_polish();
    mp_load(RUN_VAR, g_run, sizeof(g_run));
    return 1;
}

void mcdock_lib_exit(void) {
    if (TimerBase) CloseDevice(&g_req.tr_node);
    TimerBase = NULL;
    mp_libs_close();
}

static ULONG now(void) {
    struct EClockVal ev;
    ReadEClock(&ev);
    return ev.ev_lo;
}

ULONG mcdock_create(void) {
    Timer *t = AllocVec(sizeof(Timer), MEMF_PUBLIC | MEMF_CLEAR);
    char v[8];
    LONG n = 0, i;
    if (!t) return 0;
    if (mp_load(VAR_NAME, v, sizeof(v))) for (i = 0; v[i] >= '0' && v[i] <= '9'; i++) n = n * 10 + v[i] - '0';
    t->minutes = (UWORD)(n >= 1 && n <= 180 ? n : 5);
    if (n) t->watch = (BOOL)(v[i] == 's');
    return (ULONG)t;
}

void mcdock_dispose(ULONG inst) {
    Timer *t = (Timer *)inst;
    if (t->proc.alive) {
        Forbid();                /* before 45 the user has to close the requester */
        t->proc.quit = TRUE;
        if (t->job == JOB_RUN && g_asl && AslBase->lib_Version >= 45) AbortAslRequest(g_asl);
        mp_signal(&t->proc, SIGBREAKF_CTRL_C);
        Permit();
        while (t->proc.alive) Delay(2);
    }
    FreeVec(t);
}

/* ---- in the process ------------------------------------------------------ */

/* Three times two short notes, on any channel that is free. */
static void ring(McProc *p) {
    static const UBYTE channels[4] = { 1, 2, 4, 8 };
    struct MsgPort *port = CreateMsgPort();
    struct IOAudio *io = port ? (struct IOAudio *)CreateIORequest(port, sizeof(struct IOAudio)) : NULL;
    BYTE *wave = AllocVec(32, MEMF_CHIP | MEMF_PUBLIC);
    BOOL open = FALSE;
    int i, n;

    if (io && wave) {
        for (i = 0; i < 32; i++) wave[i] = (BYTE)(sine[(i * 3 / 2) % 48] * 100 / 256);
        io->ioa_Request.io_Message.mn_Node.ln_Pri = 60;
        io->ioa_Data = (UBYTE *)channels;
        io->ioa_Length = sizeof(channels);
        open = (BOOL)(OpenDevice((CONST_STRPTR)AUDIONAME, 0, (struct IORequest *)io, 0) == 0);
    }
    for (i = 0; open && i < 6 && !p->quit; i++) {
        io->ioa_Request.io_Command = CMD_WRITE;
        io->ioa_Request.io_Flags = ADIOF_PERVOL;
        io->ioa_Data = (UBYTE *)wave;
        io->ioa_Length = 32;
        io->ioa_Period = (UWORD)((i & 1) ? 84 * 2 : 106 * 2);     /* for 32 bytes a wave */
        io->ioa_Volume = 48;
        io->ioa_Cycles = 90;

        {
            register struct IOAudio *a1 __asm__("a1") = io;
            register struct Device *dev __asm__("a0") = io->ioa_Request.io_Device;
            __asm__ volatile ("move.l %%a6,-(%%sp)\n\tmove.l %%a0,%%a6\n\tjsr -30(%%a6)\n\tmove.l (%%sp)+,%%a6"
                              : "+a" (a1), "+a" (dev) : : "d0", "d1", "cc", "memory");
        }
        for (n = 0; n < 25 && !CheckIO((struct IORequest *)io); n++) Delay(2);
        if (n == 25) {           /* the sound does not go: at least the message comes */
            AbortIO((struct IORequest *)io);
            i = 6;
        }
        WaitIO((struct IORequest *)io);
        Delay((i & 1) ? 12 : 2);
    }
    if (open) CloseDevice((struct IORequest *)io);
    else DisplayBeep(NULL);
    if (wave) FreeVec(wave);
    if (io) DeleteIORequest((struct IORequest *)io);
    if (port) DeleteMsgPort(port);
}

static void minutes_text(char *to, LONG n, ULONG size) {
    mp_add_num(to, n, size);
    mp_add(to, " min", size);
}

/* A file chosen into line; win: of the window that asks, or NULL. */
static BOOL pick_file(McProc *p, struct Window *win, char *line) {
    char drawer[RUN_MAX];
    struct FileRequester *fr;
    struct TagItem t[6];
    LONG i, cut = 0;
    BOOL ok = FALSE;

    drawer[0] = '\0';
    mp_add(drawer, line, sizeof(drawer));
    for (i = 0; drawer[i] && drawer[i] != ' '; i++) if (drawer[i] == ':' || drawer[i] == '/') cut = i + 1;
    drawer[cut] = '\0';
    if (!cut) mp_add(drawer, "SYS:", sizeof(drawer));
    AslBase = OpenLibrary((CONST_STRPTR)"asl.library", 38);
    if (!AslBase) return FALSE;
    t[0].ti_Tag = ASLFR_TitleText;     t[0].ti_Data = (ULONG)(g_polish ? "Na koniec uruchom" : "Start at the end");
    t[1].ti_Tag = ASLFR_InitialDrawer; t[1].ti_Data = (ULONG)drawer;
    t[2].ti_Tag = ASLFR_RejectIcons;   t[2].ti_Data = TRUE;
    t[3].ti_Tag = win ? ASLFR_Window : TAG_IGNORE; t[3].ti_Data = (ULONG)win;
    t[4].ti_Tag = TAG_DONE;            t[4].ti_Data = 0;
    fr = AllocAslRequest(ASL_FileRequest, t);
    if (fr) {
        g_asl = fr;
        ok = (BOOL)(!p->quit && AslRequest(fr, NULL));
        g_asl = NULL;
        if (ok && !p->quit && fr->fr_File && fr->fr_File[0]) {
            drawer[0] = '\0';
            mp_add(drawer, (const char *)fr->fr_Drawer, sizeof(drawer));
            ok = (BOOL)(AddPart((STRPTR)drawer, (CONST_STRPTR)fr->fr_File, sizeof(drawer)) != 0);
            if (ok) { line[0] = '\0'; mp_add(line, drawer, RUN_MAX); }
        } else ok = FALSE;
        FreeAslRequest(fr);
    }
    CloseLibrary(AslBase);
    AslBase = NULL;
    return ok;
}

static APTR text_button(const char *name) {
    ULONG arg[1];
    APTR b;
    arg[0] = (ULONG)name;
    b = MUI_MakeObjectA(MUIO_Button, arg);
    if (b) mp_set(b, MUIA_CycleChain, 1);
    return b;
}

static APTR group(BOOL horiz, BOOL same, APTR a, APTR b, APTR c) {
    struct TagItem t[6];
    t[0].ti_Tag = MUIA_Group_Horiz;    t[0].ti_Data = horiz;
    t[1].ti_Tag = MUIA_Group_SameSize; t[1].ti_Data = same;
    t[2].ti_Tag = MUIA_Group_Child;    t[2].ti_Data = (ULONG)a;
    t[3].ti_Tag = MUIA_Group_Child;    t[3].ti_Data = (ULONG)b;
    t[4].ti_Tag = c ? MUIA_Group_Child : TAG_IGNORE; t[4].ti_Data = (ULONG)c;
    t[5].ti_Tag = TAG_DONE;            t[5].ti_Data = 0;
    return MUI_NewObjectA(MUIC_Group, t);
}

/* What the end is to start. FALSE: no window could be opened. */
static BOOL line_window(McProc *p, char *line, BOOL *ok) {
    struct TagItem t[7];
    APTR txt, str, pick, yes, no, row, win, app;
    ULONG sigs = 0;
    BOOL done = FALSE;

    t[0].ti_Tag = MUIA_Text_Contents;
    t[0].ti_Data = (ULONG)(g_polish ? "Co uruchomi\346, gdy minie czas?\nProgram, plik albo polecenie Shella.\nPuste = tylko dzwonek i okno."
                                    : "What to start when the time is up?\nA program, a file or a Shell command.\nEmpty = only the bell and the window.");
    t[1].ti_Tag = MUIA_Frame;         t[1].ti_Data = MUIV_Frame_Text;
    t[2].ti_Tag = MUIA_Background;    t[2].ti_Data = MUII_TextBack;
    t[3].ti_Tag = MUIA_Text_PreParse; t[3].ti_Data = (ULONG)"\033c";
    t[4].ti_Tag = TAG_DONE;           t[4].ti_Data = 0;
    txt = MUI_NewObjectA(MUIC_Text, t);
    t[0].ti_Tag = MUIA_Frame;           t[0].ti_Data = MUIV_Frame_String;
    t[1].ti_Tag = MUIA_String_MaxLen;   t[1].ti_Data = RUN_MAX - 1;
    t[2].ti_Tag = MUIA_String_Contents; t[2].ti_Data = (ULONG)line;
    t[3].ti_Tag = MUIA_CycleChain;      t[3].ti_Data = 1;
    t[4].ti_Tag = TAG_DONE;             t[4].ti_Data = 0;
    str = MUI_NewObjectA(MUIC_String, t);
    pick = text_button("...");
    if (pick) mp_set(pick, MUIA_Weight, 0);
    yes = text_button("_OK");
    no = text_button(g_polish ? "_Anuluj" : "_Cancel");
    row = group(FALSE, FALSE, txt, group(TRUE, FALSE, str, pick, NULL), group(TRUE, TRUE, yes, no, NULL));

    t[0].ti_Tag = MUIA_Window_Title;      t[0].ti_Data = (ULONG)(g_polish ? "Minutnik" : "Timer");
    t[1].ti_Tag = MUIA_Window_RootObject; t[1].ti_Data = (ULONG)row;
    t[2].ti_Tag = MUIA_Window_Width;      t[2].ti_Data = 360;
    t[3].ti_Tag = TAG_DONE;               t[3].ti_Data = 0;
    win = MUI_NewObjectA(MUIC_Window, t);
    t[0].ti_Tag = MUIA_Application_Title;  t[0].ti_Data = (ULONG)"Amigravity plugin";
    t[1].ti_Tag = MUIA_Application_Base;   t[1].ti_Data = (ULONG)"AMIGRAVITY";
    t[2].ti_Tag = MUIA_Application_UseCommodities; t[2].ti_Data = FALSE;
    t[3].ti_Tag = MUIA_Application_Window; t[3].ti_Data = (ULONG)win;
    t[4].ti_Tag = TAG_DONE;                t[4].ti_Data = 0;
    app = MUI_NewObjectA(MUIC_Application, t);
    if (!app) return FALSE;

    mp_notify(yes, MUIA_Pressed, FALSE, app, 1);
    mp_notify(no, MUIA_Pressed, FALSE, app, 2);
    mp_notify(pick, MUIA_Pressed, FALSE, app, 3);
    mp_notify(win, MUIA_Window_CloseRequest, TRUE, app, 2);
    mp_set(win, MUIA_Window_ActiveObject, (ULONG)str);
    mp_set(win, MUIA_Window_Open, TRUE);
    if (!mp_get(win, MUIA_Window_Open)) {
        mp_dispose(p, app);
        return FALSE;
    }
    while (!done && !p->quit) {
        struct MUIP_Application_NewInput ni;
        LONG id;
        ni.MethodID = MUIM_Application_NewInput;
        ni.signal = (LONGBITS *)&sigs;
        id = (LONG)mp_method(app, &ni);
        if (id == 1 || id == 3) {
            const char *now = (const char *)mp_get(str, MUIA_String_Contents);
            line[0] = '\0';
            if (now) mp_add(line, now, RUN_MAX);
        }
        if (id == 1) *ok = done = TRUE;
        else if (id == 2 || id == MUIV_Application_ReturnID_Quit) done = TRUE;
        else if (id == 3) {
            mp_set(app, MUIA_Application_Sleep, TRUE);
            if (pick_file(p, (struct Window *)mp_get(win, MUIA_Window_Window), line)) {
                mp_set(str, MUIA_String_Contents, (ULONG)line);
            }
            mp_set(app, MUIA_Application_Sleep, FALSE);
        } else if (sigs && !id) sigs = Wait(sigs | SIGBREAKF_CTRL_C);
    }
    mp_set(win, MUIA_Window_Open, FALSE);
    mp_dispose(p, app);
    return TRUE;
}

static void ask_run(McProc *p) {
    struct Library *mui = OpenLibrary((CONST_STRPTR)"muimaster.library", 19);
    char line[RUN_MAX];
    BOOL ok = FALSE, shown = FALSE;

    line[0] = '\0';
    mp_add(line, g_run, sizeof(line));
    if (mui) {
        MUIMasterBase = mui;
        shown = line_window(p, line, &ok);
        CloseLibrary(mui);
    }
    if (!shown && !p->quit) ok = pick_file(p, NULL, line);
    if (!ok) return;
    Forbid();
    g_run[0] = '\0';
    mp_add(g_run, line, sizeof(g_run));
    Permit();
    if (line[0]) mp_save(RUN_VAR, line);
    else DeleteVar((CONST_STRPTR)RUN_VAR, GVF_GLOBAL_ONLY | GVF_SAVE_VAR);
}

static void run(McProc *p) {
    Timer *t = (Timer *)p->data;
    const char *title = g_polish ? "Minutnik" : "Timer";

    if (t->job == JOB_RUN) ask_run(p);
    else if (t->job == JOB_ASK) {
        McAskNumber n;
        n.min = 1; n.max = 180; n.value = t->minutes;
        if (mp_ask(p, title, g_polish ? "Ile minut odliczy\346?" : "How many minutes?",
                   g_polish ? "_Start|_Anuluj" : "_Start|_Cancel", &n) == 1) t->asked = n.value;
    } else {
        char text[60];
        text[0] = '\0';
        mp_add(text, g_polish ? "Czas min\261\263: " : "Time is up: ", sizeof(text));
        minutes_text(text, t->minutes, sizeof(text));
        ring(p);
        if (!p->quit) mp_ask(p, title, text, "_OK", NULL);
    }
}

/* ---- the Dock's side ----------------------------------------------------- */

/* "5", or "5s" while it is a stopwatch. */
static void save(const Timer *t) {
    char v[8];
    v[0] = '\0';
    mp_add_num(v, t->minutes, sizeof(v));
    if (t->watch) mp_add(v, "s", sizeof(v));
    mp_save(VAR_NAME, v);
}

/* "0:07" */
static void clock_text(char *to, LONG seconds, ULONG size) {
    mp_add_num(to, seconds / 60, size);
    mp_add(to, seconds % 60 < 10 ? ":0" : ":", size);
    mp_add_num(to, seconds % 60, size);
}

static void watch_start(Timer *t) {
    t->passed = 0;
    t->last = now();
    t->drawn = -1;
    t->on = TRUE;
}

static void start(Timer *t, LONG minutes) {
    t->minutes = (UWORD)minutes;
    t->left = t->total = minutes * 6000;
    t->last = now();
    t->drawn = -1;
    t->on = TRUE;
    t->watch = FALSE;
    save(t);
}

ULONG mcdock_live(ULONG inst, struct McDockFrame *f) {
    Timer *t = (Timer *)inst;
    LONG n, seen;

    if (t->asked) {
        n = t->asked;
        t->asked = 0;
        start(t, n);
        return MCDOCK_LIVE_REDRAW | 250;
    }
    if (!t->on) return (t->proc.alive && t->job == JOB_ASK) ? 200 : 0;
    n = (LONG)((now() - t->last) / g_ticks);
    t->last += (ULONG)n * g_ticks;
    if (t->watch) {
        t->passed += n;
        if (t->passed >= WATCH_MAX) {
            t->passed = WATCH_MAX;
            t->on = FALSE;
            return MCDOCK_LIVE_REDRAW;
        }
        if (t->passed / 100 == t->drawn) return 200;
        t->drawn = t->passed / 100;
        return MCDOCK_LIVE_REDRAW | 200;
    }
    t->left -= n;
    if (t->left <= 0) {
        t->on = FALSE;
        t->left = 0;
        t->open = TRUE;
        if (!t->proc.alive) { t->job = JOB_RING; mp_start(&t->proc, run, t); }
        else if (f->screen) DisplayBeep(f->screen);
        return MCDOCK_LIVE_REDRAW;
    }
    /* minutes until the last one, then seconds */
    seen = t->left > 6000 ? 1000 + (t->left + 5999) / 6000 * 100 + t->left * 48 / t->total : (t->left + 99) / 100;
    if (seen == t->drawn) return 250;
    t->drawn = seen;
    return MCDOCK_LIVE_REDRAW | 250;
}

void mcdock_draw(ULONG inst, struct McDockCanvas *c) {
    Timer *t = (Timer *)inst;
    char v[8];
    LONG sec = t->passed / 100;
    int i, upto = t->watch ? (int)(sec % 60 * 48 / 60) : t->on ? (int)((t->left * 48 + t->total - 1) / t->total) : 48;
    ULONG argb = !t->on ? 0xFF8C98AA : t->watch ? 0xFF4FA3E0 : t->left <= 6000 ? 0xFFF0A030 : 0xFF57B95F;

    md_line(c, 128, 14, 128, 40, 34, 0xFF8C98AA);
    md_circle(c, 128, 140, 110, 0x50000000);
    md_circle(c, 128, 136, 110, 0xFFD5DBE5);
    md_circle(c, 128, 136, 100, 0xFF23262E);
    for (i = 0; i < upto; i++) {
        int k = (i + 1) % 48;
        md_line(c, 128 + sine[i] * 82 / 256, 136 - sine[(i + 12) % 48] * 82 / 256,
                128 + sine[k] * 82 / 256, 136 - sine[(k + 12) % 48] * 82 / 256, 18, argb);
    }
    v[0] = '\0';
    if (t->watch) {              /* seconds alone in the first minute */
        if (sec < 60) mp_add_num(v, sec, sizeof(v));
        else clock_text(v, sec, sizeof(v));
        mt_text(c, 128, 136, sec < 60 ? 72 : sec < 600 ? 40 : 32, v, t->on ? 0xFFFFFFFF : 0xFFC8D0DC);
        return;
    }
    mp_add_num(v, !t->on ? t->minutes : t->left > 6000 ? (t->left + 5999) / 6000 : (t->left + 99) / 100, sizeof(v));
    mt_text(c, 128, 136, v[2] ? 50 : 72, v, t->on ? 0xFFFFFFFF : 0xFFC8D0DC);
}

ULONG mcdock_tick(ULONG inst) { return 0; }
ULONG mcdock_drop(ULONG inst, const struct McDockDrop *d) { return 0; }
ULONG mcdock_open(ULONG inst, char *buf, ULONG size) {
    Timer *t = (Timer *)inst;
    if (!t->open) return 0;
    t->open = FALSE;
    Forbid();
    mp_add(buf, g_run, size);
    Permit();
    return (ULONG)(buf[0] != 0);
}

ULONG mcdock_click(ULONG inst) {
    Timer *t = (Timer *)inst;
    if (t->on) t->on = FALSE;
    else if (t->watch) watch_start(t);
    else start(t, t->minutes);
    return MCDOCK_CLICK_REDRAW;
}

void mcdock_menu(ULONG inst, struct McDockMenu *m) {
    int i;
    for (i = 0; i < PRESETS; i++) minutes_text(m->item[i].label, preset[i], sizeof(m->item[i].label));
    mp_add(m->item[i].label, g_polish ? "Inny czas..." : "Another time...", sizeof(m->item[i].label));
    i++;
    mp_add(m->item[i].label, g_polish ? "Na koniec uruchom..." : "Start at the end...", sizeof(m->item[i].label));
    m->item[i].check = TRUE;     /* ticked: there is something to start */
    m->item[i].checked = (BOOL)(g_run[0] != 0);
    i++;
    mp_add(m->item[i].label, g_polish ? "Stoper" : "Stopwatch", sizeof(m->item[i].label));
    m->item[i].check = TRUE;
    m->item[i].checked = ((Timer *)inst)->watch;
    m->count = PRESETS + 3;
}

void mcdock_pick(ULONG inst, ULONG entry) {
    Timer *t = (Timer *)inst;
    if (entry < PRESETS) start(t, preset[entry]);
    else if (entry == PRESETS + 2) {     /* once more: back to counting down */
        t->watch = (BOOL)!t->watch;
        t->on = FALSE;
        t->passed = 0;
        save(t);
        if (t->watch) watch_start(t);
    } else if (!t->proc.alive) {
        t->job = entry == PRESETS ? JOB_ASK : JOB_RUN;
        mp_start(&t->proc, run, t);
    }
}

void mcdock_text(ULONG inst, char *buf, ULONG size) {
    Timer *t = (Timer *)inst;
    buf[0] = '\0';
    if (t->watch) {
        mp_add(buf, g_polish ? "Stoper: " : "Stopwatch: ", size);
        if (t->on || t->passed) {
            clock_text(buf, t->passed / 100, size);
            mp_add(buf, ", ", size);
        }
        mp_add(buf, t->on ? (g_polish ? "kliknij, aby zatrzyma\346" : "click to stop")
                          : (g_polish ? "kliknij, aby zacz\261\346 od zera" : "click to start from zero"), size);
        return;
    }
    if (t->on) {
        LONG s = (t->left + 99) / 100;
        mp_add(buf, g_polish ? "Zosta\263o " : "Left: ", size);
        clock_text(buf, s, size);
        mp_add(buf, g_polish ? ", kliknij, aby zatrzyma\346" : ", click to stop", size);
    } else {
        mp_add(buf, g_polish ? "Minutnik: kliknij, aby odliczy\346 " : "Timer: click to count ", size);
        minutes_text(buf, t->minutes, size);
    }
}
