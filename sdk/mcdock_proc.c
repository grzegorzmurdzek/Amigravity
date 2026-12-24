#include "mcdock_proc.h"

#include <dos/dostags.h>
#include <dos/var.h>
#include <intuition/classes.h>
#include <intuition/intuition.h>
#include <libraries/mui.h>
#include <proto/dos.h>
#include <proto/exec.h>
#include <proto/intuition.h>
#include <proto/muimaster.h>
#include <proto/utility.h>

struct DosLibrary *DOSBase;
struct IntuitionBase *IntuitionBase;
struct Library *UtilityBase;
struct Library *MUIMasterBase;

BOOL mp_libs_open(void) {
    DOSBase = (struct DosLibrary *)OpenLibrary((CONST_STRPTR)"dos.library", 39);
    IntuitionBase = (struct IntuitionBase *)OpenLibrary((CONST_STRPTR)"intuition.library", 39);
    UtilityBase = OpenLibrary((CONST_STRPTR)"utility.library", 39);
    if (DOSBase && IntuitionBase && UtilityBase) return TRUE;
    mp_libs_close();
    return FALSE;
}

void mp_libs_close(void) {
    if (UtilityBase) CloseLibrary(UtilityBase);
    if (IntuitionBase) CloseLibrary((struct Library *)IntuitionBase);
    if (DOSBase) CloseLibrary((struct Library *)DOSBase);
    UtilityBase = NULL; IntuitionBase = NULL; DOSBase = NULL;
}

/* ---- the process --------------------------------------------------------- */

static void entry(void) {
    struct Task *me = FindTask(NULL);
    McProc *p = (McProc *)me->tc_UserData;

    p->run(p);
    Forbid();                    /* until this code is left: then it may be unloaded */
    p->task = NULL;
    p->alive = FALSE;
}

BOOL mp_start(McProc *p, void (*run)(McProc *p), APTR data) {
    struct TagItem t[6];
    struct Process *pr;

    if (p->alive) return FALSE;
    p->quit = p->closing = FALSE;
    p->run = run;
    p->data = data;
    p->alive = TRUE;
    t[0].ti_Tag = NP_Entry;     t[0].ti_Data = (ULONG)entry;
    t[1].ti_Tag = NP_Name;      t[1].ti_Data = (ULONG)MCDOCK_PROCESS_NAME;
    t[2].ti_Tag = NP_StackSize; t[2].ti_Data = 32768;
    t[3].ti_Tag = NP_Priority;  t[3].ti_Data = 0;
    t[4].ti_Tag = NP_WindowPtr; t[4].ti_Data = (ULONG)-1;   /* no "Please insert volume" */
    t[5].ti_Tag = TAG_DONE;     t[5].ti_Data = 0;
    Forbid();                    /* it must not run before it knows whose it is */
    pr = CreateNewProc(t);
    if (pr) {
        pr->pr_Task.tc_UserData = p;
        p->task = &pr->pr_Task;
    } else p->alive = FALSE;
    Permit();
    return (BOOL)(pr != NULL);
}

void mp_signal(McProc *p, ULONG sig) {
    Forbid();
    if (p->alive && p->task && !p->closing) Signal(p->task, sig);
    Permit();
}

void mp_end(McProc *p) {
    if (p->quit) return;         /* once is enough, and MUI 5 does not like more */
    p->quit = TRUE;
    mp_signal(p, SIGBREAKF_CTRL_C);
}

void mp_stop(McProc *p) {
    if (!p->alive) return;
    mp_end(p);
    while (p->alive) Delay(2);
}

/* ---- MUI ----------------------------------------------------------------- */

void mp_set(APTR o, ULONG tag, ULONG value) {
    struct TagItem t[2];
    t[0].ti_Tag = tag;      t[0].ti_Data = value;
    t[1].ti_Tag = TAG_DONE; t[1].ti_Data = 0;
    SetAttrsA(o, t);
}

ULONG mp_get(APTR o, ULONG tag) {
    ULONG v = 0;
    GetAttr(tag, o, &v);
    return v;
}

ULONG mp_method(APTR o, APTR msg) {
    return CallHookPkt(&OCLASS(o)->cl_Dispatcher, o, msg);
}

void mp_notify(APTR o, ULONG attr, ULONG value, APTR app, ULONG id) {
    ULONG m[7];
    m[0] = MUIM_Notify; m[1] = attr; m[2] = value; m[3] = (ULONG)app;
    m[4] = 2; m[5] = MUIM_Application_ReturnID; m[6] = id;
    mp_method(o, m);
}

void mp_dispose(McProc *p, APTR app) {
    Forbid();
    p->closing = TRUE;
    Permit();
    SetSignal(0, SIGBREAKF_CTRL_C | SIGBREAKF_CTRL_D | SIGBREAKF_CTRL_E | SIGBREAKF_CTRL_F);
    MUI_DisposeObject(app);
    p->closing = FALSE;
}

#define ASK_BUTTONS 4

static LONG ask_mui(McProc *p, const char *title, const char *text, const char *gadgets, McAskNumber *num) {
    static const char base[] = "AMIGRAVITY";
    char names[120], *name[ASK_BUTTONS], *d = names;
    struct TagItem t[ASK_BUTTONS + 6];
    APTR txt, sld = NULL, row, root, win, app;
    ULONG sigs = 0, arg[1], first = 0;
    LONG i, n = 1, k = 0, got = 0;

    name[0] = d;
    while (*gadgets && d < names + sizeof(names) - 1) {
        if (*gadgets == '|' && n < ASK_BUTTONS) { *d++ = '\0'; name[n++] = d; }
        else *d++ = *gadgets;
        gadgets++;
    }
    *d = '\0';

    t[0].ti_Tag = MUIA_Text_Contents; t[0].ti_Data = (ULONG)text;
    t[1].ti_Tag = MUIA_Frame;         t[1].ti_Data = MUIV_Frame_Text;
    t[2].ti_Tag = MUIA_Background;    t[2].ti_Data = MUII_TextBack;
    t[3].ti_Tag = MUIA_Text_PreParse; t[3].ti_Data = (ULONG)"\033c";
    t[4].ti_Tag = TAG_DONE;           t[4].ti_Data = 0;
    txt = MUI_NewObjectA(MUIC_Text, t);
    if (num) {
        t[0].ti_Tag = MUIA_Slider_Min;   t[0].ti_Data = num->min;
        t[1].ti_Tag = MUIA_Slider_Max;   t[1].ti_Data = num->max;
        t[2].ti_Tag = MUIA_Slider_Level; t[2].ti_Data = num->value;
        t[3].ti_Tag = MUIA_CycleChain;   t[3].ti_Data = 1;
        t[4].ti_Tag = MUIA_Group_Horiz;  t[4].ti_Data = TRUE;
        t[5].ti_Tag = TAG_DONE;          t[5].ti_Data = 0;
        sld = MUI_NewObjectA(MUIC_Slider, t);
    }
    t[k].ti_Tag = MUIA_Group_Horiz;    t[k++].ti_Data = TRUE;
    t[k].ti_Tag = MUIA_Group_SameSize; t[k++].ti_Data = TRUE;
    {
        APTR b[ASK_BUTTONS];
        for (i = 0; i < n; i++) {
            arg[0] = (ULONG)name[i];
            b[i] = MUI_MakeObjectA(MUIO_Button, arg);
            if (b[i]) mp_set(b[i], MUIA_CycleChain, 1);
            t[k].ti_Tag = MUIA_Group_Child; t[k++].ti_Data = (ULONG)b[i];
        }
        t[k].ti_Tag = TAG_DONE; t[k].ti_Data = 0;
        row = MUI_NewObjectA(MUIC_Group, t);

        k = 0;
        t[k].ti_Tag = MUIA_Group_Child; t[k++].ti_Data = (ULONG)txt;
        if (sld) { t[k].ti_Tag = MUIA_Group_Child; t[k++].ti_Data = (ULONG)sld; }
        t[k].ti_Tag = MUIA_Group_Child; t[k++].ti_Data = (ULONG)row;
        t[k].ti_Tag = TAG_DONE;         t[k].ti_Data = 0;
        root = MUI_NewObjectA(MUIC_Group, t);

        t[0].ti_Tag = MUIA_Window_Title;      t[0].ti_Data = (ULONG)title;
        t[1].ti_Tag = MUIA_Window_RootObject; t[1].ti_Data = (ULONG)root;
        t[2].ti_Tag = MUIA_Window_Width;      t[2].ti_Data = 280;     /* room for the title */
        t[3].ti_Tag = TAG_DONE;               t[3].ti_Data = 0;
        win = MUI_NewObjectA(MUIC_Window, t);
        /* the same base as the settings: what the user set in MUI for them holds here */
        t[0].ti_Tag = MUIA_Application_Title;  t[0].ti_Data = (ULONG)"Amigravity plugin";
        t[1].ti_Tag = MUIA_Application_Base;   t[1].ti_Data = (ULONG)base;
        t[2].ti_Tag = MUIA_Application_UseCommodities; t[2].ti_Data = FALSE;
        t[3].ti_Tag = MUIA_Application_Window; t[3].ti_Data = (ULONG)win;
        t[4].ti_Tag = TAG_DONE;                t[4].ti_Data = 0;
        app = MUI_NewObjectA(MUIC_Application, t);
        if (!app) return -1;     /* MUI has disposed of the rest */

        for (i = 0; i < n; i++) if (b[i]) mp_notify(b[i], MUIA_Pressed, FALSE, app, i + 1);
        first = (ULONG)(sld ? sld : b[n - 1]);     /* Return must not start anything */
    }
    mp_notify(win, MUIA_Window_CloseRequest, TRUE, app, n);
    mp_set(win, MUIA_Window_ActiveObject, first);
    mp_set(win, MUIA_Window_Open, TRUE);
    if (!mp_get(win, MUIA_Window_Open)) got = -1;
    while (!got && !p->quit) {
        struct MUIP_Application_NewInput ni;
        LONG id;
        ni.MethodID = MUIM_Application_NewInput;
        ni.signal = (LONGBITS *)&sigs;
        id = (LONG)mp_method(app, &ni);
        if (id >= 1 && id <= n) got = id;
        else if (id == MUIV_Application_ReturnID_Quit) got = n;
        else if (sigs && !id) sigs = Wait(sigs | SIGBREAKF_CTRL_C);
    }
    if (sld) num->value = (LONG)mp_get(sld, MUIA_Slider_Level);
    mp_set(win, MUIA_Window_Open, FALSE);
    mp_dispose(p, app);
    if (got < 0) return -1;
    return (!got || got == n) ? 0 : got;
}

static LONG ask_plain(McProc *p, const char *title, const char *text, const char *gadgets) {
    struct EasyStruct es;
    struct Window *w;
    LONG got = -2;

    es.es_StructSize = sizeof(es);
    es.es_Flags = 0;
    es.es_Title = (UBYTE *)title;
    es.es_TextFormat = (UBYTE *)"%s";
    es.es_GadgetFormat = (UBYTE *)gadgets;
    {
        ULONG args[1];
        args[0] = (ULONG)text;
        w = BuildEasyRequestArgs(NULL, &es, 0, args);
    }
    if (!w || w == (struct Window *)1) return 0;
    while (got == -2 && !p->quit) {
        Wait((1UL << w->UserPort->mp_SigBit) | SIGBREAKF_CTRL_C);
        got = SysReqHandler(w, NULL, FALSE);
    }
    FreeSysRequest(w);
    return got > 0 ? got : 0;
}

LONG mp_ask(McProc *p, const char *title, const char *text, const char *gadgets, McAskNumber *num) {
    struct Library *mui = OpenLibrary((CONST_STRPTR)"muimaster.library", 19);
    LONG r = -1;

    if (mui) {
        MUIMasterBase = mui;     /* the same for all, so it may stay after the end */
        r = ask_mui(p, title, text, gadgets, num);
        CloseLibrary(mui);
    }
    if (r < 0) {
        char plain[80], *d = plain;       /* without the underscores that mark keys */
        while (*gadgets && d < plain + sizeof(plain) - 1) {
            if (*gadgets != '_') *d++ = *gadgets;
            gadgets++;
        }
        *d = '\0';
        r = ask_plain(p, title, text, plain);
    }
    return r;
}

/* ---- texts --------------------------------------------------------------- */

ULONG mp_len(const char *s) {
    ULONG n = 0;
    while (s[n]) n++;
    return n;
}

static UBYTE low(UBYTE c) {
    return (UBYTE)(((c >= 'A' && c <= 'Z') || (c >= 0xC0 && c <= 0xDE && c != 0xD7)) ? c + 32 : c);
}

BOOL mp_same(const char *a, const char *b) {
    while (*a && low((UBYTE)*a) == low((UBYTE)*b)) { a++; b++; }
    return (BOOL)(low((UBYTE)*a) == low((UBYTE)*b));
}

void mp_add(char *to, const char *s, ULONG size) {
    ULONG n = mp_len(to);
    while (*s && n + 1 < size) to[n++] = *s++;
    if (n < size) to[n] = '\0';
}

void mp_add_num(char *to, LONG n, ULONG size) {
    char t[12], *d = t + 11;
    ULONG v = (ULONG)(n < 0 ? -n : n);
    *d = '\0';
    do { *--d = (char)('0' + v % 10); v /= 10; } while (v);
    if (n < 0) *--d = '-';
    mp_add(to, d, size);
}

void mp_add_tenths(char *to, ULONG tenths, char point, ULONG size) {
    char t[3];
    mp_add_num(to, (LONG)(tenths / 10), size);
    t[0] = point; t[1] = (char)('0' + tenths % 10); t[2] = '\0';
    mp_add(to, t, size);
}

BOOL mp_load(const char *name, char *buf, LONG size) {
    buf[0] = '\0';
    return (BOOL)(GetVar((CONST_STRPTR)name, (STRPTR)buf, size, GVF_GLOBAL_ONLY) > 0);
}

void mp_save(const char *name, const char *value) {
    SetVar((CONST_STRPTR)name, (CONST_STRPTR)value, (LONG)mp_len(value), GVF_GLOBAL_ONLY | GVF_SAVE_VAR);
}
