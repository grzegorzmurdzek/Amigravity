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
#include <graphics/rastport.h>
#include <graphics/text.h>
#include <intuition/intuition.h>
#include <intuition/screens.h>
#include <proto/dos.h>
#include <proto/exec.h>
#include <proto/graphics.h>
#include <proto/intuition.h>

extern struct ExecBase *SysBase;
struct DosLibrary *DOSBase;
struct IntuitionBase *IntuitionBase;
struct GfxBase *GfxBase;

const char mcdock_name[] = "Reboot.mcdock";
const char mcdock_id[] = "Reboot.mcdock 1.0 (23.12.2026)\r\n";

enum { WAY_DOCK, WAY_WARM, WAY_CLEAN, WAY_QUIT, WAYS };
enum { ST_IDLE, ST_WANTED, ST_PANEL, ST_COUNT, ST_GO };

#define PIC      32             /* picture of a row */
#define RING     112            /* the countdown */
#define PAD      8

typedef struct Reboot {
    UWORD state;
    UWORD way;
    WORD hover;                 /* row, -1 none, -2 left button, -3 right button */
    LONG left, total;           /* ms */
    LONG clock;                 /* ticks of the day at the last look */
    LONG shown;                 /* what the ring shows: 48ths left */
    struct Window *win;
    struct MsgPort *port;
    struct DrawInfo *dri;
    struct Screen *scr;
    WORD fh, title_h, row_h, rows_y, note_y, btn_y, btn_h, btn_w;
    UBYTE pic[RING * RING * 4];
    UBYTE rgb[RING * RING * 3];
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
#define TXT_CANCEL (g_polish ? "Anuluj" : "Cancel")
#define TXT_NEXT   (g_polish ? "Dalej" : "Continue")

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
    if (GfxBase) CloseLibrary((struct Library *)GfxBase);
    if (IntuitionBase) CloseLibrary((struct Library *)IntuitionBase);
    if (DOSBase) CloseLibrary((struct Library *)DOSBase);
    GfxBase = NULL; IntuitionBase = NULL; DOSBase = NULL;
}

ULONG mcdock_lib_init(void) {
    DOSBase = (struct DosLibrary *)OpenLibrary((CONST_STRPTR)"dos.library", 39);
    IntuitionBase = (struct IntuitionBase *)OpenLibrary((CONST_STRPTR)"intuition.library", 39);
    GfxBase = (struct GfxBase *)OpenLibrary((CONST_STRPTR)"graphics.library", 39);
    if (!DOSBase || !IntuitionBase || !GfxBase) {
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

static void turn_sign(struct McDockCanvas *c, ULONG argb) {
    arc(c, 128, 128, 56, 9, 48, 21, argb);
    md_line(c, 128, 72, 108, 46, 20, argb);
    md_line(c, 128, 72, 104, 96, 20, argb);
}

static void way_picture(struct McDockCanvas *c, int w) {
    md_circle(c, 128, 128, 122, colour[w]);
    if (w == WAY_DOCK) {
        md_round_rect(c, 48, 132, 208, 184, 22, 0xFFFFFFFF);
        md_circle(c, 84, 158, 13, colour[w]);
        md_circle(c, 128, 158, 13, colour[w]);
        md_circle(c, 172, 158, 13, colour[w]);
        md_line(c, 128, 60, 128, 108, 18, 0xFFFFFFFF);
        md_line(c, 128, 110, 108, 90, 18, 0xFFFFFFFF);
        md_line(c, 128, 110, 148, 90, 18, 0xFFFFFFFF);
    } else if (w == WAY_QUIT) {
        power_sign(c, 0xFFFFFFFF);
    } else {
        turn_sign(c, 0xFFFFFFFF);
        if (w == WAY_CLEAN) md_circle(c, 128, 128, 19, 0xFFFFFFFF);
    }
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

/* ---- the panel ----------------------------------------------------------- */

static ULONG pen(const Reboot *r, int which) { return r->dri->dri_Pens[which]; }

static void fill(const Reboot *r, LONG x0, LONG y0, LONG x1, LONG y1, ULONG p) {
    SetAPen(r->win->RPort, p);
    RectFill(r->win->RPort, x0, y0, x1, y1);
}

static void text(const Reboot *r, LONG x, LONG y, const char *s, ULONG p) {
    struct RastPort *rp = r->win->RPort;
    SetAPen(rp, p);
    SetDrMd(rp, JAM1);
    Move(rp, x, y + rp->TxBaseline);
    Text(rp, (CONST_STRPTR)s, len(s));
}

static LONG width(const Reboot *r, const char *s) {
    return TextLength(r->win->RPort, (CONST_STRPTR)s, len(s));
}

static void middle(const Reboot *r, LONG x0, LONG x1, LONG y, const char *s, ULONG p) {
    text(r, x0 + (x1 - x0 + 1 - width(r, s)) / 2, y, s, p);
}

static void edge(const Reboot *r, LONG x0, LONG y0, LONG x1, LONG y1, BOOL in) {
    struct RastPort *rp = r->win->RPort;
    SetAPen(rp, pen(r, in ? SHADOWPEN : SHINEPEN));
    Move(rp, x0, y1); Draw(rp, x0, y0); Draw(rp, x1, y0);
    SetAPen(rp, pen(r, in ? SHINEPEN : SHADOWPEN));
    Move(rp, x1, y0 + 1); Draw(rp, x1, y1); Draw(rp, x0 + 1, y1);
}

/* r->pic, size * size, over the colour of a pen. */
static void show_pic(Reboot *r, struct McDockFrame *f, LONG size, LONG x, LONG y, ULONG over) {
    ULONG t[3], i, k;
    GetRGB32(r->scr->ViewPort.ColorMap, over, 1, t);
    for (i = 0; i < (ULONG)size * size; i++) {
        const UBYTE *s = r->pic + i * 4;
        for (k = 0; k < 3; k++) r->rgb[i * 3 + k] = (UBYTE)(s[k] + (t[k] >> 24) * (255 - s[3]) / 255);
    }
    f->write_rgb(r->win->RPort, r->rgb, x, y, size, size);
}

static void draw_row(Reboot *r, struct McDockFrame *f, int w) {
    LONG y = r->rows_y + w * r->row_h;
    BOOL sel = (BOOL)(w == r->way);
    ULONG bg = pen(r, sel ? FILLPEN : BACKGROUNDPEN), fg = pen(r, sel ? FILLTEXTPEN : TEXTPEN);
    struct McDockCanvas c;

    fill(r, PAD, y, r->win->Width - 1 - PAD, y + r->row_h - 3, bg);
    if (w == r->hover) edge(r, PAD, y, r->win->Width - 1 - PAD, y + r->row_h - 3, FALSE);
    memset(r->pic, 0, PIC * PIC * 4);
    c.rgba = r->pic;
    c.size = PIC;
    way_picture(&c, w);
    show_pic(r, f, PIC, PAD + 5, y + (r->row_h - 2 - PIC) / 2, bg);
    y += (r->row_h - 2 - 2 * r->fh - 2) / 2;
    text(r, PAD + PIC + 14, y, way_name(w), fg);
    text(r, PAD + PIC + 14, y + r->fh + 2, way_info(w), fg);
}

static void draw_button(Reboot *r, LONG x, const char *s, BOOL hot) {
    LONG y = r->btn_y;
    fill(r, x, y, x + r->btn_w - 1, y + r->btn_h - 1, pen(r, hot ? FILLPEN : BACKGROUNDPEN));
    edge(r, x, y, x + r->btn_w - 1, y + r->btn_h - 1, FALSE);
    middle(r, x, x + r->btn_w - 1, y + (r->btn_h - r->fh) / 2, s, pen(r, hot ? FILLTEXTPEN : TEXTPEN));
}

static LONG right_x(const Reboot *r) { return r->win->Width - PAD - r->btn_w; }
static LONG only_x(const Reboot *r) { return (r->win->Width - r->btn_w) / 2; }

static void draw_buttons(Reboot *r) {
    if (r->state == ST_COUNT) {
        draw_button(r, only_x(r), TXT_CANCEL, (BOOL)(r->hover == -2));
    } else {
        draw_button(r, PAD, TXT_CANCEL, (BOOL)(r->hover == -2));
        draw_button(r, right_x(r), TXT_NEXT, (BOOL)(r->hover == -3));
    }
}

static void draw_note(Reboot *r) {
    fill(r, PAD, r->note_y, r->win->Width - 1 - PAD, r->note_y + r->fh, pen(r, BACKGROUNDPEN));
    middle(r, 0, r->win->Width - 1, r->note_y, note(r->way), pen(r, TEXTPEN));
}

static void draw_ring(Reboot *r, struct McDockFrame *f) {
    struct McDockCanvas c;
    char t[3];
    LONG room = r->note_y - r->rows_y - r->fh - 6;

    memset(r->pic, 0, sizeof(r->pic));
    c.rgba = r->pic;
    c.size = RING;
    arc(&c, 128, 128, 106, 0, 48, 22, 0xFF868A92);
    arc(&c, 128, 128, 106, 0, (int)r->shown, 22, colour[r->way]);
    digits((r->left + 999) / 1000, t);
    md_text(&c, 128, 128, 104, t, colour[r->way]);
    show_pic(r, f, RING, (r->win->Width - RING) / 2, r->rows_y + r->fh + 6 + (room - RING) / 2,
             pen(r, BACKGROUNDPEN));
}

static void draw_all(Reboot *r, struct McDockFrame *f) {
    struct Window *w = r->win;
    int i;

    fill(r, 0, 0, w->Width - 1, w->Height - 1, pen(r, BACKGROUNDPEN));
    fill(r, 1, 1, w->Width - 2, r->title_h - 1, pen(r, FILLPEN));
    text(r, PAD, (r->title_h - r->fh) / 2 + 1, TXT_TITLE, pen(r, FILLTEXTPEN));
    edge(r, 0, 0, w->Width - 1, w->Height - 1, FALSE);
    if (r->state == ST_COUNT) {
        middle(r, 0, w->Width - 1, r->rows_y, way_name(r->way), pen(r, TEXTPEN));
        draw_ring(r, f);
    } else {
        for (i = 0; i < g_ways; i++) draw_row(r, f, i);
    }
    draw_note(r);
    draw_buttons(r);
}

static void close_panel(Reboot *r) {
    struct Message *m;

    if (r->win) {
        Forbid();
        while ((m = GetMsg(r->port)) != NULL) ReplyMsg(m);
        r->win->UserPort = NULL;        /* it is ours, Intuition must not free it */
        ModifyIDCMP(r->win, 0);
        Permit();
        CloseWindow(r->win);
    }
    if (r->dri) FreeScreenDrawInfo(r->scr, r->dri);
    if (r->port) FreeVec(r->port);
    r->win = NULL; r->dri = NULL; r->port = NULL; r->scr = NULL;
}

static BOOL open_panel(Reboot *r, struct McDockFrame *f) {
    struct TagItem t[12];
    struct RastPort meas;
    struct Screen *s = f->screen;
    LONG w = 200, h, i, n;

    r->scr = s;
    r->dri = GetScreenDrawInfo(s);
    /* The Dock's task is short of signals: a port without one, looked at each time. */
    r->port = AllocVec(sizeof(struct MsgPort), MEMF_PUBLIC | MEMF_CLEAR);
    if (!r->dri || !r->port) { close_panel(r); return FALSE; }
    r->port->mp_Node.ln_Type = NT_MSGPORT;
    r->port->mp_Flags = PA_IGNORE;
    r->port->mp_MsgList.lh_Head = (struct Node *)&r->port->mp_MsgList.lh_Tail;
    r->port->mp_MsgList.lh_TailPred = (struct Node *)&r->port->mp_MsgList.lh_Head;

    InitRastPort(&meas);
    SetFont(&meas, r->dri->dri_Font);
    r->fh = r->dri->dri_Font->tf_YSize;
    for (i = 0; i < WAYS; i++) {
        n = TextLength(&meas, (CONST_STRPTR)way_info(i), len(way_info(i)));
        if (n > w) w = n;
    }
    w += PAD * 2 + PIC + 24;
    r->btn_w = (WORD)(TextLength(&meas, (CONST_STRPTR)TXT_NEXT, len(TXT_NEXT)) + 40);
    r->btn_h = (WORD)(r->fh + 10);
    r->title_h = (WORD)(r->fh + 6);
    r->row_h = (WORD)(2 * r->fh + 12);
    if (r->row_h < PIC + 8) r->row_h = PIC + 8;
    r->rows_y = (WORD)(r->title_h + 6);
    r->note_y = (WORD)(r->rows_y + g_ways * r->row_h + 4);
    r->btn_y = (WORD)(r->note_y + r->fh + 8);
    h = r->btn_y + r->btn_h + PAD;
    if (w > s->Width || h > s->Height) { close_panel(r); return FALSE; }

    t[0].ti_Tag = WA_CustomScreen; t[0].ti_Data = (ULONG)s;
    t[1].ti_Tag = WA_Left;         t[1].ti_Data = (ULONG)((s->Width - w) / 2);
    t[2].ti_Tag = WA_Top;          t[2].ti_Data = (ULONG)((s->Height - h) / 2);
    t[3].ti_Tag = WA_Width;        t[3].ti_Data = (ULONG)w;
    t[4].ti_Tag = WA_Height;       t[4].ti_Data = (ULONG)h;
    t[5].ti_Tag = WA_Borderless;   t[5].ti_Data = TRUE;
    t[6].ti_Tag = WA_Activate;     t[6].ti_Data = TRUE;
    t[7].ti_Tag = WA_SmartRefresh; t[7].ti_Data = TRUE;
    t[8].ti_Tag = WA_RMBTrap;      t[8].ti_Data = TRUE;
    t[9].ti_Tag = TAG_DONE;        t[9].ti_Data = 0;
    r->win = OpenWindowTagList(NULL, t);
    if (!r->win) { close_panel(r); return FALSE; }
    r->win->UserPort = r->port;
    if (!ModifyIDCMP(r->win, IDCMP_MOUSEBUTTONS | IDCMP_VANILLAKEY | IDCMP_RAWKEY)) {
        r->win->UserPort = NULL;
        CloseWindow(r->win);
        r->win = NULL;
        close_panel(r);
        return FALSE;
    }
    SetFont(r->win->RPort, r->dri->dri_Font);
    r->hover = -1;
    return TRUE;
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

static WORD what_is_at(const Reboot *r, LONG x, LONG y) {
    if (x < PAD || x >= r->win->Width - PAD) return -1;
    if (y >= r->btn_y && y < r->btn_y + r->btn_h) {
        if (r->state == ST_COUNT) return (WORD)(x >= only_x(r) && x < only_x(r) + r->btn_w ? -2 : -1);
        if (x < PAD + r->btn_w) return -2;
        if (x >= right_x(r)) return -3;
        return -1;
    }
    if (r->state == ST_PANEL && y >= r->rows_y && y < r->rows_y + g_ways * r->row_h) {
        return (WORD)((y - r->rows_y) / r->row_h);
    }
    return -1;
}

static LONG ticks(void) {
    struct DateStamp ds;
    DateStamp(&ds);
    return ds.ds_Minute * 60 * TICKS_PER_SECOND + ds.ds_Tick;
}

static void start_count(Reboot *r) {
    r->clock = ticks();
    r->state = ST_COUNT;
    r->total = r->left = (r->way == WAY_DOCK) ? 3000 : 5000;
    r->shown = 48;
    r->hover = -1;
}

ULONG mcdock_live(ULONG inst, struct McDockFrame *f) {
    Reboot *r = (Reboot *)inst;
    struct IntuiMessage *m;
    UWORD before = r->state, way = r->way;
    WORD hover;
    ULONG redraw = 0;

    if (r->state == ST_GO) {     /* the panel has gone from the screen by now */
        r->state = ST_IDLE;
        go(r->way);
        return MCDOCK_LIVE_REDRAW;
    }
    if (r->state == ST_WANTED) {
        if (!f->screen) return 200;
        if (!open_panel(r, f)) {
            r->state = ST_IDLE;
            DisplayBeep(f->screen);
            return 0;
        }
        r->state = ST_PANEL;
        draw_all(r, f);
        return 40;
    }
    if (!r->win) {
        if (r->state != ST_IDLE) { r->state = ST_IDLE; redraw = MCDOCK_LIVE_REDRAW; }
        return redraw;
    }

    while (r->state != ST_IDLE && (m = (struct IntuiMessage *)GetMsg(r->port)) != NULL) {
        ULONG cls = m->Class;
        UWORD code = m->Code;
        WORD at = what_is_at(r, m->MouseX, m->MouseY);
        ReplyMsg((struct Message *)m);
        if (cls == IDCMP_MOUSEBUTTONS && code == SELECTDOWN) {
            if (at >= 0) r->way = (UWORD)at;
            else if (at == -2) r->state = ST_IDLE;
            else if (at == -3) start_count(r);
        } else if (cls == IDCMP_VANILLAKEY) {
            if (code == 27) r->state = ST_IDLE;
            else if (code == 13 && r->state == ST_PANEL) start_count(r);
        } else if (cls == IDCMP_RAWKEY && r->state == ST_PANEL) {
            if (code == 0x4C) r->way = (UWORD)((r->way + g_ways - 1) % g_ways);
            else if (code == 0x4D) r->way = (UWORD)((r->way + 1) % g_ways);
        }
    }
    if (r->state == ST_COUNT && before == ST_COUNT) {
        LONG shown, now = ticks(), gone = (now - r->clock) * (1000 / TICKS_PER_SECOND);
        /* Not more than this at once: while the Dock stands still, so does the count,
         * and the last second is always there to be seen. */
        r->left -= (gone >= 0 && gone < 300) ? gone : 300;
        r->clock = now;
        if (r->left <= 0) {
            r->state = ST_GO;
            close_panel(r);
            return MCDOCK_LIVE_REDRAW | 200;
        }
        shown = (r->left * 48 + r->total - 1) / r->total;
        if (shown != r->shown) {
            r->shown = shown;
            draw_ring(r, f);
            redraw = MCDOCK_LIVE_REDRAW;
        }
    }
    if (r->state == ST_IDLE) {
        close_panel(r);
        return MCDOCK_LIVE_REDRAW;
    }
    if (r->state != before) {
        draw_all(r, f);
        return MCDOCK_LIVE_REDRAW | 40;
    }
    hover = what_is_at(r, r->win->MouseX, r->win->MouseY);
    if (r->way != way || hover != r->hover) {
        WORD old = r->hover;
        r->hover = hover;
        if (r->state == ST_PANEL) {
            int i;
            for (i = 0; i < g_ways; i++) {
                if (i == old || i == hover || (r->way != way && (i == r->way || i == way))) draw_row(r, f, i);
            }
            if (r->way != way) draw_note(r);
        }
        if (old < -1 || hover < -1) draw_buttons(r);
    }
    return redraw | 40;
}

void mcdock_dispose(ULONG inst) {
    close_panel((Reboot *)inst);
    FreeVec((APTR)inst);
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
    close_panel(r);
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
