/* Note.mcdock: a small window for notes that save themselves. A click opens and closes
 * it. The text is an ordinary file, ENVARC:Amigravity.note. Needs API 3.
 *
 * It uses the MUI class TextEditor.mcc; where that is missing, a dozen plain lines. */
#include "mcdock_proc.h"

#include <exec/memory.h>
#include <intuition/classes.h>
#include <intuition/intuition.h>
#include <libraries/mui.h>
#include <proto/dos.h>
#include <proto/exec.h>
#include <proto/intuition.h>
#include <proto/muimaster.h>

/* from TextEditor_mcc.h */
#define TE(n) (0xad000000UL + (n))
#define TE_Contents    TE(0x02)
#define TE_HasChanged  TE(0x0c)
#define TE_Slider      TE(0x1a)
#define TE_Rows        TE(0x32)
#define TE_Columns     TE(0x33)
#define TEM_ExportText TE(0x25)

const char mcdock_name[] = "Note.mcdock";
const char mcdock_id[] = "Note.mcdock 1.0 (24.12.2026)\r\n";

#define FILE_NAME "ENVARC:Amigravity.note"
#define FILE_NEW  "ENVARC:Amigravity.note.new"
#define LONGEST   65536L
#define LINES     12
#define LINE_MAX  200

typedef struct Note {
    McProc proc;
    struct Screen *scr;
    BOOL wanted;                 /* the window: at the next mcdock_live() */
    volatile BOOL failed;
    volatile BOOL written;       /* there is some text */
    char first[36];              /* its beginning */
    UWORD drawn;
    LONG since;                  /* ms after the last saving */
} Note;

static BOOL g_polish;
#define PL(p, e) (g_polish ? (p) : (e))

ULONG mcdock_lib_init(void) {
    g_polish = mcdock_polish();
    return mp_libs_open();
}

void mcdock_lib_exit(void) { mp_libs_close(); }

/* ---- the file ------------------------------------------------------------- */

static char *load(void) {
    BPTR fh = Open((CONST_STRPTR)FILE_NAME, MODE_OLDFILE);
    char *s = NULL;
    LONG n;
    if (!fh) return NULL;
    Seek(fh, 0, OFFSET_END);
    n = Seek(fh, 0, OFFSET_BEGINNING);
    if (n >= 0 && (s = AllocVec((ULONG)n + 1, MEMF_PUBLIC)) != NULL) {
        n = Read(fh, s, n);
        s[n > 0 ? n : 0] = '\0';
    }
    Close(fh);
    return s;
}

/* The new text is complete on disk before the old one goes. */
static BOOL save(const char *s) {
    LONG n = (LONG)mp_len(s);
    BPTR fh = Open((CONST_STRPTR)FILE_NEW, MODE_NEWFILE);
    BOOL ok;
    if (!fh) return FALSE;
    ok = (BOOL)(Write(fh, (APTR)s, n) == n);
    if (!Close(fh)) ok = FALSE;
    if (!ok) { DeleteFile((CONST_STRPTR)FILE_NEW); return FALSE; }
    DeleteFile((CONST_STRPTR)FILE_NAME);
    return (BOOL)(Rename((CONST_STRPTR)FILE_NEW, (CONST_STRPTR)FILE_NAME) != 0);
}

static void beginning(Note *k, const char *s) {
    ULONG n = 0;
    while (*s && (UBYTE)*s <= 32) s++;
    k->written = (BOOL)(*s != '\0');
    while (*s && *s != '\n' && n + 1 < sizeof(k->first)) k->first[n++] = *s++;
    k->first[n] = '\0';
}

/* ---- the window, in its own process ----------------------------------------- */

enum { ID_CLOSE = 1, ID_CHANGED };

typedef struct NoteView {
    APTR app, win, edit, line[LINES];
} NoteView;

static BOOL build(NoteView *v, Note *k, const char *text) {
    struct TagItem t[LINES + 6];
    APTR bar, root;
    int i, n = 0;

    t[0].ti_Tag = MUIA_Group_Horiz; t[0].ti_Data = FALSE;
    t[1].ti_Tag = TAG_DONE;         t[1].ti_Data = 0;
    bar = MUI_NewObjectA(MUIC_Scrollbar, t);
    t[0].ti_Tag = TE_Slider;        t[0].ti_Data = (ULONG)bar;
    t[1].ti_Tag = TE_Contents;      t[1].ti_Data = (ULONG)text;
    t[2].ti_Tag = MUIA_CycleChain;  t[2].ti_Data = 1;
    t[3].ti_Tag = MUIA_Frame;       t[3].ti_Data = MUIV_Frame_String;
    t[4].ti_Tag = TE_Rows;          t[4].ti_Data = 10;
    t[5].ti_Tag = TE_Columns;       t[5].ti_Data = 34;
    t[6].ti_Tag = TAG_DONE;         t[6].ti_Data = 0;
    v->edit = bar ? MUI_NewObjectA("TextEditor.mcc", t) : NULL;
    if (v->edit) {
        t[0].ti_Tag = MUIA_Group_Horiz;   t[0].ti_Data = TRUE;
        t[1].ti_Tag = MUIA_Group_Spacing; t[1].ti_Data = 0;
        t[2].ti_Tag = MUIA_Group_Child;   t[2].ti_Data = (ULONG)v->edit;
        t[3].ti_Tag = MUIA_Group_Child;   t[3].ti_Data = (ULONG)bar;
        t[4].ti_Tag = TAG_DONE;           t[4].ti_Data = 0;
        root = MUI_NewObjectA(MUIC_Group, t);
    } else {
        char part[LINE_MAX];
        if (bar) MUI_DisposeObject(bar);
        for (i = 0; i < LINES; i++) {
            int c = 0;
            while (*text && *text != '\n' && c + 1 < LINE_MAX) part[c++] = *text++;
            part[c] = '\0';
            if (*text == '\n') text++;       /* a line too long goes on in the next one */
            t[0].ti_Tag = MUIA_String_Contents; t[0].ti_Data = (ULONG)part;
            t[1].ti_Tag = MUIA_String_MaxLen;   t[1].ti_Data = LINE_MAX;
            t[2].ti_Tag = MUIA_Frame;           t[2].ti_Data = MUIV_Frame_String;
            t[3].ti_Tag = MUIA_CycleChain;      t[3].ti_Data = 1;
            t[4].ti_Tag = MUIA_String_AdvanceOnCR; t[4].ti_Data = TRUE;
            t[5].ti_Tag = TAG_DONE;             t[5].ti_Data = 0;
            v->line[i] = MUI_NewObjectA(MUIC_String, t);
        }
        n = 0;
        t[n].ti_Tag = MUIA_Group_VertSpacing; t[n++].ti_Data = 1;
        for (i = 0; i < LINES; i++) { t[n].ti_Tag = MUIA_Group_Child; t[n++].ti_Data = (ULONG)v->line[i]; }
        t[n].ti_Tag = TAG_DONE; t[n].ti_Data = 0;
        root = MUI_NewObjectA(MUIC_Group, t);
    }

    t[0].ti_Tag = MUIA_Window_Title;      t[0].ti_Data = (ULONG)PL("Notatka", "Note");
    t[1].ti_Tag = MUIA_Window_ID;         t[1].ti_Data = 0x4D434E54UL;
    t[2].ti_Tag = MUIA_Window_Screen;     t[2].ti_Data = (ULONG)k->scr;
    t[3].ti_Tag = MUIA_Window_RootObject; t[3].ti_Data = (ULONG)root;
    t[4].ti_Tag = v->edit ? TAG_IGNORE : MUIA_Window_Width; t[4].ti_Data = 340;
    t[5].ti_Tag = TAG_DONE;               t[5].ti_Data = 0;
    v->win = MUI_NewObjectA(MUIC_Window, t);

    t[0].ti_Tag = MUIA_Application_Title;  t[0].ti_Data = (ULONG)"Amigravity note";
    t[1].ti_Tag = MUIA_Application_Base;   t[1].ti_Data = (ULONG)"AMIGRAVITY";
    t[2].ti_Tag = MUIA_Application_UseCommodities; t[2].ti_Data = FALSE;
    t[3].ti_Tag = MUIA_Application_Window; t[3].ti_Data = (ULONG)v->win;
    t[4].ti_Tag = TAG_DONE;                t[4].ti_Data = 0;
    v->app = MUI_NewObjectA(MUIC_Application, t);
    if (!v->app) return FALSE;       /* MUI has disposed of the rest */
    mp_notify(v->win, MUIA_Window_CloseRequest, TRUE, v->app, ID_CLOSE);
    if (!v->edit) for (i = 0; i < LINES; i++) mp_notify(v->line[i], MUIA_String_Contents, MUIV_EveryTime, v->app, ID_CHANGED);
    mp_set(v->win, MUIA_Window_ActiveObject, (ULONG)(v->edit ? v->edit : v->line[0]));
    mp_set(v->win, MUIA_Window_Open, TRUE);
    return TRUE;
}

/* What is written now, to be freed with FreeVec(). */
static char *contents(NoteView *v) {
    if (v->edit) {
        ULONG m[1];
        m[0] = TEM_ExportText;
        return (char *)mp_method(v->edit, m);
    } else {
        char *s = AllocVec(LINES * LINE_MAX + 1, MEMF_PUBLIC);
        ULONG n = 0, end = 0;
        int i;
        if (!s) return NULL;
        for (i = 0; i < LINES; i++) {
            const char *l = (const char *)mp_get(v->line[i], MUIA_String_Contents);
            while (l && *l) { s[n++] = *l++; end = n; }
            s[n++] = '\n';
        }
        s[end] = '\0';           /* without the empty lines at the end */
        return s;
    }
}

static void window(McProc *p, Note *k) {
    NoteView v;
    char *text = load();
    ULONG sigs = 0;
    BOOL end = FALSE, changed = FALSE;

    memset(&v, 0, sizeof(v));
    if (!build(&v, k, text ? text : "")) k->failed = TRUE;
    if (text) FreeVec(text);
    if (!v.app) return;
    if (!mp_get(v.win, MUIA_Window_Open)) { k->failed = TRUE; end = TRUE; }
    if (v.edit) mp_set(v.edit, TE_HasChanged, FALSE);
    while (!end) {
        struct MUIP_Application_NewInput ni;
        BOOL look = FALSE;
        LONG id;

        ni.MethodID = MUIM_Application_NewInput;
        ni.signal = (LONGBITS *)&sigs;
        id = (LONG)mp_method(v.app, &ni);
        if (id == ID_CHANGED) changed = TRUE;
        if (id == ID_CLOSE || id == MUIV_Application_ReturnID_Quit || p->quit) end = TRUE;
        else if (sigs && !id) {
            sigs = Wait(sigs | SIGBREAKF_CTRL_C | SIGBREAKF_CTRL_F);
            if (sigs & SIGBREAKF_CTRL_F) look = TRUE;       /* every few seconds */
            if (p->quit) end = TRUE;
        }
        if (look || end) {
            if (v.edit && mp_get(v.edit, TE_HasChanged)) changed = TRUE;
            if (changed) {
                char *s = contents(&v);
                if (s) {
                    if (save(s)) {
                        changed = FALSE;
                        if (v.edit) mp_set(v.edit, TE_HasChanged, FALSE);
                    } else if (end) k->failed = TRUE;
                    beginning(k, s);
                    FreeVec(s);
                }
            }
        }
    }
    mp_set(v.win, MUIA_Window_Open, FALSE);
    mp_dispose(p, v.app);
}

static void run(McProc *p) {
    Note *k = (Note *)p->data;
    struct Library *mui = OpenLibrary((CONST_STRPTR)"muimaster.library", 19);
    if (!mui) { k->failed = TRUE; return; }
    MUIMasterBase = mui;
    window(p, k);
    CloseLibrary(mui);
}

/* ---- the Dock's side -------------------------------------------------------- */

ULONG mcdock_create(void) {
    Note *k = AllocVec(sizeof(Note), MEMF_PUBLIC | MEMF_CLEAR);
    char *s;
    if (!k) return 0;
    s = load();
    if (s) { beginning(k, s); FreeVec(s); }
    return (ULONG)k;
}

void mcdock_dispose(ULONG inst) {
    Note *k = (Note *)inst;
    mp_stop(&k->proc);           /* it saves before it ends */
    FreeVec(k);
}

ULONG mcdock_live(ULONG inst, struct McDockFrame *f) {
    Note *k = (Note *)inst;
    UWORD now = k->written ? 2 : 1;

    if (k->wanted && f->screen && !k->proc.alive) {
        k->wanted = FALSE;
        k->failed = FALSE;
        k->scr = f->screen;
        k->since = 0;
        if (!mp_start(&k->proc, run, k)) k->failed = TRUE;
    }
    if (k->failed) {
        k->failed = FALSE;
        if (f->screen) DisplayBeep(f->screen);
    }
    k->since += f->ms;
    if (k->proc.alive && k->since >= 3000) {
        k->since = 0;
        mp_signal(&k->proc, SIGBREAKF_CTRL_F);
    }
    if (now != k->drawn) {
        k->drawn = now;
        return MCDOCK_LIVE_REDRAW | 500;
    }
    return (k->proc.alive || k->wanted) ? 500 : 0;
}

ULONG mcdock_click(ULONG inst) {
    Note *k = (Note *)inst;
    if (k->proc.alive) mp_end(&k->proc);
    else k->wanted = TRUE;
    return MCDOCK_CLICK_NONE;
}

ULONG mcdock_tick(ULONG inst) { return 0; }
ULONG mcdock_drop(ULONG inst, const struct McDockDrop *d) { return 0; }
ULONG mcdock_open(ULONG inst, char *buf, ULONG size) { return 0; }
void mcdock_menu(ULONG inst, struct McDockMenu *m) { }
void mcdock_pick(ULONG inst, ULONG entry) { }

void mcdock_draw(ULONG inst, struct McDockCanvas *c) {
    Note *k = (Note *)inst;
    md_round_rect(c, 26, 32, 234, 240, 14, 0x50000000);
    md_round_rect(c, 24, 24, 232, 232, 12, 0xFFF3CB4C);
    md_round_rect(c, 24, 24, 232, 66, 12, 0xFFE0B236);
    md_round_rect(c, 24, 54, 232, 72, 0, 0xFFF3CB4C);
    if (k->written) {
        md_line(c, 52, 100, 200, 100, 10, 0xFF8A6A17);
        md_line(c, 52, 130, 186, 130, 10, 0xFFA98528);
        md_line(c, 52, 160, 196, 160, 10, 0xFFA98528);
        md_line(c, 52, 190, 130, 190, 10, 0xFFA98528);
    }
    /* a pencil */
    md_line(c, 168, 206, 216, 158, 24, 0xFF2F6FB2);
    md_line(c, 163, 211, 168, 206, 16, 0xFFF1D9B5);
    md_circle(c, 157, 217, 5, 0xFF23262E);
}

void mcdock_text(ULONG inst, char *buf, ULONG size) {
    Note *k = (Note *)inst;
    buf[0] = '\0';
    mp_add(buf, k->written ? PL("Notatka: ", "Note: ") : PL("Notatka: kliknij, aby pisa\346", "Note: click to write"), size);
    if (k->written) mp_add(buf, k->first, size);
}
