#include "prefs_mui.h"
#include "sysinfo.h"
#include "update.h"
#include "version.h"
#include "dock_plug.h"
#include "docks.h"
#include "mc_locale.h"
#include "amiga_rt.h"
#include "win_mgr.h"

#include <libraries/mui.h>
#include <libraries/asl.h>
#include <proto/exec.h>
#include <proto/dos.h>
#include <proto/intuition.h>
#include <proto/icon.h>
#include <workbench/workbench.h>
#include <proto/graphics.h>
#include <proto/utility.h>
#include <proto/asl.h>
#include <proto/muimaster.h>
#include <intuition/classes.h>
#include <utility/tagitem.h>

extern struct ExecBase *SysBase;
extern struct DosLibrary *DOSBase;
extern struct IntuitionBase *IntuitionBase;
extern struct GfxBase *GfxBase;
extern struct Library *UtilityBase;
extern struct Library *AslBase;
extern struct Library *MUIMasterBase;
extern struct Library *IconBase;

enum {
    RET_PREFS_DPLUG = 1900,   /* and the next MC_PREFS_DPLUGS */
    RET_PREFS_TARGET = 1990,
    RET_PREFS_SAVE = 1001,
    RET_PREFS_USE,
    RET_PREFS_CANCEL,
    RET_PREFS_PICK_WALL,
    RET_PREFS_CLEAR_WALL,
    RET_PREFS_PREVIEW,
    RET_PREFS_PRESET,
    RET_PREFS_STYLE_SAVE,
    RET_PREFS_PICK_SEP,
    RET_PREFS_QUIT,
    RET_PREFS_DEFAULTS,
    RET_PREFS_LASTSAVED,
    RET_PREFS_RESTORE,
    RET_PREFS_TEST,
    RET_PREFS_ABOUT,
    RET_PREFS_COPY,
    RET_PREFS_UPDATE,
    RET_PREFS_PICK_BAR   /* and the two after it */
};

static void mui_notify_retid(APTR src, ULONG attr, ULONG trig_val, APTR app, ULONG retid) {
    struct {
        ULONG MethodID;
        ULONG TrigAttr;
        ULONG TrigVal;
        APTR DestObj;
        ULONG FollowParams;
        ULONG p1;
        ULONG p2;
    } msg;
    msg.MethodID = MUIM_Notify;
    msg.TrigAttr = attr;
    msg.TrigVal = trig_val;
    msg.DestObj = app;
    msg.FollowParams = 2;
    msg.p1 = MUIM_Application_ReturnID;
    msg.p2 = retid;
    CallHookPkt(&OCLASS(src)->cl_Dispatcher, src, &msg);
}

/* A new selection in the list turns the page. */
static void mui_notify_page(APTR list, APTR pages) {
    struct {
        ULONG MethodID;
        ULONG TrigAttr;
        ULONG TrigVal;
        APTR DestObj;
        ULONG FollowParams;
        ULONG p1;
        ULONG p2;
        ULONG p3;
    } msg;
    msg.MethodID = MUIM_Notify;
    msg.TrigAttr = MUIA_List_Active;
    msg.TrigVal = MUIV_EveryTime;
    msg.DestObj = pages;
    msg.FollowParams = 3;
    msg.p1 = MUIM_Set;
    msg.p2 = MUIA_Group_ActivePage;
    msg.p3 = MUIV_TriggerValue;
    CallHookPkt(&OCLASS(list)->cl_Dispatcher, list, &msg);
}

static APTR make_label(const char *txt) {
    ULONG p[2];
    p[0] = (ULONG)txt;
    p[1] = MUIO_Label_SingleFrame;
    return MUI_MakeObjectA(MUIO_Label, p);
}

static APTR make_label2(const char *txt) {
    ULONG p[2];
    p[0] = (ULONG)txt;
    p[1] = MUIO_Label_DoubleFrame;
    return MUI_MakeObjectA(MUIO_Label, p);
}

static APTR make_spacer(void) {
    struct TagItem t[1];
    t[0].ti_Tag = TAG_DONE; t[0].ti_Data = 0;
    return MUI_NewObjectA(MUIC_Rectangle, t);
}

static APTR make_left_row(APTR child) {
    struct TagItem t[5];
    t[0].ti_Tag = MUIA_Group_Horiz;   t[0].ti_Data = TRUE;
    t[1].ti_Tag = MUIA_Group_Spacing; t[1].ti_Data = 4;
    t[2].ti_Tag = MUIA_Group_Child;   t[2].ti_Data = (ULONG)child;
    t[3].ti_Tag = MUIA_Group_Child;   t[3].ti_Data = (ULONG)make_spacer();
    t[4].ti_Tag = TAG_DONE;           t[4].ti_Data = 0;
    return MUI_NewObjectA(MUIC_Group, t);
}

static APTR make_button(const char *txt) {
    ULONG p[1];
    APTR b;
    p[0] = (ULONG)txt;
    b = MUI_MakeObjectA(MUIO_Button, p);
    if (b) {
        struct TagItem st[2];
        st[0].ti_Tag = MUIA_CycleChain; st[0].ti_Data = 1;
        st[1].ti_Tag = TAG_DONE;        st[1].ti_Data = 0;
        SetAttrsA(b, st);
    }
    return b;
}

static APTR make_compact_button(const char *txt) {
    APTR b = make_button(txt);
    if (b) {
        struct TagItem st[2];
        st[0].ti_Tag = MUIA_Weight; st[0].ti_Data = 0;
        st[1].ti_Tag = TAG_DONE;    st[1].ti_Data = 0;
        SetAttrsA(b, st);
    }
    return b;
}

static APTR make_check(BOOL checked) {
    ULONG cp[1];
    APTR chk;
    cp[0] = (ULONG)NULL;
    chk = MUI_MakeObjectA(MUIO_Checkmark, cp);
    if (chk) {
        struct TagItem st[3];
        st[0].ti_Tag = MUIA_Selected;   st[0].ti_Data = (ULONG)checked;
        st[1].ti_Tag = MUIA_CycleChain; st[1].ti_Data = 1;
        st[2].ti_Tag = TAG_DONE;        st[2].ti_Data = 0;
        SetAttrsA(chk, st);
    }
    return chk;
}

#define MC_MAX_PRESETS 24
static ULONG get_mui_attr(APTR obj, ULONG attr);
static void set_mui_attr(APTR obj, ULONG attr, ULONG val);

/* MUI before version 20 opens the list of a cycle button only while the mouse button
 * is held down. There a button of our own stands in for it: one click opens the list,
 * another one chooses. The cycle object stays behind it, unseen, and keeps the value,
 * so everything else works as with a plain cycle button. */
#define PICKS_MAX   30
#define PICK_ROWS   10
#define PICK_MAX    (MC_MAX_PRESETS + 1)

typedef struct McPick {
    struct Hook hook;
    APTR cyc, face;
    APTR row[PICK_MAX];
    int count;
} McPick;

static McPick g_pick[PICKS_MAX];
static int g_pick_count;

extern ULONG mc_pick_entry(void);
/* The list is about to open: the entry in use stands out. */
ULONG mc_pick_open(struct Hook *h);
ULONG mc_pick_open(struct Hook *h) {
    McPick *p = (McPick *)h;
    int now = (int)get_mui_attr(p->cyc, MUIA_Cycle_Active), i;
    for (i = 0; i < p->count; i++) {
        set_mui_attr(p->row[i], MUIA_Text_PreParse, (ULONG)(i == now ? "\33b" : ""));
    }
    return TRUE;
}

static void mui_notify_call(APTR src, ULONG attr, ULONG trig_val, APTR dest,
                            ULONG method, ULONG p1, ULONG p2, ULONG params) {
    ULONG msg[8];
    msg[0] = MUIM_Notify;
    msg[1] = attr;
    msg[2] = trig_val;
    msg[3] = (ULONG)dest;
    msg[4] = params + 1;
    msg[5] = method;
    msg[6] = p1;
    msg[7] = p2;
    CallHookPkt(&OCLASS(src)->cl_Dispatcher, src, msg);
}

static APTR make_pick_face(McPick *p, const char *const *entries, ULONG active) {
    struct TagItem t[PICK_MAX + PICK_ROWS + 6];
    APTR name, sign, btn, list, none, pop;
    int i, k, cols, rows;

    for (i = 0; entries[i] && i < PICK_MAX; i++) {
        t[0].ti_Tag = MUIA_Text_Contents; t[0].ti_Data = (ULONG)entries[i];
        t[1].ti_Tag = MUIA_InputMode;     t[1].ti_Data = MUIV_InputMode_RelVerify;
        t[2].ti_Tag = MUIA_InnerLeft;     t[2].ti_Data = 6;
        t[3].ti_Tag = MUIA_InnerRight;    t[3].ti_Data = 6;
        t[4].ti_Tag = MUIA_InnerTop;      t[4].ti_Data = 2;
        t[5].ti_Tag = MUIA_InnerBottom;   t[5].ti_Data = 2;
        t[6].ti_Tag = MUIA_CycleChain;    t[6].ti_Data = 1;
        t[7].ti_Tag = TAG_DONE;           t[7].ti_Data = 0;
        p->row[i] = MUI_NewObjectA(MUIC_Text, t);
        if (!p->row[i]) break;
    }
    p->count = i;
    k = 0;
    t[k].ti_Tag = MUIA_Frame;            t[k++].ti_Data = MUIV_Frame_Group;
    t[k].ti_Tag = MUIA_Background;       t[k++].ti_Data = MUII_PopupBack;
    t[k].ti_Tag = MUIA_Group_Spacing;    t[k++].ti_Data = 0;
    /* a long list still has to fit a low screen: it goes on in the next column */
    cols = (p->count + PICK_ROWS - 1) / PICK_ROWS;
    if (cols < 1) cols = 1;
    rows = (p->count + cols - 1) / cols;
    t[k].ti_Tag = MUIA_Group_Columns;    t[k++].ti_Data = (ULONG)cols;
    for (i = 0; i < rows * cols; i++) {
        int at = (i % cols) * rows + i / cols;
        t[k].ti_Tag = MUIA_Group_Child;
        t[k++].ti_Data = (ULONG)(at < p->count ? p->row[at] : make_spacer());
    }
    t[k].ti_Tag = TAG_DONE;              t[k].ti_Data = 0;
    list = MUI_NewObjectA(MUIC_Group, t);

    /* it looks like a cycle button, with the sign of a list in place of the arrow */
    t[0].ti_Tag = MUIA_Text_Contents;    t[0].ti_Data = (ULONG)entries[active < (ULONG)p->count ? active : 0];
    t[1].ti_Tag = MUIA_Text_PreParse;    t[1].ti_Data = (ULONG)"\33c";
    t[2].ti_Tag = MUIA_Text_SetMin;      t[2].ti_Data = FALSE;
    t[3].ti_Tag = MUIA_Font;             t[3].ti_Data = MUIV_Font_Button;
    t[4].ti_Tag = TAG_DONE;              t[4].ti_Data = 0;
    name = MUI_NewObjectA(MUIC_Text, t);
    t[0].ti_Tag = MUIA_Image_Spec;       t[0].ti_Data = MUII_PopUp;
    t[1].ti_Tag = MUIA_Image_FreeVert;   t[1].ti_Data = TRUE;
    t[2].ti_Tag = TAG_DONE;              t[2].ti_Data = 0;
    sign = MUI_NewObjectA(MUIC_Image, t);
    btn = NULL;
    if (name && sign) {
        k = 0;
        t[k].ti_Tag = MUIA_Group_Horiz;      t[k++].ti_Data = TRUE;
        t[k].ti_Tag = MUIA_Group_Spacing;    t[k++].ti_Data = 4;
        t[k].ti_Tag = MUIA_Frame;            t[k++].ti_Data = MUIV_Frame_Button;
        t[k].ti_Tag = MUIA_Background;       t[k++].ti_Data = MUII_ButtonBack;
        t[k].ti_Tag = MUIA_InputMode;        t[k++].ti_Data = MUIV_InputMode_RelVerify;
        t[k].ti_Tag = MUIA_CycleChain;       t[k++].ti_Data = 1;
        t[k].ti_Tag = MUIA_Group_Child;      t[k++].ti_Data = (ULONG)sign;
        t[k].ti_Tag = MUIA_Group_Child;      t[k++].ti_Data = (ULONG)name;
        t[k].ti_Tag = TAG_DONE;              t[k].ti_Data = 0;
        btn = MUI_NewObjectA(MUIC_Group, t);
    }

    /* a popup object wants a string gadget next to its button */
    t[0].ti_Tag = MUIA_FixWidth;         t[0].ti_Data = 1;
    t[1].ti_Tag = MUIA_HorizWeight;      t[1].ti_Data = 0;
    t[2].ti_Tag = TAG_DONE;              t[2].ti_Data = 0;
    none = MUI_NewObjectA(MUIC_Rectangle, t);

    p->hook.h_Entry = (ULONG (*)(void))mc_pick_entry;
    k = 0;
    t[k].ti_Tag = MUIA_Group_Spacing;        t[k++].ti_Data = 0;
    t[k].ti_Tag = MUIA_Popstring_String;     t[k++].ti_Data = (ULONG)none;
    t[k].ti_Tag = MUIA_Popstring_Button;     t[k++].ti_Data = (ULONG)btn;
    t[k].ti_Tag = MUIA_Popobject_Object;     t[k++].ti_Data = (ULONG)list;
    t[k].ti_Tag = MUIA_Popobject_StrObjHook; t[k++].ti_Data = (ULONG)&p->hook;
    t[k].ti_Tag = TAG_DONE;                  t[k].ti_Data = 0;
    pop = (btn && list && none) ? MUI_NewObjectA(MUIC_Popobject, t) : NULL;
    if (!pop) return NULL;

    for (i = 0; i < p->count; i++) {
        mui_notify_call(p->row[i], MUIA_Pressed, FALSE, p->cyc, MUIM_Set, MUIA_Cycle_Active, (ULONG)i, 2);
        mui_notify_call(p->row[i], MUIA_Pressed, FALSE, pop, MUIM_Popstring_Close, TRUE, 0, 1);
        mui_notify_call(p->cyc, MUIA_Cycle_Active, (ULONG)i, name, MUIM_Set, MUIA_Text_Contents, (ULONG)entries[i], 2);
    }

    /* the cycle button on a page nobody turns to: it gives the width, too */
    t[0].ti_Tag = MUIA_Group_PageMode;       t[0].ti_Data = TRUE;
    t[1].ti_Tag = MUIA_Group_Child;          t[1].ti_Data = (ULONG)pop;
    t[2].ti_Tag = MUIA_Group_Child;          t[2].ti_Data = (ULONG)p->cyc;
    t[3].ti_Tag = TAG_DONE;                  t[3].ti_Data = 0;
    return MUI_NewObjectA(MUIC_Group, t);
}

/* What goes into the window for a cycle button. */
static APTR cyc_face(APTR cyc) {
    int i;
    for (i = 0; i < g_pick_count; i++) {
        if (g_pick[i].cyc == cyc && g_pick[i].face) return g_pick[i].face;
    }
    return cyc;
}

static APTR make_cycle(const char *const *entries, ULONG active) {
    struct TagItem tags[5];
    APTR cyc;
    tags[0].ti_Tag = MUIA_Cycle_Entries; tags[0].ti_Data = (ULONG)entries;
    tags[1].ti_Tag = MUIA_Cycle_Active;  tags[1].ti_Data = active;
    tags[2].ti_Tag = MUIA_Font;          tags[2].ti_Data = MUIV_Font_Button;
    tags[3].ti_Tag = MUIA_CycleChain;    tags[3].ti_Data = 1;
    tags[4].ti_Tag = TAG_DONE;           tags[4].ti_Data = 0;
    cyc = MUI_NewObjectA(MUIC_Cycle, tags);
    if (cyc && MUIMasterBase->lib_Version < 20 && g_pick_count < PICKS_MAX) {
        McPick *p = &g_pick[g_pick_count++];
        memset(p, 0, sizeof(*p));
        p->cyc = cyc;
        p->face = make_pick_face(p, entries, active);
    }
    return cyc;
}

static APTR make_slider(LONG minv, LONG maxv, LONG val) {
    struct TagItem tags[5];
    tags[0].ti_Tag = MUIA_Slider_Min;   tags[0].ti_Data = (ULONG)minv;
    tags[1].ti_Tag = MUIA_Slider_Max;   tags[1].ti_Data = (ULONG)maxv;
    tags[2].ti_Tag = MUIA_Slider_Level; tags[2].ti_Data = (ULONG)val;
    tags[3].ti_Tag = MUIA_CycleChain;   tags[3].ti_Data = 1;
    tags[4].ti_Tag = TAG_DONE;          tags[4].ti_Data = 0;
    return MUI_NewObjectA(MUIC_Slider, tags);
}

static APTR make_string(const char *contents, LONG maxlen) {
    struct TagItem tags[5];
    tags[0].ti_Tag = MUIA_Frame;           tags[0].ti_Data = MUIV_Frame_String;
    tags[1].ti_Tag = MUIA_String_MaxLen;   tags[1].ti_Data = (ULONG)maxlen;
    tags[2].ti_Tag = MUIA_String_Contents; tags[2].ti_Data = (ULONG)contents;
    tags[3].ti_Tag = MUIA_CycleChain;      tags[3].ti_Data = 1;
    tags[4].ti_Tag = TAG_DONE;             tags[4].ti_Data = 0;
    return MUI_NewObjectA(MUIC_String, tags);
}

static APTR make_poppen(const char *title) {
    struct TagItem pt[4];
    pt[0].ti_Tag = MUIA_Window_Title; pt[0].ti_Data = (ULONG)title;
    pt[1].ti_Tag = MUIA_CycleChain;   pt[1].ti_Data = 1;
    pt[2].ti_Tag = MUIA_FixWidth;     pt[2].ti_Data = 42;
    pt[3].ti_Tag = TAG_DONE;          pt[3].ti_Data = 0;
    return MUI_NewObjectA(MUIC_Poppen, pt);
}

static void set_poppen_rgb(APTR obj, UBYTE r, UBYTE g, UBYTE b) {
    struct MUIP_Pendisplay_SetRGB srgb;
    if (!obj) return;
    srgb.MethodID = MUIM_Pendisplay_SetRGB;
    srgb.red   = (ULONG)r * 0x01010101UL;
    srgb.green = (ULONG)g * 0x01010101UL;
    srgb.blue  = (ULONG)b * 0x01010101UL;
    CallHookPkt(&OCLASS(obj)->cl_Dispatcher, obj, &srgb);
}

static ULONG get_mui_attr(APTR obj, ULONG attr) {
    ULONG v = 0;
    if (obj) GetAttr(attr, obj, &v);
    return v;
}

static void read_poppen_rgb(APTR obj, struct Window *w, UBYTE *r, UBYTE *g, UBYTE *b) {
    LONG pen;
    ULONG rgb[3];
    if (!obj || !w || !w->WScreen || !w->WScreen->ViewPort.ColorMap) return;
    pen = (LONG)get_mui_attr(obj, MUIA_Pendisplay_Pen);
    if (pen >= 0) {
        GetRGB32(w->WScreen->ViewPort.ColorMap, MUIPEN(pen), 1, rgb);
        *r = (UBYTE)(rgb[0] >> 24);
        *g = (UBYTE)(rgb[1] >> 24);
        *b = (UBYTE)(rgb[2] >> 24);
    }
}

void prefs_mui_init(McPrefsMui *pm, McConfig *cfg) {
    memset(pm, 0, sizeof(*pm));
    pm->live_cfg = cfg;
    pm->main_cfg = cfg;
}

void prefs_mui_shutdown(McPrefsMui *pm) {
    prefs_mui_close(pm);
}

static ULONG icon_size_to_idx(UWORD sz) {
    if (sz <= 28) return 0;
    if (sz >= 42) return 2;
    return 1;
}

static UWORD idx_to_icon_size(ULONG idx) {
    if (idx == 0) return 24;
    if (idx == 2) return 48;
    return 36;
}

static const UWORD g_dk_sizes[5] = { 20, 24, 32, 48, 64 };

/* Objects an extra Dock's window leaves out. Their values are still read, so
 * they exist, and are disposed of together with the window. */
static APTR g_left_out[32];
static int g_left_count;

static void leave_out(APTR obj) {
    if (obj && g_left_count < 32) g_left_out[g_left_count++] = obj;
}

static void add_child(struct TagItem *t, int *k, APTR obj, BOOL show) {
    if (!show) {
        leave_out(cyc_face(obj));
        return;
    }
    t[*k].ti_Tag = MUIA_Group_Child;
    t[(*k)++].ti_Data = (ULONG)cyc_face(obj);
}

static BOOL pick_asl_file(struct Window *win, struct Screen *scr, const char *title,
                          const char *initial_path, BOOL reject_icons, const char *pattern,
                          char *out_path, ULONG max_len) {
    struct FileRequester *req;
    char dir[160];
    const char *file = "";
    struct TagItem tags[9];
    int k = 0;
    LONG i, split = -1;
    BOOL ok = FALSE;

    if (!out_path || max_len < 2) return FALSE;
    if (!AslBase) {
        AslBase = OpenLibrary((CONST_STRPTR)"asl.library", 37);
    }
    if (!AslBase) return FALSE;

    dir[0] = '\0';
    if (initial_path && initial_path[0]) {
        LONG len = (LONG)rt_strlen(initial_path);
        for (i = len - 1; i >= 0; i--) {
            if (initial_path[i] == '/' || initial_path[i] == ':') {
                split = i;
                break;
            }
        }
        if (split >= 0) {
            LONG dlen = (initial_path[split] == ':') ? (split + 1) : split;
            if (dlen >= (LONG)sizeof(dir)) dlen = (LONG)sizeof(dir) - 1;
            memcpy(dir, initial_path, (ULONG)dlen);
            dir[dlen] = '\0';
            file = initial_path + split + 1;
        } else {
            file = initial_path;
        }
    }

    if (win) {
        tags[k].ti_Tag = ASLFR_Window; tags[k++].ti_Data = (ULONG)win;
    } else if (scr) {
        tags[k].ti_Tag = ASLFR_Screen; tags[k++].ti_Data = (ULONG)scr;
    }
    tags[k].ti_Tag = ASLFR_TitleText;      tags[k++].ti_Data = (ULONG)(title ? title : "Wybierz plik");
    tags[k].ti_Tag = ASLFR_InitialDrawer;  tags[k++].ti_Data = (ULONG)dir;
    tags[k].ti_Tag = ASLFR_InitialFile;    tags[k++].ti_Data = (ULONG)file;
    tags[k].ti_Tag = ASLFR_RejectIcons;    tags[k++].ti_Data = (ULONG)reject_icons;
    if (pattern && pattern[0]) {
        tags[k].ti_Tag = ASLFR_DoPatterns;     tags[k++].ti_Data = TRUE;
        tags[k].ti_Tag = ASLFR_InitialPattern; tags[k++].ti_Data = (ULONG)pattern;
    }
    tags[k].ti_Tag = TAG_DONE; tags[k++].ti_Data = 0;

    req = (struct FileRequester *)AllocAslRequest(ASL_FileRequest, tags);
    if (!req) return FALSE;

    if (AslRequest(req, NULL)) {
        char full[160];
        if (req->fr_Drawer && req->fr_Drawer[0]) {
            rt_strncpy(full, (const char *)req->fr_Drawer, sizeof(full));
            if (req->fr_File && req->fr_File[0]) {
                AddPart((STRPTR)full, (CONST_STRPTR)req->fr_File, sizeof(full));
            }
        } else if (req->fr_File) {
            rt_strncpy(full, (const char *)req->fr_File, sizeof(full));
        } else {
            full[0] = '\0';
        }
        if (full[0]) {
            rt_strncpy(out_path, full, max_len);
            ok = TRUE;
        }
    }
    FreeAslRequest(req);
    return ok;
}

static BOOL g_app_exists;
static APTR g_app, g_app_win;

BOOL prefs_mui_app_exists(void) {
    return g_app_exists;
}

LONG mc_easy_request(struct EasyStruct *es, APTR args) {
    if (g_app_exists) {
        return MUI_RequestA(g_app, g_app_win, 0, (char *)es->es_Title,
                            (char *)es->es_GadgetFormat, (char *)es->es_TextFormat, args);
    }
    return EasyRequestArgs(NULL, es, NULL, args);
}

BOOL prefs_mui_pick_file(struct Screen *scr, const char *title, const char *initial_path,
                         BOOL reject_icons, const char *pattern,
                         char *out_path, ULONG max_len) {
    return pick_asl_file(NULL, scr, title, initial_path, reject_icons, pattern, out_path, max_len);
}

/* ---- the settings window of a group (SubDock) --------------------------- */

#define RET_GRP_ICON   2101
#define RET_GRP_ADD    2102
#define RET_GRP_REMOVE 2103
#define RET_GRP_UP     2104
#define RET_GRP_DOWN   2105
#define RET_GRP_SELECT 2106
#define RET_GRP_TINT   2107
#define RET_GRP_WALL   2108

static void set_mui_attr(APTR obj, ULONG attr, ULONG val) {
    struct TagItem t[2];
    if (!obj) return;
    t[0].ti_Tag = attr;     t[0].ti_Data = val;
    t[1].ti_Tag = TAG_DONE; t[1].ti_Data = 0;
    SetAttrsA(obj, t);
}

static char *lst_entry(APTR lst, LONG pos) {
    struct MUIP_List_GetEntry m;
    APTR e = NULL;
    m.MethodID = MUIM_List_GetEntry;
    m.pos = pos;
    m.entry = &e;
    CallHookPkt(&OCLASS(lst)->cl_Dispatcher, lst, &m);
    return (char *)e;
}

static void lst_append(APTR lst, char *entry) {
    struct MUIP_List_InsertSingle m;
    m.MethodID = MUIM_List_InsertSingle;
    m.entry = entry;
    m.pos = MUIV_List_Insert_Bottom;
    CallHookPkt(&OCLASS(lst)->cl_Dispatcher, lst, &m);
}

static void lst_remove(APTR lst, LONG pos) {
    struct MUIP_List_Remove m;
    m.MethodID = MUIM_List_Remove;
    m.pos = pos;
    CallHookPkt(&OCLASS(lst)->cl_Dispatcher, lst, &m);
}

static void lst_exchange(APTR lst, LONG a, LONG b) {
    struct MUIP_List_Exchange m;
    m.MethodID = MUIM_List_Exchange;
    m.pos1 = a;
    m.pos2 = b;
    CallHookPkt(&OCLASS(lst)->cl_Dispatcher, lst, &m);
}

/* Trims blanks at both ends and an ".info" at the end. */
static void copy_trimmed(char *dst, const char *src, ULONG max_len) {
    ULONG n;
    while (*src == ' ') src++;
    rt_strncpy(dst, src, max_len);
    n = rt_strlen(dst);
    while (n > 0 && dst[n - 1] == ' ') dst[--n] = '\0';
    if (n > 5 && rt_stricmp(dst + n - 5, ".info") == 0) dst[n - 5] = '\0';
}

static APTR make_framed_group(const char *title, BOOL horiz, UWORD columns, const APTR *kids, int n) {
    struct TagItem t[18];
    int i, k = 0;
    t[k].ti_Tag = MUIA_Frame;      t[k++].ti_Data = MUIV_Frame_Group;
    t[k].ti_Tag = MUIA_FrameTitle; t[k++].ti_Data = (ULONG)title;
    t[k].ti_Tag = MUIA_Background; t[k++].ti_Data = MUII_GroupBack;
    if (horiz) { t[k].ti_Tag = MUIA_Group_Horiz; t[k++].ti_Data = TRUE; }
    if (columns) { t[k].ti_Tag = MUIA_Group_Columns; t[k++].ti_Data = columns; }
    for (i = 0; i < n && k < 17; i++) { t[k].ti_Tag = MUIA_Group_Child; t[k++].ti_Data = (ULONG)kids[i]; }
    t[k].ti_Tag = TAG_DONE; t[k].ti_Data = 0;
    return MUI_NewObjectA(MUIC_Group, t);
}

static APTR make_plain_group(BOOL horiz, BOOL same, UWORD weight, const APTR *kids, int n) {
    struct TagItem t[14];
    int i, k = 0;
    t[k].ti_Tag = MUIA_Group_Horiz;   t[k++].ti_Data = (ULONG)horiz;
    t[k].ti_Tag = MUIA_Group_Spacing; t[k++].ti_Data = 4;
    t[k].ti_Tag = MUIA_Weight;        t[k++].ti_Data = weight;
    if (same) { t[k].ti_Tag = MUIA_Group_SameWidth; t[k++].ti_Data = TRUE; }
    for (i = 0; i < n && k < 13; i++) { t[k].ti_Tag = MUIA_Group_Child; t[k++].ti_Data = (ULONG)kids[i]; }
    t[k].ti_Tag = TAG_DONE; t[k].ti_Data = 0;
    return MUI_NewObjectA(MUIC_Group, t);
}

/* "About": over the open preferences, or a window of its own, or without MUI
 * the system's requester. */
void prefs_mui_about(void) {
    char text[420], gads[96];
    BOOL mui;
    APTR txt;
    APTR a[2], btn, upd, win, app = NULL;
    BOOL check = FALSE, stop = FALSE;

    if (!UtilityBase) UtilityBase = OpenLibrary((CONST_STRPTR)"utility.library", 37);
    if (!MUIMasterBase) MUIMasterBase = OpenLibrary((CONST_STRPTR)MUIMASTER_NAME, MUIMASTER_VMIN);
    mui = (BOOL)(MUIMasterBase && UtilityBase);

    rt_strncpy(text, mui ? "\033c\033b" : "", sizeof(text));
    rt_strcat_safe(text, "Amigravity " MC_VERSION, sizeof(text));
    rt_strcat_safe(text, mui ? "\033n\n" : "\n", sizeof(text));
    rt_strcat_safe(text, MC_DATE "\n\n", sizeof(text));
    rt_strcat_safe(text, mc_str(MC_MSG_ABOUT_WHAT), sizeof(text));
    rt_strcat_safe(text, "\n\n", sizeof(text));
    rt_strcat_safe(text, mc_str(MC_MSG_ABOUT_AUTHOR), sizeof(text));
    rt_strcat_safe(text, " " MC_AUTHOR "\n", sizeof(text));
    rt_strcat_safe(text, mc_str(MC_MSG_ABOUT_LICENCE), sizeof(text));
    rt_strcat_safe(text, " MIT\n", sizeof(text));
    rt_strcat_safe(text, mc_str(MC_MSG_ABOUT_PAGE), sizeof(text));
    rt_strcat_safe(text, " " MC_PAGE, sizeof(text));

    if (mui && !g_app_exists) {
        struct TagItem t[6];
        t[0].ti_Tag = MUIA_Frame;         t[0].ti_Data = MUIV_Frame_Text;
        t[1].ti_Tag = MUIA_Background;    t[1].ti_Data = MUII_TextBack;
        t[2].ti_Tag = MUIA_InnerLeft;     t[2].ti_Data = 16;
        t[3].ti_Tag = MUIA_InnerRight;    t[3].ti_Data = 16;
        t[4].ti_Tag = MUIA_Text_Contents; t[4].ti_Data = (ULONG)text;
        t[5].ti_Tag = TAG_DONE;           t[5].ti_Data = 0;
        txt = MUI_NewObjectA(MUIC_Text, t);
        btn = make_button(mc_str(MC_MSG_BTN_OK));
        a[0] = upd = make_button(mc_str(MC_MSG_UPD_CHECK));
        a[1] = btn;
        a[1] = make_plain_group(TRUE, FALSE, 100, a, 2);
        a[0] = txt;
        t[0].ti_Tag = MUIA_Window_Title;      t[0].ti_Data = (ULONG)"Amigravity";
        t[1].ti_Tag = MUIA_Window_ID;         t[1].ti_Data = 0x4D434142UL;
        t[2].ti_Tag = MUIA_Window_RootObject; t[2].ti_Data = (ULONG)make_plain_group(FALSE, FALSE, 100, a, 2);
        t[3].ti_Tag = TAG_DONE;               t[3].ti_Data = 0;
        win = MUI_NewObjectA(MUIC_Window, t);
        t[0].ti_Tag = MUIA_Application_Title;  t[0].ti_Data = (ULONG)"Amigravity Prefs";
        t[1].ti_Tag = MUIA_Application_Base;   t[1].ti_Data = (ULONG)"MCABOUT";
        t[2].ti_Tag = MUIA_Application_Window; t[2].ti_Data = (ULONG)win;
        app = MUI_NewObjectA(MUIC_Application, t);
        if (app && win) {
            mui_notify_retid(win, MUIA_Window_CloseRequest, TRUE, app, RET_PREFS_CANCEL);
            mui_notify_retid(btn, MUIA_Pressed, FALSE, app, RET_PREFS_CANCEL);
            mui_notify_retid(upd, MUIA_Pressed, FALSE, app, RET_PREFS_UPDATE);
            set_mui_attr(win, MUIA_Window_ActiveObject, (ULONG)btn);
            set_mui_attr(win, MUIA_Window_Open, TRUE);
        }
        if (app && win && get_mui_attr(win, MUIA_Window_Open)) {
            ULONG sigs = 0;
            struct MUIP_Application_NewInput ni;
            ni.MethodID = MUIM_Application_NewInput;
            ni.signal = (LONGBITS *)&sigs;
            for (;;) {
                ULONG ret = CallHookPkt(&OCLASS(app)->cl_Dispatcher, app, &ni);
                if (ret == RET_PREFS_CANCEL || ret == (ULONG)MUIV_Application_ReturnID_Quit) break;
                if (ret == RET_PREFS_UPDATE) { check = TRUE; break; }
                if (ret) {
                    sigs = 0;
                } else if (sigs) {
                    sigs = Wait(sigs | SIGBREAKF_CTRL_C);
                    if (sigs & SIGBREAKF_CTRL_C) {
                        stop = TRUE;
                        break;
                    }
                } else {
                    Delay(1);
                }
            }
            set_mui_attr(win, MUIA_Window_Open, FALSE);
        }
        if (app) MUI_DisposeObject(app);
    } else {
        struct EasyStruct es;
        es.es_StructSize = sizeof(es);
        es.es_Flags = 0;
        es.es_Title = (UBYTE *)"Amigravity";
        es.es_TextFormat = (UBYTE *)text;
        rt_strncpy(gads, mc_str(MC_MSG_UPD_CHECK), sizeof(gads));
        rt_strcat_safe(gads, "|", sizeof(gads));
        rt_strcat_safe(gads, mc_str(MC_MSG_BTN_OK), sizeof(gads));
        es.es_GadgetFormat = (UBYTE *)gads;
        check = (BOOL)(mc_easy_request(&es, NULL) == 1);
    }
    /* The break was for the Dock. Only now: MUI 5 must not get one while it disposes. */
    if (stop) SetSignal(SIGBREAKF_CTRL_C, SIGBREAKF_CTRL_C);
    if (check) update_check();
}

BOOL prefs_mui_edit_group(struct Screen *scr, McSubDock *sd) {
    static const char *bg_entries[7];
    char title[96];
    char (*pool)[160];          /* what the list shows points in here */
    APTR str_name, str_icon, btn_icon, lst, lv, btn_add, btn_rem, btn_up, btn_down;
    APTR cyc_bg, sld_op, pop_col, str_wall, btn_wall;
    APTR btn_ok, btn_cancel, left, root, win, app;
    APTR a[10];
    BOOL accepted = FALSE;
    int i;

    if (!sd) return FALSE;
    if (!UtilityBase) UtilityBase = OpenLibrary((CONST_STRPTR)"utility.library", 37);
    if (!MUIMasterBase) MUIMasterBase = OpenLibrary((CONST_STRPTR)MUIMASTER_NAME, MUIMASTER_VMIN);
    if (!MUIMasterBase || !UtilityBase) return FALSE;
    pool = (char (*)[160])AllocVec(sizeof(sd->items), MEMF_PUBLIC | MEMF_CLEAR);
    if (!pool) return FALSE;

    g_pick_count = 0;
    bg_entries[0] = mc_str(MC_MSG_SUBBG_INHERIT);
    bg_entries[1] = mc_str(MC_MSG_BG_TRANS);
    bg_entries[2] = mc_str(MC_MSG_BG_GRAY);
    bg_entries[3] = mc_str(MC_MSG_BG_DARK);
    bg_entries[4] = mc_str(MC_MSG_BG_CUSTOM);
    bg_entries[5] = mc_str(MC_MSG_BG_WALLPAPER);
    bg_entries[6] = NULL;

    rt_strncpy(title, mc_str(MC_MSG_DLG_GROUP_TITLE), sizeof(title));
    rt_strcat_safe(title, ": ", sizeof(title));
    rt_strcat_safe(title, sd->name, sizeof(title));

    /* name and icon */
    str_name = make_string(sd->name, (LONG)sizeof(sd->name));
    str_icon = make_string(sd->icon_path, (LONG)sizeof(sd->icon_path));
    btn_icon = make_compact_button("...");
    a[0] = str_icon; a[1] = btn_icon;
    a[3] = make_plain_group(TRUE, FALSE, 100, a, 2);
    a[0] = make_label2(mc_str(MC_MSG_DLG_RENAME_LBL)); a[1] = str_name;
    a[2] = make_label2(mc_str(MC_MSG_IT_ICON));
    left = make_framed_group(mc_str(MC_MSG_GRP_GROUP), FALSE, 2, a, 4);

    /* background */
    cyc_bg   = make_cycle(bg_entries, (sd->bg_mode <= MC_SUBBG_WALLPAPER) ? (ULONG)sd->bg_mode : 0UL);
    sld_op   = make_slider(0, 100, (sd->bg_opacity <= 100) ? (LONG)sd->bg_opacity : 60L);
    pop_col  = make_poppen(mc_str(MC_MSG_POP_COLOR_BG));
    str_wall = make_string(sd->bg_image, (LONG)sizeof(sd->bg_image));
    btn_wall = make_compact_button("...");
    a[0] = str_wall; a[1] = btn_wall;
    a[7] = make_plain_group(TRUE, FALSE, 100, a, 2);
    a[0] = make_label2(mc_str(MC_MSG_LBL_BG_TYPE));    a[1] = cyc_face(cyc_bg);
    a[2] = make_label2(mc_str(MC_MSG_LBL_OPACITY));    a[3] = sld_op;
    a[4] = make_label(mc_str(MC_MSG_LBL_GLASS_COLOR)); a[5] = make_left_row(pop_col);
    a[6] = make_label2(mc_str(MC_MSG_LBL_WALLPAPER));
    a[1] = make_framed_group(mc_str(MC_MSG_GRP_GROUP_BG), FALSE, 2, a, 8);
    a[0] = left;
    a[2] = make_spacer();
    left = make_plain_group(FALSE, FALSE, 100, a, 3);

    /* what is in it */
    {
        struct TagItem t[5];
        t[0].ti_Tag = MUIA_Frame;             t[0].ti_Data = MUIV_Frame_InputList;
        t[1].ti_Tag = MUIA_List_DragSortable; t[1].ti_Data = TRUE;
        t[2].ti_Tag = TAG_DONE;               t[2].ti_Data = 0;
        lst = MUI_NewObjectA(MUIC_List, t);
        t[0].ti_Tag = MUIA_Listview_List;     t[0].ti_Data = (ULONG)lst;
        t[1].ti_Tag = MUIA_Listview_DragType; t[1].ti_Data = MUIV_Listview_DragType_Immediate;
        t[2].ti_Tag = MUIA_CycleChain;        t[2].ti_Data = 1;
        t[3].ti_Tag = TAG_DONE;               t[3].ti_Data = 0;
        lv = MUI_NewObjectA(MUIC_Listview, t);
    }
    btn_add  = make_button(mc_str(MC_MSG_BTN_ADD));
    btn_rem  = make_button(mc_str(MC_MSG_BTN_REMOVE));
    btn_up   = make_button(mc_str(MC_MSG_BTN_UP));
    btn_down = make_button(mc_str(MC_MSG_BTN_DOWN));
    a[0] = btn_add; a[1] = btn_rem; a[2] = btn_up; a[3] = btn_down; a[4] = make_spacer();
    a[1] = make_plain_group(FALSE, FALSE, 0, a, 5);
    a[0] = lv;
    a[1] = make_framed_group(mc_str(MC_MSG_GRP_CONTENTS), TRUE, 0, a, 2);
    a[0] = left;
    a[0] = make_plain_group(TRUE, FALSE, 100, a, 2);

    btn_ok     = make_button(mc_str(MC_MSG_BTN_OK));
    btn_cancel = make_button(mc_str(MC_MSG_BTN_CANCEL));
    a[2] = btn_ok; a[3] = btn_cancel;
    a[1] = make_plain_group(TRUE, TRUE, 100, &a[2], 2);
    root = make_plain_group(FALSE, FALSE, 100, a, 2);
    {
        struct TagItem wt[7];
        int k = 0;
        wt[k].ti_Tag = MUIA_Window_Title;      wt[k++].ti_Data = (ULONG)title;
        wt[k].ti_Tag = MUIA_Window_ID;         wt[k++].ti_Data = 0x4D434752UL;
        wt[k].ti_Tag = MUIA_Window_Width;      wt[k++].ti_Data = 600;
        if (scr) { wt[k].ti_Tag = MUIA_Window_Screen; wt[k++].ti_Data = (ULONG)scr; }
        wt[k].ti_Tag = MUIA_Window_RootObject; wt[k++].ti_Data = (ULONG)root;
        wt[k].ti_Tag = TAG_DONE;               wt[k].ti_Data = 0;
        win = MUI_NewObjectA(MUIC_Window, wt);
    }
    {
        struct TagItem at[4];
        at[0].ti_Tag = MUIA_Application_Title;  at[0].ti_Data = (ULONG)"Amigravity Prefs";
        at[1].ti_Tag = MUIA_Application_Base;   at[1].ti_Data = (ULONG)"MCGROUP";
        at[2].ti_Tag = MUIA_Application_Window; at[2].ti_Data = (ULONG)win;
        at[3].ti_Tag = TAG_DONE;                at[3].ti_Data = 0;
        app = MUI_NewObjectA(MUIC_Application, at);
    }
    if (!app || !win) {
        if (app) MUI_DisposeObject(app);
        FreeVec(pool);
        return FALSE;
    }

    for (i = 0; i < sd->count; i++) {
        rt_strncpy(pool[i], sd->items[i], sizeof(pool[i]));
        lst_append(lst, pool[i]);
    }
    if (sd->count > 0) set_mui_attr(lst, MUIA_List_Active, 0);
    set_poppen_rgb(pop_col, sd->bg_r, sd->bg_g, sd->bg_b);

    mui_notify_retid(win, MUIA_Window_CloseRequest, TRUE, app, RET_PREFS_CANCEL);
    mui_notify_retid(btn_ok, MUIA_Pressed, FALSE, app, RET_PREFS_USE);
    mui_notify_retid(btn_cancel, MUIA_Pressed, FALSE, app, RET_PREFS_CANCEL);
    mui_notify_retid(btn_icon, MUIA_Pressed, FALSE, app, RET_GRP_ICON);
    mui_notify_retid(btn_wall, MUIA_Pressed, FALSE, app, RET_PREFS_PICK_WALL);
    mui_notify_retid(btn_add, MUIA_Pressed, FALSE, app, RET_GRP_ADD);
    mui_notify_retid(btn_rem, MUIA_Pressed, FALSE, app, RET_GRP_REMOVE);
    mui_notify_retid(btn_up, MUIA_Pressed, FALSE, app, RET_GRP_UP);
    mui_notify_retid(btn_down, MUIA_Pressed, FALSE, app, RET_GRP_DOWN);
    mui_notify_retid(lst, MUIA_List_Active, MUIV_EveryTime, app, RET_GRP_SELECT);
    mui_notify_retid(sld_op, MUIA_Slider_Level, MUIV_EveryTime, app, RET_GRP_TINT);
    mui_notify_retid(pop_col, MUIA_Pendisplay_RGBcolor, MUIV_EveryTime, app, RET_GRP_TINT);
    mui_notify_retid(str_wall, MUIA_String_Acknowledge, MUIV_EveryTime, app, RET_GRP_WALL);

    set_mui_attr(win, MUIA_Window_Open, TRUE);
    if (get_mui_attr(win, MUIA_Window_Open)) {
        ULONG sigs = 0;
        struct MUIP_Application_NewInput ni;
        ULONG ret = RET_GRP_SELECT;    /* the buttons fit the list from the start */
        ni.MethodID = MUIM_Application_NewInput;
        ni.signal = (LONGBITS *)&sigs;

        for (;;) {
            struct Window *mw = (struct Window *)get_mui_attr(win, MUIA_Window_Window);
            LONG act = (LONG)get_mui_attr(lst, MUIA_List_Active);
            LONG n = (LONG)get_mui_attr(lst, MUIA_List_Entries);
            char picked[160];

            if (ret == RET_PREFS_CANCEL || ret == (ULONG)MUIV_Application_ReturnID_Quit) break;
            if (ret == RET_PREFS_USE) {
                const char *v = (const char *)get_mui_attr(str_name, MUIA_String_Contents);
                if (v) {
                    copy_trimmed(picked, v, sizeof(sd->name));
                    if (picked[0]) rt_strncpy(sd->name, picked, sizeof(sd->name));
                }
                v = (const char *)get_mui_attr(str_icon, MUIA_String_Contents);
                copy_trimmed(sd->icon_path, v ? v : "", sizeof(sd->icon_path));
                v = (const char *)get_mui_attr(str_wall, MUIA_String_Contents);
                rt_strncpy(sd->bg_image, v ? v : "", sizeof(sd->bg_image));
                sd->bg_mode = (UBYTE)get_mui_attr(cyc_bg, MUIA_Cycle_Active);
                sd->bg_opacity = (UBYTE)get_mui_attr(sld_op, MUIA_Slider_Level);
                read_poppen_rgb(pop_col, mw, &sd->bg_r, &sd->bg_g, &sd->bg_b);
                sd->count = 0;
                for (i = 0; i < (int)n && i < MC_MAX_SUB_ITEMS; i++) {
                    const char *e = lst_entry(lst, i);
                    if (e) rt_strncpy(sd->items[sd->count++], e, sizeof(sd->items[0]));
                }
                accepted = TRUE;
                break;
            }
            if (ret == RET_GRP_ICON) {
                const char *cur = (const char *)get_mui_attr(str_icon, MUIA_String_Contents);
                if (pick_asl_file(mw, scr, mc_str(MC_MSG_REQ_GROUP_ICON), (cur && cur[0]) ? cur : "SYS:",
                                  FALSE, NULL, picked, sizeof(picked))) {
                    char clean[160];
                    copy_trimmed(clean, picked, sizeof(clean));
                    set_mui_attr(str_icon, MUIA_String_Contents, (ULONG)clean);
                }
            } else if (ret == RET_PREFS_PICK_WALL) {
                if (pick_asl_file(mw, scr, mc_str(MC_MSG_REQ_WALLPAPER),
                                  (const char *)get_mui_attr(str_wall, MUIA_String_Contents),
                                  TRUE, NULL, picked, sizeof(picked))) {
                    set_mui_attr(str_wall, MUIA_String_Contents, (ULONG)picked);
                    set_mui_attr(cyc_bg, MUIA_Cycle_Active, MC_SUBBG_WALLPAPER);
                }
            } else if (ret == RET_GRP_WALL) {
                const char *v = (const char *)get_mui_attr(str_wall, MUIA_String_Contents);
                if (v && v[0]) set_mui_attr(cyc_bg, MUIA_Cycle_Active, MC_SUBBG_WALLPAPER);
            } else if (ret == RET_GRP_TINT) {
                /* these three have no tint of their own: a new one means "own colour" */
                ULONG m = get_mui_attr(cyc_bg, MUIA_Cycle_Active);
                if (m == MC_SUBBG_INHERIT || m == MC_SUBBG_GRAY || m == MC_SUBBG_DARK) {
                    set_mui_attr(cyc_bg, MUIA_Cycle_Active, MC_SUBBG_CUSTOM);
                }
            } else if (ret == RET_GRP_ADD && n < MC_MAX_SUB_ITEMS) {
                const char *cur = (act >= 0) ? lst_entry(lst, act) : NULL;
                if (pick_asl_file(mw, scr, mc_str(MC_MSG_REQ_PIN_PROGRAM), cur ? cur : "SYS:",
                                  TRUE, NULL, picked, sizeof(picked))) {
                    char clean[160];
                    LONG k, same = -1;
                    int slot;
                    copy_trimmed(clean, picked, sizeof(clean));
                    for (k = 0; k < n; k++) {
                        const char *e = lst_entry(lst, k);
                        if (e && rt_stricmp(e, clean) == 0) same = k;
                    }
                    if (same >= 0) {
                        set_mui_attr(lst, MUIA_List_Active, (ULONG)same);
                    } else if (clean[0]) {
                        for (slot = 0; slot < MC_MAX_SUB_ITEMS; slot++) {
                            for (k = 0; k < n && lst_entry(lst, k) != pool[slot]; k++) ;
                            if (k == n) break;
                        }
                        if (slot < MC_MAX_SUB_ITEMS) {
                            rt_strncpy(pool[slot], clean, sizeof(pool[slot]));
                            lst_append(lst, pool[slot]);
                            set_mui_attr(lst, MUIA_List_Active, (ULONG)n);
                        }
                    }
                }
            } else if (ret == RET_GRP_REMOVE && act >= 0) {
                lst_remove(lst, act);
                if (n > 1) set_mui_attr(lst, MUIA_List_Active, (ULONG)((act < n - 1) ? act : n - 2));
            } else if (ret == RET_GRP_UP && act > 0) {
                lst_exchange(lst, act, act - 1);
                set_mui_attr(lst, MUIA_List_Active, (ULONG)(act - 1));
            } else if (ret == RET_GRP_DOWN && act >= 0 && act < n - 1) {
                lst_exchange(lst, act, act + 1);
                set_mui_attr(lst, MUIA_List_Active, (ULONG)(act + 1));
            }
            if (ret >= RET_GRP_ICON && ret <= RET_GRP_WALL) {
                act = (LONG)get_mui_attr(lst, MUIA_List_Active);
                n = (LONG)get_mui_attr(lst, MUIA_List_Entries);
                set_mui_attr(btn_add, MUIA_Disabled, (ULONG)(n >= MC_MAX_SUB_ITEMS));
                set_mui_attr(btn_rem, MUIA_Disabled, (ULONG)(act < 0));
                set_mui_attr(btn_up, MUIA_Disabled, (ULONG)(act <= 0));
                set_mui_attr(btn_down, MUIA_Disabled, (ULONG)(act < 0 || act >= n - 1));
            }

            if (ret == 0) {
                if (sigs) {
                    ULONG recvd = Wait(sigs | SIGBREAKF_CTRL_C);
                    if (recvd & SIGBREAKF_CTRL_C) break;
                    sigs = recvd;
                } else {
                    Delay(1);
                }
            } else {
                sigs = 0;
            }
            ret = CallHookPkt(&OCLASS(app)->cl_Dispatcher, app, &ni);
        }
        set_mui_attr(win, MUIA_Window_Open, FALSE);
    }

    MUI_DisposeObject(app);
    FreeVec(pool);
    return accepted;
}

static void pick_wallpaper_file(McPrefsMui *pm) {
    char full[160];
    const char *cur = (const char *)get_mui_attr(pm->str_wallpaper, MUIA_String_Contents);
    if (pick_asl_file(prefs_mui_get_window(pm), NULL, mc_str(MC_MSG_REQ_WALLPAPER),
                      cur, TRUE, NULL, full, sizeof(full))) {
        struct TagItem st[2];
        st[0].ti_Tag = MUIA_String_Contents; st[0].ti_Data = (ULONG)full;
        st[1].ti_Tag = TAG_DONE;             st[1].ti_Data = 0;
        SetAttrsA(pm->str_wallpaper, st);

        st[0].ti_Tag = MUIA_Cycle_Active; st[0].ti_Data = MC_BG_WALLPAPER;
        if (get_mui_attr(pm->cyc_bg, MUIA_Cycle_Active) != MC_BG_SKIN) SetAttrsA(pm->cyc_bg, st);
    }
}

/* [x] Own picture: [file] [Choose]; an empty name means the program's own symbol. */
static APTR make_bar_row(McPrefsMui *pm, int i) {
    APTR a[4];
    a[0] = pm->chk_bar[i];
    a[1] = make_label2(mc_str(MC_MSG_LBL_OWN_IMAGE));
    a[2] = pm->str_bar[i];
    a[3] = pm->btn_bar[i];
    return make_plain_group(TRUE, FALSE, 100, a, 4);
}

/* A few words under the settings of a page. */
static APTR make_hint(const char *text) {
    struct TagItem t[5];
    t[0].ti_Tag = MUIA_Frame;         t[0].ti_Data = MUIV_Frame_Text;
    t[1].ti_Tag = MUIA_Background;    t[1].ti_Data = MUII_TextBack;
    t[2].ti_Tag = MUIA_Text_PreParse; t[2].ti_Data = (ULONG)"\33c";
    t[3].ti_Tag = MUIA_Text_Contents; t[3].ti_Data = (ULONG)text;
    t[4].ti_Tag = TAG_DONE;           t[4].ti_Data = 0;
    return MUI_NewObjectA(MUIC_Text, t);
}

static void pick_bar_image(McPrefsMui *pm, int i) {
    char full[128];
    const char *cur = (const char *)get_mui_attr(pm->str_bar[i], MUIA_String_Contents);
    if (!cur || !cur[0]) cur = "PROGDIR:Presets/BarIcons/";
    if (pick_asl_file(prefs_mui_get_window(pm), NULL, mc_str(MC_MSG_REQ_BARIMG),
                      cur, FALSE, NULL, full, sizeof(full))) {
        struct TagItem st[2];
        st[0].ti_Tag = MUIA_String_Contents; st[0].ti_Data = (ULONG)full;
        st[1].ti_Tag = TAG_DONE;             st[1].ti_Data = 0;
        SetAttrsA(pm->str_bar[i], st);
    }
}

static void pick_separator_file(McPrefsMui *pm) {
    char full[160];
    const char *cur = (const char *)get_mui_attr(pm->str_sep_image, MUIA_String_Contents);
    if (pick_asl_file(prefs_mui_get_window(pm), NULL, mc_str(MC_MSG_REQ_SEPIMG),
                      cur, TRUE, NULL, full, sizeof(full))) {
        struct TagItem st[2];
        st[0].ti_Tag = MUIA_String_Contents; st[0].ti_Data = (ULONG)full;
        st[1].ti_Tag = TAG_DONE;             st[1].ti_Data = 0;
        SetAttrsA(pm->str_sep_image, st);
        st[0].ti_Tag = MUIA_Cycle_Active; st[0].ti_Data = MC_SEP_IMAGE;
        SetAttrsA(pm->cyc_sep_style, st);
    }
}

static void prefs_to_front(McPrefsMui *pm) {
    struct Window *w = (struct Window *)get_mui_attr(pm->win, MUIA_Window_Window);
    if (!w) return;
    win_mgr_set_listed_window(w);
    ScreenToFront(w->WScreen);
    WindowToFront(w);
    ActivateWindow(w);
}

/* Preset files in PROGDIR:Presets, "Default" first, the rest by name. */
static char g_preset_names[MC_MAX_PRESETS][32];
static const char *g_preset_entries[MC_MAX_PRESETS + 2];
/* The cycle: 0 is the user's own look, then the files. */
static ULONG g_preset_sel;
static McConfig g_own_look;  /* what was there before a style was tried */
static BOOL g_own_valid;
#define STYLE_NAME_MAX 26    /* room left for ".info" in a file name */
static APTR g_reg_pages;     /* the section stays put when the window is rebuilt */
static ULONG g_reg_page;

static int scan_presets(void) {
    struct FileInfoBlock *fib;
    BPTR lock;
    int n = 0, i, j;
    struct Process *me = (struct Process *)FindTask(NULL);
    APTR old_wp = me->pr_WindowPtr;

    me->pr_WindowPtr = (APTR)-1L;
    lock = Lock((CONST_STRPTR)"PROGDIR:Presets", ACCESS_READ);
    fib = (struct FileInfoBlock *)AllocDosObject(DOS_FIB, NULL);
    if (lock && fib && Examine(lock, fib)) {
        while (n < MC_MAX_PRESETS && ExNext(lock, fib)) {
            const char *name = (const char *)fib->fib_FileName;
            ULONG len = rt_strlen(name);
            if (fib->fib_DirEntryType >= 0 || len >= sizeof(g_preset_names[0])) continue;
            if (len > 5 && rt_stricmp(name + len - 5, ".info") == 0) continue;
            if (name[0] == '.' || name[0] == '_') continue;
            for (i = 0; i < n; i++) {
                if (rt_stricmp(name, "Default") == 0 ||
                    (rt_stricmp(g_preset_names[i], "Default") != 0 && rt_stricmp(name, g_preset_names[i]) < 0)) break;
            }
            for (j = n; j > i; j--) rt_strncpy(g_preset_names[j], g_preset_names[j - 1], sizeof(g_preset_names[0]));
            rt_strncpy(g_preset_names[i], name, sizeof(g_preset_names[0]));
            n++;
        }
    }
    if (fib) FreeDosObject(DOS_FIB, fib);
    if (lock) UnLock(lock);
    me->pr_WindowPtr = old_wp;

    g_preset_entries[0] = mc_str(MC_MSG_PRESET_OWN);
    for (i = 0; i < n; i++) g_preset_entries[i + 1] = g_preset_names[i];
    g_preset_entries[n + 1] = NULL;
    if (g_preset_sel > (ULONG)n) g_preset_sel = 0;
    return n;
}

static void forget_style_choice(void) {
    g_preset_sel = 0;
    g_own_valid = FALSE;
}

/* Lays the chosen style over the settings being edited. */
static void apply_style(McPrefsMui *pm, ULONG sel) {
    if (g_preset_sel == 0) {
        g_own_look = *pm->live_cfg;
        g_own_valid = TRUE;
    }
    g_preset_sel = sel;
    if (sel == 0) {
        if (g_own_valid) config_copy_style(pm->live_cfg, &g_own_look);
    } else if (rt_stricmp(g_preset_names[sel - 1], "Default") == 0) {
        /* only the look: trying styles must not move the Dock or change the keys */
        if (pm->target) {
            docks_look_defaults(pm->target, FALSE);
        } else {
            static McConfig def;
            config_init_defaults(&def);
            config_copy_style(pm->live_cfg, &def);
        }
    } else {
        char path[64];
        rt_strncpy(path, "PROGDIR:Presets/", sizeof(path));
        rt_strcat_safe(path, g_preset_names[sel - 1], sizeof(path));
        config_apply_preset(pm->live_cfg, path);
    }
}

/* The screen bar plugins in PROGDIR:Plugins, without ".mcbar", by name. */
#define MC_PREFS_PLUGINS 6
static char g_plug_names[MC_PREFS_PLUGINS][32];
static int g_plug_count;

static void scan_plugins(void) {
    struct FileInfoBlock *fib;
    BPTR lock;
    int i, j;

    g_plug_count = 0;
    lock = Lock((CONST_STRPTR)"PROGDIR:Plugins", ACCESS_READ);
    if (!lock) return;
    fib = (struct FileInfoBlock *)AllocDosObject(DOS_FIB, NULL);
    if (fib && Examine(lock, fib)) {
        while (g_plug_count < MC_PREFS_PLUGINS && ExNext(lock, fib)) {
            const char *name = (const char *)fib->fib_FileName;
            ULONG len = rt_strlen(name);
            if (fib->fib_DirEntryType > 0 || len <= 6 || len >= 32 ||
                rt_stricmp(name + len - 6, ".mcbar") != 0) continue;
            for (i = 0; i < g_plug_count && rt_stricmp(g_plug_names[i], name) < 0; i++) { }
            for (j = g_plug_count; j > i; j--) rt_strncpy(g_plug_names[j], g_plug_names[j - 1], 32);
            rt_strncpy(g_plug_names[i], name, len - 5);
            g_plug_count++;
        }
    }
    if (fib) FreeDosObject(DOS_FIB, fib);
    UnLock(lock);
}

/* The Dock plugins in PROGDIR:Plugins, by name, and what every Dock showed when the
 * window was opened. A click puts a plugin in the Dock at once, "Cancel" takes back only
 * what was clicked here. */
#define MC_PREFS_DPLUGS 24
static char g_dplug[MC_PREFS_DPLUGS][32];
static int g_dplug_count;
static ULONG g_dplug_was[MC_MAX_EXTRA_DOCKS + 1], g_dplug_hit[MC_MAX_EXTRA_DOCKS + 1];
static APTR g_dplug_chk[MC_PREFS_DPLUGS];

static const char *dplug_label(int i) {
    static const struct { const char *file; McStrId id; } known[] = {
        { "Clock.mcdock", MC_MSG_PLUG_CLOCK }, { "DigitalClock.mcdock", MC_MSG_PLUG_DIGITAL },
        { "Calendar.mcdock", MC_MSG_PLUG_CALENDAR }, { "Loupe.mcdock", MC_MSG_PLUG_LOUPE },
        { "Reboot.mcdock", MC_MSG_PLUG_REBOOT }, { "Monitor.mcdock", MC_MSG_PLUG_MONITOR },
        { "Disks.mcdock", MC_MSG_PLUG_DISKS }, { "Timer.mcdock", MC_MSG_PLUG_TIMER },
        { "Trash.mcdock", MC_MSG_PLUG_TRASH }, { "Screenshot.mcdock", MC_MSG_PLUG_SHOT },
        { "Clipboard.mcdock", MC_MSG_PLUG_CLIP }, { "Note.mcdock", MC_MSG_PLUG_NOTE }
    };
    static char plain[MC_PREFS_DPLUGS][32];
    ULONG k;
    for (k = 0; k < sizeof(known) / sizeof(known[0]); k++) {
        if (rt_stricmp(g_dplug[i], known[k].file) == 0) return mc_str(known[k].id);
    }
    rt_strncpy(plain[i], g_dplug[i], rt_strlen(g_dplug[i]) - 6);     /* without ".mcdock" */
    return plain[i];
}

static void scan_dock_plugins(void) {
    struct FileInfoBlock *fib;
    BPTR lock;
    int i, j;

    g_dplug_count = 0;
    lock = Lock((CONST_STRPTR)"PROGDIR:Plugins", ACCESS_READ);
    fib = (struct FileInfoBlock *)AllocDosObject(DOS_FIB, NULL);
    if (lock && fib && Examine(lock, fib)) {
        while (g_dplug_count < MC_PREFS_DPLUGS && ExNext(lock, fib)) {
            const char *name = (const char *)fib->fib_FileName;
            ULONG len = rt_strlen(name);
            if (fib->fib_DirEntryType > 0 || len <= 7 || len >= 32 ||
                rt_stricmp(name + len - 7, ".mcdock") != 0) continue;
            for (i = 0; i < g_dplug_count && rt_stricmp(g_dplug[i], name) < 0; i++) { }
            for (j = g_dplug_count; j > i; j--) rt_strncpy(g_dplug[j], g_dplug[j - 1], 32);
            rt_strncpy(g_dplug[i], name, 32);
            g_dplug_count++;
        }
    }
    if (fib) FreeDosObject(DOS_FIB, fib);
    if (lock) UnLock(lock);
    for (j = 0; j <= MC_MAX_EXTRA_DOCKS; j++) {
        const McDock *dk = dock_by_id(j);
        g_dplug_was[j] = g_dplug_hit[j] = 0;
        for (i = 0; dk && i < g_dplug_count; i++) {
            if (dock_has_plugin(dk, g_dplug[i])) g_dplug_was[j] |= 1UL << i;
        }
    }
}

static void undo_dock_plugins(void) {
    int i, j;
    for (j = 0; j <= MC_MAX_EXTRA_DOCKS; j++) {
        McDock *dk = dock_by_id(j);
        for (i = 0; dk && i < g_dplug_count; i++) {
            if (g_dplug_hit[j] & (1UL << i)) dock_set_plugin(dk, g_dplug[i], (BOOL)((g_dplug_was[j] >> i) & 1));
        }
        g_dplug_hit[j] = 0;
    }
}

static BOOL plugin_listed(const char *list, const char *name) {
    ULONG n = rt_strlen(name);
    while (*list) {
        const char *end = list;
        while (*end && *end != ',') end++;
        if ((ULONG)(end - list) == n && rt_strnicmp(list, name, n) == 0) return TRUE;
        list = *end ? end + 1 : end;
    }
    return FALSE;
}

static const char *plugin_label(int i) {
    if (rt_stricmp(g_plug_names[i], "clock") == 0) return mc_str(MC_MSG_LBL_BAR_CLOCK);
    if (rt_stricmp(g_plug_names[i], "memory") == 0) return mc_str(MC_MSG_LBL_BAR_MEMORY);
    return g_plug_names[i];
}

/* Ticked in the settings: shown now, so nothing is while the bar is hidden. */
static BOOL bar_icon_on(const McConfig *cfg, int i) {
    return (BOOL)(cfg->screenbar_mode != MC_SCRBAR_OFF && (cfg->screenbar_icons & (1 << i)) != 0);
}

static BOOL bar_plug_on(const McConfig *cfg, int i) {
    return (BOOL)(cfg->screenbar_mode != MC_SCRBAR_OFF && !plugin_listed(cfg->screenbar_hide, g_plug_names[i]));
}

static APTR make_menu_item(const char *title, const char *key) {
    struct TagItem t[3];
    t[0].ti_Tag = MUIA_Menuitem_Title;    t[0].ti_Data = (ULONG)title;
    t[1].ti_Tag = MUIA_Menuitem_Shortcut; t[1].ti_Data = (ULONG)key;
    t[2].ti_Tag = TAG_DONE;               t[2].ti_Data = 0;
    return MUI_NewObjectA(MUIC_Menuitem, t);
}

static APTR make_menu(const char *title, APTR a, APTR b, APTR c) {
    struct TagItem t[5];
    t[0].ti_Tag = MUIA_Menu_Title;   t[0].ti_Data = (ULONG)title;
    t[1].ti_Tag = MUIA_Family_Child; t[1].ti_Data = (ULONG)a;
    t[2].ti_Tag = MUIA_Family_Child; t[2].ti_Data = (ULONG)b;
    t[3].ti_Tag = c ? MUIA_Family_Child : TAG_IGNORE; t[3].ti_Data = (ULONG)c;
    t[4].ti_Tag = TAG_DONE;          t[4].ti_Data = 0;
    return MUI_NewObjectA(MUIC_Menu, t);
}

static APTR make_page(APTR g1, APTR g2, APTR g3);

/* "System": newer versions, and what this Amiga is and what it runs, to read and to
 * copy. Without the list where the MUI class for it is missing. */
static APTR make_system_page(McPrefsMui *pm) {
    struct TagItem t[7];
    APTR a[3], lv, upd;

    pm->chk_update = make_check(pm->main_cfg->update_auto);
    pm->btn_update = make_button(mc_str(MC_MSG_UPD_NOW));
    a[0] = pm->chk_update;
    a[1] = make_label(mc_str(MC_MSG_UPD_AUTO));
    a[2] = make_spacer();
    a[0] = make_plain_group(TRUE, FALSE, 100, a, 3);
    a[1] = pm->btn_update;
    set_mui_attr(pm->btn_update, MUIA_Weight, 0);
    upd = make_plain_group(TRUE, FALSE, 0, a, 2);

    t[0].ti_Tag = MUIA_Frame;          t[0].ti_Data = MUIV_Frame_ReadList;
    t[1].ti_Tag = MUIA_Font;           t[1].ti_Data = MUIV_Font_Fixed;
    t[2].ti_Tag = MUIA_Floattext_Text; t[2].ti_Data = (ULONG)sysinfo_text(pm->main_cfg);
    t[3].ti_Tag = TAG_DONE;            t[3].ti_Data = 0;
    pm->lst_sys = MUI_NewObjectA(MUIC_Floattext, t);
    if (!pm->lst_sys) return make_page(upd, NULL, NULL);
    t[0].ti_Tag = MUIA_Listview_List;  t[0].ti_Data = (ULONG)pm->lst_sys;
    t[1].ti_Tag = MUIA_Listview_Input; t[1].ti_Data = FALSE;
    t[2].ti_Tag = MUIA_CycleChain;     t[2].ti_Data = 1;
    lv = MUI_NewObjectA(MUIC_Listview, t);

    pm->btn_sys = make_button(mc_str(MC_MSG_SYS_COPY));
    set_mui_attr(pm->btn_sys, MUIA_Weight, 30);
    t[0].ti_Tag = MUIA_Text_Contents;  t[0].ti_Data = (ULONG)mc_str(MC_MSG_SYS_HINT);
    t[1].ti_Tag = TAG_DONE;            t[1].ti_Data = 0;
    pm->txt_sys = MUI_NewObjectA(MUIC_Text, t);
    a[0] = pm->btn_sys; a[1] = pm->txt_sys;
    a[1] = make_plain_group(TRUE, FALSE, 0, a, 2);
    a[2] = upd;
    a[0] = lv;
    return make_plain_group(FALSE, FALSE, 100, a, 3);
}

/* "Plugins": all there are, those of the Dock shown ticked. */
static APTR make_plugins_page(McPrefsMui *pm) {
    const McDock *dk = dock_by_id(pm->target);
    struct TagItem t[MC_PREFS_DPLUGS + 10];
    APTR a[3], grp, hint;
    int i, k = 0, shown = 0;

    if (!dk || !g_dplug_count) return NULL;
    t[k].ti_Tag = MUIA_Frame;              t[k++].ti_Data = MUIV_Frame_Group;
    t[k].ti_Tag = MUIA_FrameTitle;         t[k++].ti_Data = (ULONG)mc_str(MC_MSG_SEC_PLUGINS);
    t[k].ti_Tag = MUIA_Background;         t[k++].ti_Data = MUII_GroupBack;
    t[k].ti_Tag = MUIA_Group_Columns;      t[k++].ti_Data = 2;
    t[k].ti_Tag = MUIA_Group_SameWidth;    t[k++].ti_Data = TRUE;
    t[k].ti_Tag = MUIA_Group_HorizSpacing; t[k++].ti_Data = 8;
    t[k].ti_Tag = MUIA_Group_VertSpacing;  t[k++].ti_Data = 4;
    for (i = 0; i < g_dplug_count; i++) {
        /* the main Dock's Ops is switched on the Ops page */
        if (!pm->target && rt_stricmp(g_dplug[i], MC_OPS_PLUGIN) == 0) continue;
        shown++;
        g_dplug_chk[i] = make_check(dock_has_plugin(dk, g_dplug[i]));
        a[0] = g_dplug_chk[i];
        a[1] = make_label(dplug_label(i));
        a[2] = make_spacer();
        add_child(t, &k, make_plain_group(TRUE, FALSE, 100, a, 3), TRUE);
    }
    if (shown & 1) add_child(t, &k, make_spacer(), TRUE);
    t[k].ti_Tag = TAG_DONE;                t[k].ti_Data = 0;
    grp = MUI_NewObjectA(MUIC_Group, t);

    t[0].ti_Tag = MUIA_Frame;         t[0].ti_Data = MUIV_Frame_Text;
    t[1].ti_Tag = MUIA_Background;    t[1].ti_Data = MUII_TextBack;
    t[2].ti_Tag = MUIA_Text_PreParse; t[2].ti_Data = (ULONG)"\33c";
    t[3].ti_Tag = MUIA_Text_Contents; t[3].ti_Data = (ULONG)mc_str(MC_MSG_PLUG_HINT);
    t[4].ti_Tag = TAG_DONE;           t[4].ti_Data = 0;
    hint = MUI_NewObjectA(MUIC_Text, t);
    return make_page(grp, hint, NULL);
}

/* One section of the settings: its groups from the top, NULL ones left out. */
static APTR make_page(APTR g1, APTR g2, APTR g3) {
    struct TagItem t[6];
    int k = 0;
    t[k].ti_Tag = MUIA_Group_VertSpacing; t[k++].ti_Data = 6;
    if (g1) add_child(t, &k, g1, TRUE);
    if (g2) add_child(t, &k, g2, TRUE);
    if (g3) add_child(t, &k, g3, TRUE);
    add_child(t, &k, make_spacer(), TRUE);
    t[k].ti_Tag = TAG_DONE;               t[k].ti_Data = 0;
    return MUI_NewObjectA(MUIC_Group, t);
}

BOOL prefs_mui_open(McPrefsMui *pm) {
    int bar_i;
    APTR mi_about, mi_hide, mi_quit, mi_defaults, mi_lastsaved, mi_restore, menustrip;
    static const char *sec_titles[10];
    APTR sec_pages[9];
    int n_sec = 0;
    static const char *style_entries[3];
    static const char *pos_entries[4];
    static const char *align_entries[4];
    static const char *isz_entries[4];
    static const char *mode_entries[3];
    static const char *vis_entries[5];
    static const char *screens_entries[3];
    static const char *wins_entries[4];
    static const char *slide_entries[5];
    static const char *run_icon_entries[4];
    static const char *hover_entries[4];
    static const char *bg_entries[8];
    static const char *frame_entries[6];
    static const char *lbl_entries[3];
    static const char *pv_entries[3];
    static const char *pvs_entries[3];
    static const char *dot_entries[5];
    static const char *sep_entries[MC_SEP_COUNT + 1];
    static const char *hilite_entries[4];
    static const char *dk_size_entries[6] = { "20 px", "24 px", "32 px", "48 px", "64 px", NULL };
    static const char *dk_dir_entries[3];
    static const char *target_entries[MC_MAX_EXTRA_DOCKS + 2];
    BOOL extra;
    int n_targets = 1, target_idx = 0;

    APTR grp_layout, grp_behav, grp_icons, grp_preset;
    APTR grp_bg, grp_wall, grp_lbl, grp_pv, grp_dots;
    APTR grp_mc, grp_bar, txt_hint;
    APTR lst_sec, lv_sec, grp_pages, grp_main, grp_btns, root;

    style_entries[0] = mc_str(MC_MSG_STYLE_MACOS);
    style_entries[1] = mc_str(MC_MSG_STYLE_TASKBAR);
    style_entries[2] = NULL;

    pos_entries[0] = mc_str(MC_MSG_POS_BOTTOM);
    pos_entries[1] = mc_str(MC_MSG_POS_RIGHT);
    pos_entries[2] = mc_str(MC_MSG_POS_LEFT);
    pos_entries[3] = NULL;

    align_entries[0] = mc_str(MC_MSG_ALIGN_CENTER);
    align_entries[1] = mc_str(MC_MSG_ALIGN_START);
    align_entries[2] = mc_str(MC_MSG_ALIGN_END);
    align_entries[3] = NULL;

    isz_entries[0] = mc_str(MC_MSG_ICON_SMALL);
    isz_entries[1] = mc_str(MC_MSG_ICON_MED);
    isz_entries[2] = mc_str(MC_MSG_ICON_LARGE);
    isz_entries[3] = NULL;

    mode_entries[0] = mc_str(MC_MSG_MODE_THUMB);
    mode_entries[1] = mc_str(MC_MSG_MODE_OVER);
    mode_entries[2] = NULL;

    vis_entries[0] = mc_str(MC_MSG_VIS_NORMAL);
    vis_entries[1] = mc_str(MC_MSG_VIS_EDGE);
    vis_entries[2] = mc_str(MC_MSG_VIS_TOP);
    vis_entries[3] = mc_str(MC_MSG_VIS_AUTOHIDE);
    vis_entries[4] = NULL;
    screens_entries[0] = mc_str(MC_MSG_SCREENS_WB);
    screens_entries[1] = mc_str(MC_MSG_SCREENS_ALL);
    screens_entries[2] = NULL;
    wins_entries[0] = mc_str(MC_MSG_WINS_ALL);
    wins_entries[1] = mc_str(MC_MSG_WINS_PINNED);
    wins_entries[2] = mc_str(MC_MSG_WINS_NONE);
    wins_entries[3] = NULL;
    slide_entries[0] = mc_str(MC_MSG_SLIDE_SLOW);
    slide_entries[1] = mc_str(MC_MSG_SLIDE_NORMAL);
    slide_entries[2] = mc_str(MC_MSG_SLIDE_FAST);
    slide_entries[3] = mc_str(MC_MSG_SLIDE_NONE);
    slide_entries[4] = NULL;
    run_icon_entries[0] = mc_str(MC_MSG_RUN_ICON_NONE);
    run_icon_entries[1] = mc_str(MC_MSG_RUN_ICON_RUNNING);
    run_icon_entries[2] = mc_str(MC_MSG_RUN_ICON_ACTIVE);
    run_icon_entries[3] = NULL;


    hover_entries[0] = mc_str(MC_MSG_HOVER_OFF);
    hover_entries[1] = mc_str(MC_MSG_HOVER_TASKBAR);
    hover_entries[2] = mc_str(MC_MSG_HOVER_BOTH);
    hover_entries[3] = NULL;

    bg_entries[0] = mc_str(MC_MSG_BG_AUTO);
    bg_entries[1] = mc_str(MC_MSG_BG_TRANS);
    bg_entries[2] = mc_str(MC_MSG_BG_GRAY);
    bg_entries[3] = mc_str(MC_MSG_BG_DARK);
    bg_entries[4] = mc_str(MC_MSG_BG_CUSTOM);
    bg_entries[5] = mc_str(MC_MSG_BG_WALLPAPER);
    bg_entries[6] = mc_str(MC_MSG_BG_SKIN);
    bg_entries[7] = NULL;

    frame_entries[0] = mc_str(MC_MSG_FRAME_MACOS);
    frame_entries[1] = mc_str(MC_MSG_FRAME_AMIGA3D);
    frame_entries[2] = mc_str(MC_MSG_FRAME_ROUND3D);
    frame_entries[3] = mc_str(MC_MSG_FRAME_MUI);
    frame_entries[4] = mc_str(MC_MSG_FRAME_NONE);
    frame_entries[5] = NULL;

    lbl_entries[0] = mc_str(MC_MSG_LBL_AUTO);
    lbl_entries[1] = mc_str(MC_MSG_LBL_CUSTOM);
    lbl_entries[2] = NULL;

    pv_entries[0] = mc_str(MC_MSG_PV_SYSTEM);
    pv_entries[1] = mc_str(MC_MSG_LBL_CUSTOM);
    pv_entries[2] = NULL;
    pvs_entries[0] = mc_str(MC_MSG_PV_STYLE_THUMBS);
    pvs_entries[1] = mc_str(MC_MSG_PV_STYLE_LIST);
    pvs_entries[2] = NULL;
    dot_entries[0] = mc_str(MC_MSG_DOT_ROUND);
    dot_entries[1] = mc_str(MC_MSG_DOT_SQUARE);
    dot_entries[2] = mc_str(MC_MSG_DOT_BAR);
    dot_entries[3] = mc_str(MC_MSG_DOT_NONE);
    dot_entries[4] = NULL;
    sep_entries[0] = mc_str(MC_MSG_SEP_BEVEL);
    sep_entries[1] = mc_str(MC_MSG_SEP_LINE);
    sep_entries[2] = mc_str(MC_MSG_SEP_DOTS);
    sep_entries[3] = mc_str(MC_MSG_SEP_NONE);
    sep_entries[4] = mc_str(MC_MSG_SEP_AMIDOCK);
    sep_entries[5] = mc_str(MC_MSG_SEP_TOOLMAN);
    sep_entries[6] = mc_str(MC_MSG_SEP_IMAGE);
    sep_entries[7] = mc_str(MC_MSG_SEP_GRIP);
    sep_entries[8] = mc_str(MC_MSG_SEP_FAINT);
    sep_entries[9] = mc_str(MC_MSG_SEP_GRIPLINE);
    sep_entries[10] = NULL;
    hilite_entries[0] = mc_str(MC_MSG_HILITE_ROUND);
    hilite_entries[1] = mc_str(MC_MSG_HILITE_SQUARE);
    hilite_entries[2] = mc_str(MC_MSG_HILITE_NONE);
    hilite_entries[3] = NULL;

    if (pm->is_open && pm->win) {
        struct TagItem wt[2];
        wt[0].ti_Tag = MUIA_Window_Activate; wt[0].ti_Data = TRUE;
        wt[1].ti_Tag = TAG_DONE;             wt[1].ti_Data = 0;
        SetAttrsA(pm->win, wt);
        prefs_to_front(pm);
        return TRUE;
    }

    if (!UtilityBase) UtilityBase = OpenLibrary((CONST_STRPTR)"utility.library", 37);
    if (!MUIMasterBase) MUIMasterBase = OpenLibrary((CONST_STRPTR)MUIMASTER_NAME, MUIMASTER_VMIN);
    if (!MUIMasterBase || !UtilityBase) {
        struct EasyStruct es;
        es.es_StructSize = sizeof(es);
        es.es_Flags = 0;
        es.es_Title = (UBYTE *)"Amigravity";
        es.es_TextFormat = (UBYTE *)mc_str(MC_MSG_REQ_MUI_MISSING);
        es.es_GadgetFormat = (UBYTE *)mc_str(MC_MSG_BTN_OK);
        mc_easy_request(&es, NULL);
        return FALSE;
    }

    if (pm->target && !docks_look(pm->target)) pm->target = 0;
    pm->live_cfg = pm->target ? docks_look(pm->target) : pm->main_cfg;
    extra = (pm->target != 0);
    if (!pm->rebuilding) {
        forget_style_choice();
        pm->backup_cfg = *pm->main_cfg;
        docks_prefs_begin();
        scan_dock_plugins();
    }
    g_pick_count = 0;
    pm->cyc_target = NULL;
    pm->str_dkname = NULL;
    pm->cyc_dkdir = NULL;
    {
        int id;
        target_entries[0] = mc_str(MC_MSG_DK_MAIN);
        for (id = docks_next_id(0); id; id = docks_next_id(id)) {
            if (id == pm->target) target_idx = n_targets;
            target_entries[n_targets++] = docks_name(id);
        }
        target_entries[n_targets] = NULL;
        if (n_targets > 1) pm->cyc_target = make_cycle(target_entries, (ULONG)target_idx);
    }
    if (extra) {
        int i;
        ULONG sz = 1;
        dk_dir_entries[0] = mc_str(MC_MSG_DK_HORIZ);
        dk_dir_entries[1] = mc_str(MC_MSG_DK_VERT);
        dk_dir_entries[2] = NULL;
        pm->str_dkname = make_string(docks_name(pm->target), 31);
        pm->cyc_dkdir = make_cycle(dk_dir_entries, *docks_vertical(pm->target) ? 1UL : 0UL);
        for (i = 0; i < 5; i++) if (g_dk_sizes[i] == pm->live_cfg->dock_icon_size) sz = (ULONG)i;
        pm->cyc_iconsz = make_cycle(dk_size_entries, sz);
    }

    pm->chk_dock    = make_check(pm->live_cfg->dock_enabled);
    pm->cyc_style   = make_cycle(style_entries, pm->live_cfg->dock_style == MC_DOCK_TASKBAR ? 1UL : 0UL);
    pm->cyc_pos         = make_cycle(pos_entries, (pm->live_cfg->dock_pos <= MC_DOCK_LEFT) ? (ULONG)pm->live_cfg->dock_pos : 0UL);
    pm->cyc_align   = make_cycle(align_entries, (ULONG)pm->live_cfg->dock_align);
    if (!extra) pm->cyc_iconsz = make_cycle(isz_entries, icon_size_to_idx(pm->live_cfg->dock_icon_size));
    pm->sld_padding     = make_slider(0, 24, (LONG)pm->live_cfg->dock_padding);
    pm->sld_tile_pad    = make_slider(0, 12, (LONG)pm->live_cfg->dock_tile_pad);
    pm->sld_spacing     = make_slider(0, 24, (LONG)pm->live_cfg->dock_spacing);
    pm->chk_labels      = make_check(pm->live_cfg->dock_show_labels);
    pm->chk_labels_overlap = make_check(pm->live_cfg->dock_hide_labels_overlap);
    pm->chk_tooltip     = make_check(pm->live_cfg->dock_tooltip);
    pm->chk_fold        = make_check(pm->live_cfg->dock_fold);
    pm->chk_fast        = make_check(pm->live_cfg->fast_draw);
    pm->cyc_screens     = make_cycle(screens_entries, pm->live_cfg->all_screens ? 1UL : 0UL);
    pm->chk_clock       = make_check(pm->live_cfg->dock_launch_clock);
    pm->sld_lift        = make_slider(-16, 16, pm->live_cfg->dock_skin_lift);
    pm->chk_ops_refresh = make_check(pm->live_cfg->ops_refresh);
    pm->cyc_hover_prev  = make_cycle(hover_entries, (pm->live_cfg->dock_hover_preview <= MC_HOVER_BOTH) ? (ULONG)pm->live_cfg->dock_hover_preview : MC_HOVER_BOTH);
    pm->chk_trans_icons = make_check(pm->live_cfg->dock_transparent_icons);
    pm->chk_group       = make_check(pm->live_cfg->dock_group);
    pm->cyc_wins        = make_cycle(wins_entries, (ULONG)(pm->live_cfg->dock_windows % 3));
    pm->cyc_slide       = make_cycle(slide_entries, (ULONG)(pm->live_cfg->dock_slide & 3));
    pm->cyc_run_icon    = make_cycle(run_icon_entries, (ULONG)(pm->live_cfg->dock_run_icon % 3));
    pm->cyc_vis         = make_cycle(vis_entries, (pm->live_cfg->dock_visibility <= MC_DOCK_VIS_AUTOHIDE) ? (ULONG)pm->live_cfg->dock_visibility : MC_DOCK_VIS_EDGE_RAISE);

    pm->chk_mcicon   = make_check(pm->live_cfg->dock_mc_icon);
    pm->str_popkey   = make_string(pm->live_cfg->popkey, 63);
    pm->cyc_mode     = make_cycle(mode_entries, pm->live_cfg->mode == MC_MODE_OVERVIEW ? 1UL : 0UL);
    for (bar_i = 0; bar_i < 3; bar_i++) pm->chk_bar[bar_i] = make_check(bar_icon_on(pm->live_cfg, bar_i));
    for (bar_i = 0; bar_i < 3; bar_i++) {
        struct TagItem st[2];
        pm->str_bar[bar_i] = make_string(pm->live_cfg->bar_image[bar_i], 127);
        pm->btn_bar[bar_i] = make_compact_button(mc_str(MC_MSG_BTN_PICK));
        st[0].ti_Tag = MUIA_ShortHelp; st[0].ti_Data = (ULONG)mc_str(MC_MSG_HELP_BARIMG);
        st[1].ti_Tag = TAG_DONE;       st[1].ti_Data = 0;
        if (pm->str_bar[bar_i]) SetAttrsA(pm->str_bar[bar_i], st);
    }
    {
        static const char *look_entries[3];
        look_entries[0] = mc_str(MC_MSG_BAR_LOOK_SYSTEM);
        look_entries[1] = mc_str(MC_MSG_BAR_LOOK_PLAIN);
        look_entries[2] = NULL;
        pm->cyc_bar_look = make_cycle(look_entries, pm->live_cfg->screenbar_plain ? 1UL : 0UL);
    }
    pm->sld_sboffset = make_slider(0, 300, (LONG)pm->live_cfg->screenbar_offset);
    {
        int i;
        scan_plugins();
        for (i = 0; i < g_plug_count; i++) {
            pm->chk_plug[i] = make_check(bar_plug_on(pm->live_cfg, i));
        }
    }

    pm->cyc_bg        = make_cycle(bg_entries, (ULONG)pm->live_cfg->dock_bg_mode);
    pm->cyc_frame     = make_cycle(frame_entries, (ULONG)pm->live_cfg->dock_frame_style);
    pm->sld_opacity   = make_slider(0, 100, (LONG)pm->live_cfg->dock_bg_opacity);
    pm->sld_menu_opacity = make_slider(30, 100, (LONG)pm->live_cfg->menu_opacity);
    pm->pop_color      = make_poppen(mc_str(MC_MSG_POP_COLOR_BG));
    pm->str_wallpaper  = make_string(pm->live_cfg->dock_bg_image, 159);
    pm->btn_pick_wall  = make_compact_button(mc_str(MC_MSG_BTN_PICK));
    pm->btn_clear_wall = make_compact_button(mc_str(MC_MSG_BTN_CLEAR));

    pm->cyc_lbl_mode     = make_cycle(lbl_entries, pm->live_cfg->dock_label_custom_color ? 1UL : 0UL);
    pm->pop_lbl_color    = make_poppen(mc_str(MC_MSG_POP_COLOR_LBL));
    pm->chk_lbl_shadow   = make_check(pm->live_cfg->dock_label_shadow);
    pm->pop_shadow_color = make_poppen(mc_str(MC_MSG_POP_COLOR_SHD));
    pm->cyc_pv_style = make_cycle(pvs_entries, pm->live_cfg->preview_style == MC_PREVIEW_LIST ? 1UL : 0UL);
    pm->cyc_dot_style = make_cycle(dot_entries, (ULONG)(pm->live_cfg->dock_dot_style & 3));
    pm->cyc_sep_style = make_cycle(sep_entries, pm->live_cfg->dock_sep_style < MC_SEP_COUNT ? (ULONG)pm->live_cfg->dock_sep_style : 0UL);
    pm->str_sep_image = make_string(pm->live_cfg->dock_sep_image, 159);
    pm->btn_pick_sep = make_compact_button(mc_str(MC_MSG_BTN_PICK));
    pm->cyc_highlight = make_cycle(hilite_entries, pm->live_cfg->dock_highlight < 3 ? (ULONG)pm->live_cfg->dock_highlight : 0UL);
    pm->pop_dot_act = make_poppen(mc_str(MC_MSG_POP_DOT_ACT));
    pm->pop_dot_run = make_poppen(mc_str(MC_MSG_POP_DOT_RUN));
    pm->cyc_pv_mode = make_cycle(pv_entries, pm->live_cfg->preview_custom_color ? 1UL : 0UL);
    pm->pop_pv_bg   = make_poppen(mc_str(MC_MSG_POP_PV_BG));
    pm->pop_pv_text = make_poppen(mc_str(MC_MSG_POP_PV_TEXT));
    pm->pop_pv_hi   = make_poppen(mc_str(MC_MSG_POP_PV_HI));

    pm->btn_save   = make_button(mc_str(MC_MSG_BTN_SAVE));
    pm->btn_use    = make_button(mc_str(MC_MSG_BTN_USE));
    pm->btn_test   = make_button(mc_str(MC_MSG_BTN_TEST));
    pm->btn_cancel = make_button(mc_str(MC_MSG_BTN_CANCEL));

    {
        struct TagItem t[34];
        int k = 0;
        t[k].ti_Tag = MUIA_Frame;              t[k++].ti_Data = MUIV_Frame_Group;
        t[k].ti_Tag = MUIA_FrameTitle;         t[k++].ti_Data = (ULONG)mc_str(MC_MSG_GRP_LAYOUT);
        t[k].ti_Tag = MUIA_Background;         t[k++].ti_Data = MUII_GroupBack;
        t[k].ti_Tag = MUIA_Group_Columns;      t[k++].ti_Data = 2;
        t[k].ti_Tag = MUIA_Group_HorizSpacing; t[k++].ti_Data = 8;
        t[k].ti_Tag = MUIA_Group_VertSpacing;  t[k++].ti_Data = 4;
        if (extra) {
            t[k].ti_Tag = MUIA_Group_Child;    t[k++].ti_Data = (ULONG)make_label2(mc_str(MC_MSG_IT_LABEL));
            t[k].ti_Tag = MUIA_Group_Child;    t[k++].ti_Data = (ULONG)pm->str_dkname;
            t[k].ti_Tag = MUIA_Group_Child;    t[k++].ti_Data = (ULONG)make_label2(mc_str(MC_MSG_DK_DIR));
            t[k].ti_Tag = MUIA_Group_Child;    t[k++].ti_Data = (ULONG)cyc_face(pm->cyc_dkdir);
        }
        add_child(t, &k, make_label(mc_str(MC_MSG_LBL_DOCK_ON)), !extra);
        add_child(t, &k, make_left_row(pm->chk_dock), !extra);
        add_child(t, &k, make_label2(mc_str(MC_MSG_LBL_POS)), !extra);
        add_child(t, &k, pm->cyc_pos, !extra);
        add_child(t, &k, make_label2(mc_str(MC_MSG_LBL_ALIGN)), !extra);
        add_child(t, &k, pm->cyc_align, !extra);
        add_child(t, &k, make_label2(mc_str(MC_MSG_LBL_EDGE_RAISE)), !extra);
        add_child(t, &k, pm->cyc_vis, !extra);
        add_child(t, &k, make_label2(mc_str(MC_MSG_LBL_SLIDE)), !extra);
        add_child(t, &k, pm->cyc_slide, !extra);
        add_child(t, &k, make_label2(mc_str(MC_MSG_LBL_SCREENS)), !extra);
        add_child(t, &k, pm->cyc_screens, !extra);
        add_child(t, &k, make_label(mc_str(MC_MSG_LBL_FAST)), !extra);
        add_child(t, &k, make_left_row(pm->chk_fast), !extra);
        t[k].ti_Tag = MUIA_Group_Child;        t[k++].ti_Data = (ULONG)make_label(mc_str(MC_MSG_LBL_FOLD));
        t[k].ti_Tag = MUIA_Group_Child;        t[k++].ti_Data = (ULONG)make_left_row(pm->chk_fold);
        t[k].ti_Tag = TAG_DONE;                t[k++].ti_Data = 0;
        grp_layout = MUI_NewObjectA(MUIC_Group, t);
    }

    {
        struct TagItem t[34];
        int k = 0;
        t[k].ti_Tag = MUIA_Frame;              t[k++].ti_Data = MUIV_Frame_Group;
        t[k].ti_Tag = MUIA_FrameTitle;         t[k++].ti_Data = (ULONG)mc_str(MC_MSG_GRP_BEHAVIOR);
        t[k].ti_Tag = MUIA_Background;         t[k++].ti_Data = MUII_GroupBack;
        t[k].ti_Tag = MUIA_Group_Columns;      t[k++].ti_Data = 2;
        t[k].ti_Tag = MUIA_Group_HorizSpacing; t[k++].ti_Data = 8;
        t[k].ti_Tag = MUIA_Group_VertSpacing;  t[k++].ti_Data = 4;
        add_child(t, &k, make_label(mc_str(MC_MSG_LBL_GROUP_WINS)), TRUE);
        add_child(t, &k, make_left_row(pm->chk_group), TRUE);
        add_child(t, &k, make_label2(mc_str(MC_MSG_LBL_DOCK_WINS)), TRUE);
        add_child(t, &k, pm->cyc_wins, TRUE);
        add_child(t, &k, make_label2(mc_str(MC_MSG_LBL_RUN_ICON)), TRUE);
        add_child(t, &k, pm->cyc_run_icon, TRUE);
        add_child(t, &k, make_label2(mc_str(MC_MSG_LBL_HOVER_PREV)), TRUE);
        add_child(t, &k, pm->cyc_hover_prev, TRUE);
        add_child(t, &k, make_label2(mc_str(MC_MSG_LBL_PV_STYLE)), TRUE);
        add_child(t, &k, pm->cyc_pv_style, TRUE);
        t[k].ti_Tag = TAG_DONE;                t[k++].ti_Data = 0;
        grp_behav = MUI_NewObjectA(MUIC_Group, t);
    }

    {
        struct TagItem t[34];
        int k = 0;
        t[k].ti_Tag = MUIA_Frame;              t[k++].ti_Data = MUIV_Frame_Group;
        t[k].ti_Tag = MUIA_FrameTitle;         t[k++].ti_Data = (ULONG)mc_str(MC_MSG_GRP_ICONS);
        t[k].ti_Tag = MUIA_Background;         t[k++].ti_Data = MUII_GroupBack;
        t[k].ti_Tag = MUIA_Group_Columns;      t[k++].ti_Data = 2;
        t[k].ti_Tag = MUIA_Group_HorizSpacing; t[k++].ti_Data = 8;
        t[k].ti_Tag = MUIA_Group_VertSpacing;  t[k++].ti_Data = 4;
        add_child(t, &k, make_label2(mc_str(MC_MSG_LBL_STYLE)), !extra);
        add_child(t, &k, pm->cyc_style, !extra);
        t[k].ti_Tag = MUIA_Group_Child;        t[k++].ti_Data = (ULONG)make_label2(mc_str(MC_MSG_LBL_ICON_SZ));
        t[k].ti_Tag = MUIA_Group_Child;        t[k++].ti_Data = (ULONG)cyc_face(pm->cyc_iconsz);
        t[k].ti_Tag = MUIA_Group_Child;        t[k++].ti_Data = (ULONG)make_label2(mc_str(MC_MSG_LBL_PADDING));
        t[k].ti_Tag = MUIA_Group_Child;        t[k++].ti_Data = (ULONG)pm->sld_padding;
        t[k].ti_Tag = MUIA_Group_Child;        t[k++].ti_Data = (ULONG)make_label2(mc_str(MC_MSG_LBL_TILE_PAD));
        t[k].ti_Tag = MUIA_Group_Child;        t[k++].ti_Data = (ULONG)pm->sld_tile_pad;
        t[k].ti_Tag = MUIA_Group_Child;        t[k++].ti_Data = (ULONG)make_label2(mc_str(MC_MSG_LBL_SPACING));
        t[k].ti_Tag = MUIA_Group_Child;        t[k++].ti_Data = (ULONG)pm->sld_spacing;
        t[k].ti_Tag = MUIA_Group_Child;        t[k++].ti_Data = (ULONG)make_label(mc_str(MC_MSG_LBL_TRANS_ICONS));
        t[k].ti_Tag = MUIA_Group_Child;        t[k++].ti_Data = (ULONG)make_left_row(pm->chk_trans_icons);
        t[k].ti_Tag = MUIA_Group_Child;        t[k++].ti_Data = (ULONG)make_label(mc_str(MC_MSG_LBL_CLOCK));
        t[k].ti_Tag = MUIA_Group_Child;        t[k++].ti_Data = (ULONG)make_left_row(pm->chk_clock);
        t[k].ti_Tag = TAG_DONE;                t[k++].ti_Data = 0;
        grp_icons = MUI_NewObjectA(MUIC_Group, t);
    }

    pm->cyc_preset = NULL;
    pm->btn_preset = NULL;
    scan_presets();
    pm->cyc_preset = make_cycle(g_preset_entries, g_preset_sel);
    pm->btn_preset = make_compact_button(mc_str(MC_MSG_PRESET_SAVE));
    pm->str_style = make_string(
        g_preset_sel > 0 && rt_stricmp(g_preset_names[g_preset_sel - 1], "Default") != 0
            ? g_preset_names[g_preset_sel - 1] : "", STYLE_NAME_MAX);
    {
        struct TagItem sr[4], t[10];
        APTR row;
        sr[0].ti_Tag = MUIA_Group_Horiz; sr[0].ti_Data = TRUE;
        sr[1].ti_Tag = MUIA_Group_Child; sr[1].ti_Data = (ULONG)pm->str_style;
        sr[2].ti_Tag = MUIA_Group_Child; sr[2].ti_Data = (ULONG)pm->btn_preset;
        sr[3].ti_Tag = TAG_DONE;         sr[3].ti_Data = 0;
        row = MUI_NewObjectA(MUIC_Group, sr);

        t[0].ti_Tag = MUIA_Group_Columns;      t[0].ti_Data = 2;
        t[1].ti_Tag = MUIA_Group_HorizSpacing; t[1].ti_Data = 8;
        t[2].ti_Tag = MUIA_Group_VertSpacing;  t[2].ti_Data = 4;
        t[3].ti_Tag = MUIA_Group_Child; t[3].ti_Data = (ULONG)make_label2(mc_str(MC_MSG_LBL_PRESET));
        t[4].ti_Tag = MUIA_Group_Child; t[4].ti_Data = (ULONG)cyc_face(pm->cyc_preset);
        t[5].ti_Tag = MUIA_Group_Child; t[5].ti_Data = (ULONG)make_label2(mc_str(MC_MSG_PRESET_NAME));
        t[6].ti_Tag = MUIA_Group_Child; t[6].ti_Data = (ULONG)row;
        t[7].ti_Tag = TAG_DONE;         t[7].ti_Data = 0;
        grp_preset = MUI_NewObjectA(MUIC_Group, t);
    }

    {
        struct TagItem wt[7];
        wt[0].ti_Tag = MUIA_Group_Horiz;   wt[0].ti_Data = TRUE;
        wt[1].ti_Tag = MUIA_Group_Spacing; wt[1].ti_Data = 4;
        wt[2].ti_Tag = MUIA_Group_Child;   wt[2].ti_Data = (ULONG)pm->str_wallpaper;
        wt[3].ti_Tag = MUIA_Group_Child;   wt[3].ti_Data = (ULONG)pm->btn_pick_wall;
        wt[4].ti_Tag = MUIA_Group_Child;   wt[4].ti_Data = (ULONG)pm->btn_clear_wall;
        wt[5].ti_Tag = TAG_DONE;           wt[5].ti_Data = 0;
        grp_wall = MUI_NewObjectA(MUIC_Group, wt);
    }

    {
        struct TagItem t[26];
        int k = 0;
        t[k].ti_Tag = MUIA_Frame;              t[k++].ti_Data = MUIV_Frame_Group;
        t[k].ti_Tag = MUIA_FrameTitle;         t[k++].ti_Data = (ULONG)mc_str(MC_MSG_GRP_BG);
        t[k].ti_Tag = MUIA_Background;         t[k++].ti_Data = MUII_GroupBack;
        t[k].ti_Tag = MUIA_Group_Columns;      t[k++].ti_Data = 2;
        t[k].ti_Tag = MUIA_Group_HorizSpacing; t[k++].ti_Data = 8;
        t[k].ti_Tag = MUIA_Group_VertSpacing;  t[k++].ti_Data = 4;
        t[k].ti_Tag = MUIA_Group_Child;        t[k++].ti_Data = (ULONG)make_label2(mc_str(MC_MSG_LBL_BG_TYPE));
        t[k].ti_Tag = MUIA_Group_Child;        t[k++].ti_Data = (ULONG)cyc_face(pm->cyc_bg);
        t[k].ti_Tag = MUIA_Group_Child;        t[k++].ti_Data = (ULONG)make_label2(mc_str(MC_MSG_LBL_FRAME));
        t[k].ti_Tag = MUIA_Group_Child;        t[k++].ti_Data = (ULONG)cyc_face(pm->cyc_frame);
        t[k].ti_Tag = MUIA_Group_Child;        t[k++].ti_Data = (ULONG)make_label2(mc_str(MC_MSG_LBL_OPACITY));
        t[k].ti_Tag = MUIA_Group_Child;        t[k++].ti_Data = (ULONG)pm->sld_opacity;
        t[k].ti_Tag = MUIA_Group_Child;        t[k++].ti_Data = (ULONG)make_label2(mc_str(MC_MSG_LBL_MENU_OPACITY));
        t[k].ti_Tag = MUIA_Group_Child;        t[k++].ti_Data = (ULONG)pm->sld_menu_opacity;
        t[k].ti_Tag = MUIA_Group_Child;        t[k++].ti_Data = (ULONG)make_label(mc_str(MC_MSG_LBL_GLASS_COLOR));
        t[k].ti_Tag = MUIA_Group_Child;        t[k++].ti_Data = (ULONG)make_left_row(pm->pop_color);
        t[k].ti_Tag = MUIA_Group_Child;        t[k++].ti_Data = (ULONG)make_label2(mc_str(MC_MSG_LBL_WALLPAPER));
        t[k].ti_Tag = MUIA_Group_Child;        t[k++].ti_Data = (ULONG)grp_wall;
        t[k].ti_Tag = MUIA_Group_Child;        t[k++].ti_Data = (ULONG)make_label2(mc_str(MC_MSG_LBL_SKIN_LIFT));
        t[k].ti_Tag = MUIA_Group_Child;        t[k++].ti_Data = (ULONG)pm->sld_lift;
        t[k].ti_Tag = TAG_DONE;                t[k++].ti_Data = 0;
        grp_bg = MUI_NewObjectA(MUIC_Group, t);
    }

    {
        struct TagItem t[38];
        int k = 0;
        t[k].ti_Tag = MUIA_Frame;              t[k++].ti_Data = MUIV_Frame_Group;
        t[k].ti_Tag = MUIA_FrameTitle;         t[k++].ti_Data = (ULONG)mc_str(MC_MSG_GRP_LABELS);
        t[k].ti_Tag = MUIA_Background;         t[k++].ti_Data = MUII_GroupBack;
        t[k].ti_Tag = MUIA_Group_Columns;      t[k++].ti_Data = 2;
        t[k].ti_Tag = MUIA_Group_HorizSpacing; t[k++].ti_Data = 8;
        t[k].ti_Tag = MUIA_Group_VertSpacing;  t[k++].ti_Data = 4;
        t[k].ti_Tag = MUIA_Group_Child;        t[k++].ti_Data = (ULONG)make_label(mc_str(MC_MSG_LBL_SHOW_LABELS));
        t[k].ti_Tag = MUIA_Group_Child;        t[k++].ti_Data = (ULONG)make_left_row(pm->chk_labels);
        t[k].ti_Tag = MUIA_Group_Child;        t[k++].ti_Data = (ULONG)make_label(mc_str(MC_MSG_LBL_HIDE_LABELS_OVERLAP));
        t[k].ti_Tag = MUIA_Group_Child;        t[k++].ti_Data = (ULONG)make_left_row(pm->chk_labels_overlap);
        t[k].ti_Tag = MUIA_Group_Child;        t[k++].ti_Data = (ULONG)make_label2(mc_str(MC_MSG_LBL_COLOR_MODE));
        t[k].ti_Tag = MUIA_Group_Child;        t[k++].ti_Data = (ULONG)cyc_face(pm->cyc_lbl_mode);
        t[k].ti_Tag = MUIA_Group_Child;        t[k++].ti_Data = (ULONG)make_label(mc_str(MC_MSG_LBL_CUSTOM_COLOR));
        t[k].ti_Tag = MUIA_Group_Child;        t[k++].ti_Data = (ULONG)make_left_row(pm->pop_lbl_color);
        t[k].ti_Tag = MUIA_Group_Child;        t[k++].ti_Data = (ULONG)make_label(mc_str(MC_MSG_LBL_SHADOW));
        t[k].ti_Tag = MUIA_Group_Child;        t[k++].ti_Data = (ULONG)make_left_row(pm->chk_lbl_shadow);
        t[k].ti_Tag = MUIA_Group_Child;        t[k++].ti_Data = (ULONG)make_label(mc_str(MC_MSG_LBL_SHADOW_COLOR));
        t[k].ti_Tag = MUIA_Group_Child;        t[k++].ti_Data = (ULONG)make_left_row(pm->pop_shadow_color);
        t[k].ti_Tag = MUIA_Group_Child;        t[k++].ti_Data = (ULONG)make_label(mc_str(MC_MSG_LBL_TOOLTIP));
        t[k].ti_Tag = MUIA_Group_Child;        t[k++].ti_Data = (ULONG)make_left_row(pm->chk_tooltip);
        t[k].ti_Tag = TAG_DONE;                t[k++].ti_Data = 0;
        grp_lbl = MUI_NewObjectA(MUIC_Group, t);
    }

    {
        APTR c[6];
        struct TagItem t[16];
        APTR row;
        int k = 0;
        c[0] = make_label2(mc_str(MC_MSG_COL_BG));   c[1] = pm->pop_pv_bg;
        c[2] = make_label2(mc_str(MC_MSG_COL_TEXT)); c[3] = pm->pop_pv_text;
        c[4] = make_label2(mc_str(MC_MSG_COL_SEL));  c[5] = pm->pop_pv_hi;
        row = make_plain_group(TRUE, FALSE, 100, c, 6);

        t[k].ti_Tag = MUIA_Frame;              t[k++].ti_Data = MUIV_Frame_Group;
        t[k].ti_Tag = MUIA_FrameTitle;         t[k++].ti_Data = (ULONG)mc_str(MC_MSG_GRP_PREVIEW);
        t[k].ti_Tag = MUIA_Background;         t[k++].ti_Data = MUII_GroupBack;
        t[k].ti_Tag = MUIA_Group_Columns;      t[k++].ti_Data = 2;
        t[k].ti_Tag = MUIA_Group_HorizSpacing; t[k++].ti_Data = 8;
        t[k].ti_Tag = MUIA_Group_VertSpacing;  t[k++].ti_Data = 4;
        t[k].ti_Tag = MUIA_Group_Child;        t[k++].ti_Data = (ULONG)make_label2(mc_str(MC_MSG_LBL_COLOR_MODE));
        t[k].ti_Tag = MUIA_Group_Child;        t[k++].ti_Data = (ULONG)cyc_face(pm->cyc_pv_mode);
        t[k].ti_Tag = MUIA_Group_Child;        t[k++].ti_Data = (ULONG)make_label(mc_str(MC_MSG_LBL_COLORS));
        t[k].ti_Tag = MUIA_Group_Child;        t[k++].ti_Data = (ULONG)make_left_row(row);
        t[k].ti_Tag = TAG_DONE;                t[k++].ti_Data = 0;
        grp_pv = MUI_NewObjectA(MUIC_Group, t);
    }

    {
        APTR c[4];
        struct TagItem t[24];
        APTR row;
        int k = 0;
        c[0] = make_label2(mc_str(MC_MSG_DOT_ACTIVE));  c[1] = pm->pop_dot_act;
        c[2] = make_label2(mc_str(MC_MSG_DOT_RUNNING)); c[3] = pm->pop_dot_run;
        row = make_plain_group(TRUE, FALSE, 100, c, 4);

        t[k].ti_Tag = MUIA_Frame;              t[k++].ti_Data = MUIV_Frame_Group;
        t[k].ti_Tag = MUIA_FrameTitle;         t[k++].ti_Data = (ULONG)mc_str(MC_MSG_GRP_DOTS);
        t[k].ti_Tag = MUIA_Background;         t[k++].ti_Data = MUII_GroupBack;
        t[k].ti_Tag = MUIA_Group_Columns;      t[k++].ti_Data = 2;
        t[k].ti_Tag = MUIA_Group_HorizSpacing; t[k++].ti_Data = 8;
        t[k].ti_Tag = MUIA_Group_VertSpacing;  t[k++].ti_Data = 4;
        t[k].ti_Tag = MUIA_Group_Child;        t[k++].ti_Data = (ULONG)make_label2(mc_str(MC_MSG_LBL_DOT_STYLE));
        t[k].ti_Tag = MUIA_Group_Child;        t[k++].ti_Data = (ULONG)cyc_face(pm->cyc_dot_style);
        t[k].ti_Tag = MUIA_Group_Child;        t[k++].ti_Data = (ULONG)make_label(mc_str(MC_MSG_LBL_DOT_COLORS));
        t[k].ti_Tag = MUIA_Group_Child;        t[k++].ti_Data = (ULONG)make_left_row(row);
        t[k].ti_Tag = MUIA_Group_Child;        t[k++].ti_Data = (ULONG)make_label2(mc_str(MC_MSG_LBL_SEP_STYLE));
        t[k].ti_Tag = MUIA_Group_Child;        t[k++].ti_Data = (ULONG)cyc_face(pm->cyc_sep_style);
        {
            struct TagItem sr[4];
            sr[0].ti_Tag = MUIA_Group_Horiz; sr[0].ti_Data = TRUE;
            sr[1].ti_Tag = MUIA_Group_Child; sr[1].ti_Data = (ULONG)pm->str_sep_image;
            sr[2].ti_Tag = MUIA_Group_Child; sr[2].ti_Data = (ULONG)pm->btn_pick_sep;
            sr[3].ti_Tag = TAG_DONE;         sr[3].ti_Data = 0;
            t[k].ti_Tag = MUIA_Group_Child;    t[k++].ti_Data = (ULONG)make_label2(mc_str(MC_MSG_LBL_SEP_IMAGE));
            t[k].ti_Tag = MUIA_Group_Child;    t[k++].ti_Data = (ULONG)MUI_NewObjectA(MUIC_Group, sr);
        }
        t[k].ti_Tag = MUIA_Group_Child;        t[k++].ti_Data = (ULONG)make_label2(mc_str(MC_MSG_LBL_HILITE));
        t[k].ti_Tag = MUIA_Group_Child;        t[k++].ti_Data = (ULONG)cyc_face(pm->cyc_highlight);
        t[k].ti_Tag = TAG_DONE;                t[k++].ti_Data = 0;
        grp_dots = MUI_NewObjectA(MUIC_Group, t);
    }

    {
        struct TagItem t[34];
        int k = 0;
        t[k].ti_Tag = MUIA_Frame;              t[k++].ti_Data = MUIV_Frame_Group;
        t[k].ti_Tag = MUIA_FrameTitle;         t[k++].ti_Data = (ULONG)mc_str(MC_MSG_GRP_MC);
        t[k].ti_Tag = MUIA_Background;         t[k++].ti_Data = MUII_GroupBack;
        t[k].ti_Tag = MUIA_Group_Columns;      t[k++].ti_Data = 2;
        t[k].ti_Tag = MUIA_Group_HorizSpacing; t[k++].ti_Data = 8;
        t[k].ti_Tag = MUIA_Group_VertSpacing;  t[k++].ti_Data = 4;
        t[k].ti_Tag = MUIA_Group_Child;        t[k++].ti_Data = (ULONG)make_label2(mc_str(MC_MSG_LBL_HOTKEY));
        t[k].ti_Tag = MUIA_Group_Child;        t[k++].ti_Data = (ULONG)pm->str_popkey;
        t[k].ti_Tag = MUIA_Group_Child;        t[k++].ti_Data = (ULONG)make_label2(mc_str(MC_MSG_LBL_DEF_VIEW));
        t[k].ti_Tag = MUIA_Group_Child;        t[k++].ti_Data = (ULONG)cyc_face(pm->cyc_mode);
        t[k].ti_Tag = MUIA_Group_Child;        t[k++].ti_Data = (ULONG)make_label(mc_str(MC_MSG_LBL_OPS_REFRESH));
        t[k].ti_Tag = MUIA_Group_Child;        t[k++].ti_Data = (ULONG)make_left_row(pm->chk_ops_refresh);
        add_child(t, &k, make_label(mc_str(MC_MSG_LBL_MC_ICON)), TRUE);
        add_child(t, &k, make_left_row(pm->chk_mcicon), TRUE);
        t[k].ti_Tag = TAG_DONE;                t[k++].ti_Data = 0;
        grp_mc = MUI_NewObjectA(MUIC_Group, t);
    }

    {
        struct TagItem t[40];
        int k = 0;
        t[k].ti_Tag = MUIA_Frame;              t[k++].ti_Data = MUIV_Frame_Group;
        t[k].ti_Tag = MUIA_FrameTitle;         t[k++].ti_Data = (ULONG)mc_str(MC_MSG_GRP_BAR);
        t[k].ti_Tag = MUIA_Background;         t[k++].ti_Data = MUII_GroupBack;
        t[k].ti_Tag = MUIA_Group_Columns;      t[k++].ti_Data = 2;
        t[k].ti_Tag = MUIA_Group_HorizSpacing; t[k++].ti_Data = 8;
        t[k].ti_Tag = MUIA_Group_VertSpacing;  t[k++].ti_Data = 4;
        {
            static const McStrId bar_ids[3] = { MC_MSG_LBL_BAR_OPS, MC_MSG_LBL_BAR_THUMBS, MC_MSG_LBL_BAR_MAP };
            int i;
            for (i = 0; i < 3; i++) {
                t[k].ti_Tag = MUIA_Group_Child; t[k++].ti_Data = (ULONG)make_label2(mc_str(bar_ids[i]));
                t[k].ti_Tag = MUIA_Group_Child; t[k++].ti_Data = (ULONG)make_bar_row(pm, i);
            }
            for (i = 0; i < g_plug_count; i++) {
                t[k].ti_Tag = MUIA_Group_Child; t[k++].ti_Data = (ULONG)make_label(plugin_label(i));
                t[k].ti_Tag = MUIA_Group_Child; t[k++].ti_Data = (ULONG)make_left_row(pm->chk_plug[i]);
            }
        }
        t[k].ti_Tag = MUIA_Group_Child;        t[k++].ti_Data = (ULONG)make_label2(mc_str(MC_MSG_LBL_BAR_LOOK));
        t[k].ti_Tag = MUIA_Group_Child;        t[k++].ti_Data = (ULONG)cyc_face(pm->cyc_bar_look);
        t[k].ti_Tag = MUIA_Group_Child;        t[k++].ti_Data = (ULONG)make_label2(mc_str(MC_MSG_LBL_SCRBAR_OFF));
        t[k].ti_Tag = MUIA_Group_Child;        t[k++].ti_Data = (ULONG)pm->sld_sboffset;
        t[k].ti_Tag = TAG_DONE;                t[k++].ti_Data = 0;
        grp_bar = MUI_NewObjectA(MUIC_Group, t);
    }

    {
        struct TagItem tt[5];
        tt[0].ti_Tag = MUIA_Frame;         tt[0].ti_Data = MUIV_Frame_Text;
        tt[1].ti_Tag = MUIA_Background;    tt[1].ti_Data = MUII_TextBack;
        tt[2].ti_Tag = MUIA_Text_PreParse; tt[2].ti_Data = (ULONG)"\33c";
        tt[3].ti_Tag = MUIA_Text_Contents; tt[3].ti_Data = (ULONG)mc_str(MC_MSG_PREFS_HINT);
        tt[4].ti_Tag = TAG_DONE;           tt[4].ti_Data = 0;
        txt_hint = MUI_NewObjectA(MUIC_Text, tt);
    }

    pm->btn_sys = NULL;
    pm->chk_update = pm->btn_update = NULL;
    /* The sections follow what is set, and the list on the left can name them in full. */
    sec_titles[n_sec] = mc_str(MC_MSG_TAB_GENERAL);
    sec_pages[n_sec++] = make_page(grp_layout, extra ? NULL : txt_hint, NULL);
    sec_titles[n_sec] = mc_str(MC_MSG_SEC_STYLE);
    sec_pages[n_sec++] = make_page(grp_preset, grp_bg, NULL);
    sec_titles[n_sec] = mc_str(MC_MSG_SEC_ICONS);
    sec_pages[n_sec++] = make_page(grp_icons, extra ? NULL : grp_dots, NULL);
    sec_titles[n_sec] = mc_str(MC_MSG_GRP_LABELS_SHORT);
    sec_pages[n_sec++] = make_page(grp_lbl, NULL, NULL);
    memset(g_dplug_chk, 0, sizeof(g_dplug_chk));
    sec_pages[n_sec] = make_plugins_page(pm);
    if (sec_pages[n_sec]) sec_titles[n_sec++] = mc_str(MC_MSG_SEC_PLUGINS);
    if (extra) {
        /* open windows, Ops and the screen bar belong to the program, not to this Dock */
        leave_out(txt_hint);
        leave_out(grp_dots);
        leave_out(grp_behav);
        leave_out(grp_pv);
        leave_out(grp_mc);
        leave_out(grp_bar);
    } else {
        sec_titles[n_sec] = mc_str(MC_MSG_SEC_WINDOWS);
        sec_pages[n_sec++] = make_page(grp_behav, grp_pv, NULL);
        sec_titles[n_sec] = "Ops";
        sec_pages[n_sec++] = make_page(grp_mc, NULL, NULL);
        sec_titles[n_sec] = mc_str(MC_MSG_GRP_BAR);
        sec_pages[n_sec++] = make_page(grp_bar, make_hint(mc_str(MC_MSG_BAR_HINT)), NULL);
        sec_pages[n_sec] = make_system_page(pm);
        if (sec_pages[n_sec]) sec_titles[n_sec++] = mc_str(MC_MSG_SEC_SYSTEM);
    }
    sec_titles[n_sec] = NULL;

    {
        struct TagItem t[14];
        ULONG page = pm->rebuilding ? g_reg_page : 0UL;
        int k = 0, i;
        if (page >= (ULONG)n_sec) page = 0;

        t[k].ti_Tag = MUIA_Group_PageMode;    t[k++].ti_Data = TRUE;
        for (i = 0; i < n_sec; i++) add_child(t, &k, sec_pages[i], TRUE);
        t[k].ti_Tag = MUIA_Group_ActivePage;  t[k++].ti_Data = page;
        t[k].ti_Tag = TAG_DONE;               t[k].ti_Data = 0;
        grp_pages = MUI_NewObjectA(MUIC_Group, t);
        g_reg_pages = grp_pages;

        t[0].ti_Tag = MUIA_Frame;             t[0].ti_Data = MUIV_Frame_InputList;
        t[1].ti_Tag = MUIA_List_SourceArray;  t[1].ti_Data = (ULONG)sec_titles;
        t[2].ti_Tag = MUIA_List_AdjustWidth;  t[2].ti_Data = TRUE;
        t[3].ti_Tag = MUIA_List_Active;       t[3].ti_Data = page;
        t[4].ti_Tag = TAG_DONE;               t[4].ti_Data = 0;
        lst_sec = MUI_NewObjectA(MUIC_List, t);

        t[0].ti_Tag = MUIA_Listview_List;        t[0].ti_Data = (ULONG)lst_sec;
        t[1].ti_Tag = MUIA_Listview_ScrollerPos; t[1].ti_Data = MUIV_Listview_ScrollerPos_None;
        t[2].ti_Tag = MUIA_CycleChain;           t[2].ti_Data = 1;
        t[3].ti_Tag = TAG_DONE;                  t[3].ti_Data = 0;
        lv_sec = MUI_NewObjectA(MUIC_Listview, t);
        if (lst_sec && grp_pages) mui_notify_page(lst_sec, grp_pages);

        t[0].ti_Tag = MUIA_Group_Horiz;     t[0].ti_Data = TRUE;
        t[1].ti_Tag = MUIA_Group_Spacing;   t[1].ti_Data = 8;
        t[2].ti_Tag = MUIA_Group_Child;     t[2].ti_Data = (ULONG)lv_sec;
        t[3].ti_Tag = MUIA_Group_Child;     t[3].ti_Data = (ULONG)grp_pages;
        t[4].ti_Tag = TAG_DONE;             t[4].ti_Data = 0;
        grp_main = MUI_NewObjectA(MUIC_Group, t);
    }

    {
        struct TagItem t[8];
        t[0].ti_Tag = MUIA_Group_Horiz;     t[0].ti_Data = TRUE;
        t[1].ti_Tag = MUIA_Group_SameWidth; t[1].ti_Data = TRUE;
        t[2].ti_Tag = MUIA_Group_Spacing;   t[2].ti_Data = 8;
        t[3].ti_Tag = MUIA_Group_Child;     t[3].ti_Data = (ULONG)pm->btn_save;
        t[4].ti_Tag = MUIA_Group_Child;     t[4].ti_Data = (ULONG)pm->btn_use;
        t[5].ti_Tag = MUIA_Group_Child;     t[5].ti_Data = (ULONG)pm->btn_test;
        t[6].ti_Tag = MUIA_Group_Child;     t[6].ti_Data = (ULONG)pm->btn_cancel;
        t[7].ti_Tag = TAG_DONE;             t[7].ti_Data = 0;
        grp_btns = MUI_NewObjectA(MUIC_Group, t);
    }

    {
        struct TagItem t[8];
        int k = 0;
        t[k].ti_Tag = MUIA_Group_VertSpacing; t[k++].ti_Data = 6;
        if (pm->cyc_target) {
            struct TagItem rt[4];
            rt[0].ti_Tag = MUIA_Group_Horiz; rt[0].ti_Data = TRUE;
            rt[1].ti_Tag = MUIA_Group_Child; rt[1].ti_Data = (ULONG)make_label2(mc_str(MC_MSG_LBL_PREFS_DOCK));
            rt[2].ti_Tag = MUIA_Group_Child; rt[2].ti_Data = (ULONG)cyc_face(pm->cyc_target);
            rt[3].ti_Tag = TAG_DONE;         rt[3].ti_Data = 0;
            t[k].ti_Tag = MUIA_Group_Child;   t[k++].ti_Data = (ULONG)MUI_NewObjectA(MUIC_Group, rt);
        }
        t[k].ti_Tag = MUIA_Group_Child;       t[k++].ti_Data = (ULONG)grp_main;
        t[k].ti_Tag = MUIA_Group_Child;       t[k++].ti_Data = (ULONG)grp_btns;
        t[k].ti_Tag = TAG_DONE;               t[k++].ti_Data = 0;
        root = MUI_NewObjectA(MUIC_Group, t);
    }

    {
        struct TagItem wt[5];
        wt[0].ti_Tag = MUIA_Window_Title;      wt[0].ti_Data = (ULONG)mc_str(MC_MSG_PREFS_TITLE);
        wt[1].ti_Tag = MUIA_Window_ID;         wt[1].ti_Data = 0x4D435053UL;
        wt[2].ti_Tag = MUIA_Window_RootObject; wt[2].ti_Data = (ULONG)root;
        wt[3].ti_Tag = TAG_DONE;               wt[3].ti_Data = 0;
        pm->win = MUI_NewObjectA(MUIC_Window, wt);
    }

    /* The menus and keys the Amiga style guide gives a commodity's settings window. */
    mi_about     = make_menu_item(mc_str(MC_MSG_ABOUT), "?");
    mi_hide      = make_menu_item(mc_str(MC_MSG_MENU_HIDE), "H");
    mi_quit      = make_menu_item(mc_str(MC_MSG_MENU_QUIT), "Q");
    mi_defaults  = make_menu_item(mc_str(MC_MSG_MENU_DEFAULTS), "D");
    mi_lastsaved = make_menu_item(mc_str(MC_MSG_MENU_LASTSAVED), "L");
    mi_restore   = make_menu_item(mc_str(MC_MSG_MENU_RESTORE), "R");
    {
        struct TagItem t[3];
        t[0].ti_Tag = MUIA_Family_Child;
        t[0].ti_Data = (ULONG)make_menu(mc_str(MC_MSG_MENU_PROJECT), mi_about, mi_hide, mi_quit);
        t[1].ti_Tag = MUIA_Family_Child;
        t[1].ti_Data = (ULONG)make_menu(mc_str(MC_MSG_MENU_EDIT), mi_defaults, mi_lastsaved, mi_restore);
        t[2].ti_Tag = TAG_DONE; t[2].ti_Data = 0;
        menustrip = MUI_NewObjectA(MUIC_Menustrip, t);
    }

    {
        struct TagItem at[8];
        at[0].ti_Tag = MUIA_Application_Title;   at[0].ti_Data = (ULONG)"Amigravity Prefs";
        at[1].ti_Tag = MUIA_Application_Version; at[1].ti_Data = (ULONG)MC_VERTAG;
        at[2].ti_Tag = MUIA_Application_Author;  at[2].ti_Data = (ULONG)MC_AUTHOR;
        at[3].ti_Tag = MUIA_Application_Base;    at[3].ti_Data = (ULONG)"AMIGRAVITY";
        at[4].ti_Tag = MUIA_Application_Window;  at[4].ti_Data = (ULONG)pm->win;
        at[5].ti_Tag = menustrip ? MUIA_Application_Menustrip : TAG_IGNORE;
        at[5].ti_Data = (ULONG)menustrip;
        at[6].ti_Tag = TAG_DONE;                 at[6].ti_Data = 0;
        pm->app = MUI_NewObjectA(MUIC_Application, at);
    }

    if (!pm->app || !pm->win) {
        if (pm->app) { MUI_DisposeObject(pm->app); pm->app = NULL; pm->win = NULL; }
        pm->win = NULL;
        return FALSE;
    }

    mui_notify_retid(pm->win, MUIA_Window_CloseRequest, TRUE, pm->app, RET_PREFS_CANCEL);
    if (menustrip) {
        mui_notify_retid(mi_about, MUIA_Menuitem_Trigger, MUIV_EveryTime, pm->app, RET_PREFS_ABOUT);
        mui_notify_retid(mi_hide, MUIA_Menuitem_Trigger, MUIV_EveryTime, pm->app, RET_PREFS_CANCEL);
        mui_notify_retid(mi_quit, MUIA_Menuitem_Trigger, MUIV_EveryTime, pm->app, RET_PREFS_QUIT);
        mui_notify_retid(mi_defaults, MUIA_Menuitem_Trigger, MUIV_EveryTime, pm->app, RET_PREFS_DEFAULTS);
        mui_notify_retid(mi_lastsaved, MUIA_Menuitem_Trigger, MUIV_EveryTime, pm->app, RET_PREFS_LASTSAVED);
        mui_notify_retid(mi_restore, MUIA_Menuitem_Trigger, MUIV_EveryTime, pm->app, RET_PREFS_RESTORE);
    }
    if (pm->cyc_target) mui_notify_retid(pm->cyc_target, MUIA_Cycle_Active, MUIV_EveryTime, pm->app, RET_PREFS_TARGET);
    if (extra) {
        mui_notify_retid(pm->str_dkname, MUIA_String_Acknowledge, MUIV_EveryTime, pm->app, RET_PREFS_PREVIEW);
        mui_notify_retid(pm->cyc_dkdir, MUIA_Cycle_Active, MUIV_EveryTime, pm->app, RET_PREFS_PREVIEW);
    }
    if (pm->btn_preset) mui_notify_retid(pm->btn_preset, MUIA_Pressed, FALSE, pm->app, RET_PREFS_STYLE_SAVE);
    if (pm->cyc_preset) mui_notify_retid(pm->cyc_preset, MUIA_Cycle_Active, MUIV_EveryTime, pm->app, RET_PREFS_PRESET);
    mui_notify_retid(pm->btn_pick_wall, MUIA_Pressed, FALSE, pm->app, RET_PREFS_PICK_WALL);
    mui_notify_retid(pm->btn_clear_wall, MUIA_Pressed, FALSE, pm->app, RET_PREFS_CLEAR_WALL);
    if (pm->btn_update) mui_notify_retid(pm->btn_update, MUIA_Pressed, FALSE, pm->app, RET_PREFS_UPDATE);
    if (pm->btn_sys) mui_notify_retid(pm->btn_sys, MUIA_Pressed, FALSE, pm->app, RET_PREFS_COPY);
    mui_notify_retid(pm->btn_save, MUIA_Pressed, FALSE, pm->app, RET_PREFS_SAVE);
    mui_notify_retid(pm->btn_use, MUIA_Pressed, FALSE, pm->app, RET_PREFS_USE);
    mui_notify_retid(pm->btn_test, MUIA_Pressed, FALSE, pm->app, RET_PREFS_TEST);
    mui_notify_retid(pm->btn_cancel, MUIA_Pressed, FALSE, pm->app, RET_PREFS_CANCEL);

    /* Live preview notifications for every setting */
    mui_notify_retid(pm->chk_dock, MUIA_Selected, MUIV_EveryTime, pm->app, RET_PREFS_PREVIEW);
    mui_notify_retid(pm->cyc_style, MUIA_Cycle_Active, MUIV_EveryTime, pm->app, RET_PREFS_PREVIEW);
    mui_notify_retid(pm->cyc_pos, MUIA_Cycle_Active, MUIV_EveryTime, pm->app, RET_PREFS_PREVIEW);
    mui_notify_retid(pm->cyc_align, MUIA_Cycle_Active, MUIV_EveryTime, pm->app, RET_PREFS_PREVIEW);
    mui_notify_retid(pm->cyc_iconsz, MUIA_Cycle_Active, MUIV_EveryTime, pm->app, RET_PREFS_PREVIEW);
    mui_notify_retid(pm->sld_padding, MUIA_Slider_Level, MUIV_EveryTime, pm->app, RET_PREFS_PREVIEW);
    mui_notify_retid(pm->sld_tile_pad, MUIA_Slider_Level, MUIV_EveryTime, pm->app, RET_PREFS_PREVIEW);
    mui_notify_retid(pm->sld_spacing, MUIA_Slider_Level, MUIV_EveryTime, pm->app, RET_PREFS_PREVIEW);
    mui_notify_retid(pm->chk_labels, MUIA_Selected, MUIV_EveryTime, pm->app, RET_PREFS_PREVIEW);
    mui_notify_retid(pm->chk_labels_overlap, MUIA_Selected, MUIV_EveryTime, pm->app, RET_PREFS_PREVIEW);
    mui_notify_retid(pm->chk_tooltip, MUIA_Selected, MUIV_EveryTime, pm->app, RET_PREFS_PREVIEW);
    mui_notify_retid(pm->chk_fold, MUIA_Selected, MUIV_EveryTime, pm->app, RET_PREFS_PREVIEW);
    mui_notify_retid(pm->chk_fast, MUIA_Selected, MUIV_EveryTime, pm->app, RET_PREFS_PREVIEW);
    mui_notify_retid(pm->chk_clock, MUIA_Selected, MUIV_EveryTime, pm->app, RET_PREFS_PREVIEW);
    mui_notify_retid(pm->sld_lift, MUIA_Slider_Level, MUIV_EveryTime, pm->app, RET_PREFS_PREVIEW);
    mui_notify_retid(pm->chk_ops_refresh, MUIA_Selected, MUIV_EveryTime, pm->app, RET_PREFS_PREVIEW);
    mui_notify_retid(pm->cyc_hover_prev, MUIA_Cycle_Active, MUIV_EveryTime, pm->app, RET_PREFS_PREVIEW);
    mui_notify_retid(pm->chk_trans_icons, MUIA_Selected, MUIV_EveryTime, pm->app, RET_PREFS_PREVIEW);
    mui_notify_retid(pm->chk_group, MUIA_Selected, MUIV_EveryTime, pm->app, RET_PREFS_PREVIEW);
    mui_notify_retid(pm->cyc_slide, MUIA_Cycle_Active, MUIV_EveryTime, pm->app, RET_PREFS_PREVIEW);
    mui_notify_retid(pm->cyc_vis, MUIA_Cycle_Active, MUIV_EveryTime, pm->app, RET_PREFS_PREVIEW);
    mui_notify_retid(pm->cyc_screens, MUIA_Cycle_Active, MUIV_EveryTime, pm->app, RET_PREFS_PREVIEW);
    mui_notify_retid(pm->cyc_wins, MUIA_Cycle_Active, MUIV_EveryTime, pm->app, RET_PREFS_PREVIEW);
    mui_notify_retid(pm->chk_mcicon, MUIA_Selected, MUIV_EveryTime, pm->app, RET_PREFS_PREVIEW);
    for (bar_i = 0; bar_i < 3; bar_i++) mui_notify_retid(pm->chk_bar[bar_i], MUIA_Selected, MUIV_EveryTime, pm->app, RET_PREFS_PREVIEW);
    {
        int i;
        for (i = 0; i < g_plug_count; i++) {
            mui_notify_retid(pm->chk_plug[i], MUIA_Selected, MUIV_EveryTime, pm->app, RET_PREFS_PREVIEW);
        }
    }
    for (bar_i = 0; bar_i < g_dplug_count; bar_i++) {
        if (g_dplug_chk[bar_i]) mui_notify_retid(g_dplug_chk[bar_i], MUIA_Selected, MUIV_EveryTime, pm->app, (ULONG)(RET_PREFS_DPLUG + bar_i));
    }
    for (bar_i = 0; bar_i < 3; bar_i++) {
        mui_notify_retid(pm->str_bar[bar_i], MUIA_String_Acknowledge, MUIV_EveryTime, pm->app, RET_PREFS_PREVIEW);
        mui_notify_retid(pm->btn_bar[bar_i], MUIA_Pressed, FALSE, pm->app, (ULONG)(RET_PREFS_PICK_BAR + bar_i));
    }
    mui_notify_retid(pm->cyc_bar_look, MUIA_Cycle_Active, MUIV_EveryTime, pm->app, RET_PREFS_PREVIEW);
    mui_notify_retid(pm->sld_sboffset, MUIA_Slider_Level, MUIV_EveryTime, pm->app, RET_PREFS_PREVIEW);
    mui_notify_retid(pm->cyc_mode, MUIA_Cycle_Active, MUIV_EveryTime, pm->app, RET_PREFS_PREVIEW);
    mui_notify_retid(pm->cyc_bg, MUIA_Cycle_Active, MUIV_EveryTime, pm->app, RET_PREFS_PREVIEW);
    mui_notify_retid(pm->cyc_frame, MUIA_Cycle_Active, MUIV_EveryTime, pm->app, RET_PREFS_PREVIEW);
    mui_notify_retid(pm->sld_opacity, MUIA_Slider_Level, MUIV_EveryTime, pm->app, RET_PREFS_PREVIEW);
    mui_notify_retid(pm->sld_menu_opacity, MUIA_Slider_Level, MUIV_EveryTime, pm->app, RET_PREFS_PREVIEW);
    mui_notify_retid(pm->cyc_run_icon, MUIA_Cycle_Active, MUIV_EveryTime, pm->app, RET_PREFS_PREVIEW);
    mui_notify_retid(pm->pop_color, MUIA_Pendisplay_Spec, MUIV_EveryTime, pm->app, RET_PREFS_PREVIEW);
    mui_notify_retid(pm->str_wallpaper, MUIA_String_Contents, MUIV_EveryTime, pm->app, RET_PREFS_PREVIEW);
    mui_notify_retid(pm->str_wallpaper, MUIA_String_Acknowledge, MUIV_EveryTime, pm->app, RET_PREFS_PREVIEW);
    mui_notify_retid(pm->cyc_lbl_mode, MUIA_Cycle_Active, MUIV_EveryTime, pm->app, RET_PREFS_PREVIEW);
    mui_notify_retid(pm->pop_lbl_color, MUIA_Pendisplay_Spec, MUIV_EveryTime, pm->app, RET_PREFS_PREVIEW);
    mui_notify_retid(pm->chk_lbl_shadow, MUIA_Selected, MUIV_EveryTime, pm->app, RET_PREFS_PREVIEW);
    mui_notify_retid(pm->pop_shadow_color, MUIA_Pendisplay_Spec, MUIV_EveryTime, pm->app, RET_PREFS_PREVIEW);
    mui_notify_retid(pm->cyc_pv_style, MUIA_Cycle_Active, MUIV_EveryTime, pm->app, RET_PREFS_PREVIEW);
    mui_notify_retid(pm->cyc_dot_style, MUIA_Cycle_Active, MUIV_EveryTime, pm->app, RET_PREFS_PREVIEW);
    mui_notify_retid(pm->cyc_sep_style, MUIA_Cycle_Active, MUIV_EveryTime, pm->app, RET_PREFS_PREVIEW);
    mui_notify_retid(pm->str_sep_image, MUIA_String_Acknowledge, MUIV_EveryTime, pm->app, RET_PREFS_PREVIEW);
    mui_notify_retid(pm->btn_pick_sep, MUIA_Pressed, FALSE, pm->app, RET_PREFS_PICK_SEP);
    mui_notify_retid(pm->cyc_highlight, MUIA_Cycle_Active, MUIV_EveryTime, pm->app, RET_PREFS_PREVIEW);
    mui_notify_retid(pm->pop_dot_act, MUIA_Pendisplay_Spec, MUIV_EveryTime, pm->app, RET_PREFS_PREVIEW);
    mui_notify_retid(pm->pop_dot_run, MUIA_Pendisplay_Spec, MUIV_EveryTime, pm->app, RET_PREFS_PREVIEW);
    mui_notify_retid(pm->cyc_pv_mode, MUIA_Cycle_Active, MUIV_EveryTime, pm->app, RET_PREFS_PREVIEW);
    mui_notify_retid(pm->pop_pv_bg, MUIA_Pendisplay_Spec, MUIV_EveryTime, pm->app, RET_PREFS_PREVIEW);
    mui_notify_retid(pm->pop_pv_text, MUIA_Pendisplay_Spec, MUIV_EveryTime, pm->app, RET_PREFS_PREVIEW);
    mui_notify_retid(pm->pop_pv_hi, MUIA_Pendisplay_Spec, MUIV_EveryTime, pm->app, RET_PREFS_PREVIEW);

    set_poppen_rgb(pm->pop_color, pm->live_cfg->dock_bg_r, pm->live_cfg->dock_bg_g, pm->live_cfg->dock_bg_b);
    set_poppen_rgb(pm->pop_lbl_color, pm->live_cfg->dock_label_r, pm->live_cfg->dock_label_g, pm->live_cfg->dock_label_b);
    set_poppen_rgb(pm->pop_shadow_color, pm->live_cfg->dock_shadow_r, pm->live_cfg->dock_shadow_g, pm->live_cfg->dock_shadow_b);
    set_poppen_rgb(pm->pop_dot_act, pm->live_cfg->dot_act_r, pm->live_cfg->dot_act_g, pm->live_cfg->dot_act_b);
    set_poppen_rgb(pm->pop_dot_run, pm->live_cfg->dot_run_r, pm->live_cfg->dot_run_g, pm->live_cfg->dot_run_b);
    set_poppen_rgb(pm->pop_pv_bg, pm->live_cfg->preview_bg_r, pm->live_cfg->preview_bg_g, pm->live_cfg->preview_bg_b);
    set_poppen_rgb(pm->pop_pv_text, pm->live_cfg->preview_text_r, pm->live_cfg->preview_text_g, pm->live_cfg->preview_text_b);
    set_poppen_rgb(pm->pop_pv_hi, pm->live_cfg->preview_hi_r, pm->live_cfg->preview_hi_g, pm->live_cfg->preview_hi_b);

    {
        struct TagItem ot[2];
        ot[0].ti_Tag = MUIA_Window_Open; ot[0].ti_Data = TRUE;
        ot[1].ti_Tag = TAG_DONE;         ot[1].ti_Data = 0;
        SetAttrsA(pm->win, ot);
    }

    if (!get_mui_attr(pm->win, MUIA_Window_Open)) {
        MUI_DisposeObject(pm->app);
        pm->app = NULL;
        pm->win = NULL;
        return FALSE;
    }

    pm->is_open = TRUE;
    g_app_exists = TRUE;
    g_app = pm->app;
    g_app_win = pm->win;
    pm->sig_mask = 0;
    {
        struct MUIP_Application_NewInput ni;
        ni.MethodID = MUIM_Application_NewInput;
        ni.signal = (LONGBITS *)&pm->sig_mask;
        CallHookPkt(&OCLASS(pm->app)->cl_Dispatcher, pm->app, &ni);
    }
    prefs_to_front(pm);
    return TRUE;
}

void prefs_mui_close(McPrefsMui *pm) {
    if (!pm->is_open && !pm->app) return;
    win_mgr_set_listed_window(NULL);
    if (pm->win) {
        struct TagItem ot[2];
        ot[0].ti_Tag = MUIA_Window_Open; ot[0].ti_Data = FALSE;
        ot[1].ti_Tag = TAG_DONE;         ot[1].ti_Data = 0;
        SetAttrsA(pm->win, ot);
    }
    if (pm->app) {
        MUI_DisposeObject(pm->app);
        pm->app = NULL;
        pm->win = NULL;
    }
    while (g_left_count > 0) MUI_DisposeObject(g_left_out[--g_left_count]);
    pm->is_open = FALSE;
    g_app_exists = FALSE;
    pm->sig_mask = 0;
    if (!pm->rebuilding) {
        pm->target = 0;
        pm->live_cfg = pm->main_cfg;
    }
}

ULONG prefs_mui_sigmask(const McPrefsMui *pm) {
    return pm->is_open ? pm->sig_mask : 0UL;
}

struct Window *prefs_mui_get_window(const McPrefsMui *pm) {
    if (!pm->is_open || !pm->win) return NULL;
    return (struct Window *)get_mui_attr(pm->win, MUIA_Window_Window);
}

/* Nothing ticked hides the bar. What was on it stays noted for "Show bar icons". */
static void read_bar(McPrefsMui *pm, McConfig *cfg) {
    UBYTE icons = 0;
    BOOL any = FALSE;
    int i;
    for (i = 0; i < 3; i++) {
        if (get_mui_attr(pm->chk_bar[i], MUIA_Selected)) icons |= (UBYTE)(1 << i);
    }
    for (i = 0; i < g_plug_count; i++) {
        if (get_mui_attr(pm->chk_plug[i], MUIA_Selected)) any = TRUE;
    }
    if (!icons && !any) {
        cfg->screenbar_mode = MC_SCRBAR_OFF;
        return;
    }
    cfg->screenbar_mode = MC_SCRBAR_ONE;
    cfg->screenbar_icons = icons;
    if (g_plug_count == 0) return;
    cfg->screenbar_hide[0] = '\0';
    for (i = 0; i < g_plug_count; i++) {
        if (get_mui_attr(pm->chk_plug[i], MUIA_Selected)) continue;
        if (cfg->screenbar_hide[0]) rt_strcat_safe(cfg->screenbar_hide, ",", sizeof(cfg->screenbar_hide));
        rt_strcat_safe(cfg->screenbar_hide, g_plug_names[i], sizeof(cfg->screenbar_hide));
    }
}

static void read_widgets_to_cfg(McPrefsMui *pm, McConfig *cfg, BOOL *popkey_changed, BOOL read_popkey) {
    const char *pk;
    const char *wp;
    struct Window *w;

    cfg->dock_enabled            = (BOOL)get_mui_attr(pm->chk_dock, MUIA_Selected);
    cfg->dock_style              = (get_mui_attr(pm->cyc_style, MUIA_Cycle_Active) == 1) ? MC_DOCK_TASKBAR : MC_DOCK_MACOS;
    {
        ULONG p = get_mui_attr(pm->cyc_pos, MUIA_Cycle_Active);
        cfg->dock_pos = (p <= MC_DOCK_LEFT) ? (UBYTE)p : MC_DOCK_BOTTOM;
    }
    cfg->dock_align              = (UBYTE)get_mui_attr(pm->cyc_align, MUIA_Cycle_Active);
    if (pm->target) {
        ULONG sz = get_mui_attr(pm->cyc_iconsz, MUIA_Cycle_Active);
        const char *nm = (const char *)get_mui_attr(pm->str_dkname, MUIA_String_Contents);
        cfg->dock_icon_size = g_dk_sizes[sz < 5 ? sz : 1];
        if (nm && nm[0]) rt_strncpy(docks_name(pm->target), nm, 32);
        *docks_vertical(pm->target) = (BOOL)(get_mui_attr(pm->cyc_dkdir, MUIA_Cycle_Active) == 1);
    } else {
        cfg->dock_icon_size = idx_to_icon_size(get_mui_attr(pm->cyc_iconsz, MUIA_Cycle_Active));
    }
    cfg->dock_padding            = (UBYTE)get_mui_attr(pm->sld_padding, MUIA_Slider_Level);
    cfg->dock_tile_pad           = (UBYTE)get_mui_attr(pm->sld_tile_pad, MUIA_Slider_Level);
    cfg->dock_spacing            = (UBYTE)get_mui_attr(pm->sld_spacing, MUIA_Slider_Level);
    cfg->dock_show_labels        = (BOOL)get_mui_attr(pm->chk_labels, MUIA_Selected);
    cfg->dock_hide_labels_overlap = (BOOL)get_mui_attr(pm->chk_labels_overlap, MUIA_Selected);
    cfg->dock_tooltip            = (BOOL)get_mui_attr(pm->chk_tooltip, MUIA_Selected);
    cfg->dock_fold               = (BOOL)get_mui_attr(pm->chk_fold, MUIA_Selected);
    cfg->all_screens             = (BOOL)(get_mui_attr(pm->cyc_screens, MUIA_Cycle_Active) == 1);
    cfg->fast_draw               = (BOOL)get_mui_attr(pm->chk_fast, MUIA_Selected);
    if (pm->chk_update) cfg->update_auto = (BOOL)get_mui_attr(pm->chk_update, MUIA_Selected);
    cfg->dock_launch_clock       = (BOOL)get_mui_attr(pm->chk_clock, MUIA_Selected);
    cfg->dock_skin_lift          = (BYTE)(LONG)get_mui_attr(pm->sld_lift, MUIA_Slider_Level);
    cfg->ops_refresh             = (BOOL)get_mui_attr(pm->chk_ops_refresh, MUIA_Selected);
    cfg->dock_hover_preview      = (UBYTE)get_mui_attr(pm->cyc_hover_prev, MUIA_Cycle_Active);
    cfg->dock_transparent_icons  = (BOOL)get_mui_attr(pm->chk_trans_icons, MUIA_Selected);
    cfg->dock_group              = (BOOL)get_mui_attr(pm->chk_group, MUIA_Selected);
    cfg->dock_visibility         = (UBYTE)get_mui_attr(pm->cyc_vis, MUIA_Cycle_Active);
    cfg->dock_windows            = (UBYTE)get_mui_attr(pm->cyc_wins, MUIA_Cycle_Active);
    cfg->dock_slide              = (UBYTE)get_mui_attr(pm->cyc_slide, MUIA_Cycle_Active);
    cfg->dock_run_icon           = (UBYTE)get_mui_attr(pm->cyc_run_icon, MUIA_Cycle_Active);
    cfg->edge_raise              = (cfg->dock_visibility == MC_DOCK_VIS_EDGE_RAISE);
    cfg->dock_mc_icon            = (BOOL)get_mui_attr(pm->chk_mcicon, MUIA_Selected);
    read_bar(pm, cfg);
    {
        int i;
        for (i = 0; i < 3; i++) {
            const char *bp = (const char *)get_mui_attr(pm->str_bar[i], MUIA_String_Contents);
            rt_strncpy(cfg->bar_image[i], bp ? bp : "", sizeof(cfg->bar_image[i]));
        }
    }
    cfg->screenbar_plain         = (BOOL)(get_mui_attr(pm->cyc_bar_look, MUIA_Cycle_Active) == 1);
    cfg->screenbar_offset        = (UWORD)get_mui_attr(pm->sld_sboffset, MUIA_Slider_Level);
    cfg->mode                    = (get_mui_attr(pm->cyc_mode, MUIA_Cycle_Active) == 1) ? MC_MODE_OVERVIEW : MC_MODE_THUMBNAILS;
    cfg->dock_bg_mode            = (UBYTE)get_mui_attr(pm->cyc_bg, MUIA_Cycle_Active);
    cfg->dock_frame_style        = (UBYTE)get_mui_attr(pm->cyc_frame, MUIA_Cycle_Active);
    cfg->dock_bg_opacity         = (UBYTE)get_mui_attr(pm->sld_opacity, MUIA_Slider_Level);
    cfg->menu_opacity            = (UBYTE)get_mui_attr(pm->sld_menu_opacity, MUIA_Slider_Level);
    cfg->dock_label_custom_color = (get_mui_attr(pm->cyc_lbl_mode, MUIA_Cycle_Active) == 1);
    cfg->dock_label_shadow       = (BOOL)get_mui_attr(pm->chk_lbl_shadow, MUIA_Selected);
    cfg->dock_dot_style          = (UBYTE)(get_mui_attr(pm->cyc_dot_style, MUIA_Cycle_Active) & 3);
    cfg->dock_sep_style          = (UBYTE)get_mui_attr(pm->cyc_sep_style, MUIA_Cycle_Active);
    {
        const char *sp = (const char *)get_mui_attr(pm->str_sep_image, MUIA_String_Contents);
        rt_strncpy(cfg->dock_sep_image, sp ? sp : "", sizeof(cfg->dock_sep_image));
    }
    cfg->dock_highlight          = (UBYTE)get_mui_attr(pm->cyc_highlight, MUIA_Cycle_Active);

    if (read_popkey) {
        pk = (const char *)get_mui_attr(pm->str_popkey, MUIA_String_Contents);
        if (pk && pk[0] && rt_strcmp(pk, pm->backup_cfg.popkey) != 0) {
            rt_strncpy(cfg->popkey, pk, sizeof(cfg->popkey));
            if (popkey_changed) *popkey_changed = TRUE;
        } else if (pk && pk[0]) {
            rt_strncpy(cfg->popkey, pk, sizeof(cfg->popkey));
        }
    }

    wp = (const char *)get_mui_attr(pm->str_wallpaper, MUIA_String_Contents);
    rt_strncpy(cfg->dock_bg_image, wp ? wp : "", sizeof(cfg->dock_bg_image));

    w = prefs_mui_get_window(pm);
    read_poppen_rgb(pm->pop_color, w, &cfg->dock_bg_r, &cfg->dock_bg_g, &cfg->dock_bg_b);
    read_poppen_rgb(pm->pop_lbl_color, w, &cfg->dock_label_r, &cfg->dock_label_g, &cfg->dock_label_b);
    read_poppen_rgb(pm->pop_shadow_color, w, &cfg->dock_shadow_r, &cfg->dock_shadow_g, &cfg->dock_shadow_b);
    cfg->preview_style = (get_mui_attr(pm->cyc_pv_style, MUIA_Cycle_Active) == 1)
                         ? MC_PREVIEW_LIST : MC_PREVIEW_THUMBS;
    cfg->preview_custom_color = (get_mui_attr(pm->cyc_pv_mode, MUIA_Cycle_Active) == 1);
    if (!pm->target) {
        read_poppen_rgb(pm->pop_dot_act, w, &cfg->dot_act_r, &cfg->dot_act_g, &cfg->dot_act_b);
        read_poppen_rgb(pm->pop_dot_run, w, &cfg->dot_run_r, &cfg->dot_run_g, &cfg->dot_run_b);
        read_poppen_rgb(pm->pop_pv_bg, w, &cfg->preview_bg_r, &cfg->preview_bg_g, &cfg->preview_bg_b);
        read_poppen_rgb(pm->pop_pv_text, w, &cfg->preview_text_r, &cfg->preview_text_g, &cfg->preview_text_b);
        read_poppen_rgb(pm->pop_pv_hi, w, &cfg->preview_hi_r, &cfg->preview_hi_g, &cfg->preview_hi_b);
    }
}

/* Builds the window again; "Cancel" still goes back to the state at the first opening. */
static BOOL rebuild(McPrefsMui *pm) {
    BOOL ok;
    pm->rebuilding = TRUE;
    g_reg_page = get_mui_attr(g_reg_pages, MUIA_Group_ActivePage);
    prefs_mui_close(pm);
    ok = prefs_mui_open(pm);
    pm->rebuilding = FALSE;
    return ok;
}

void prefs_mui_show_dock(McPrefsMui *pm, int id) {
    if (pm->is_open) {
        if (pm->target == id) return;
        read_widgets_to_cfg(pm, pm->live_cfg, NULL, TRUE);
        pm->target = id;
        forget_style_choice();
        rebuild(pm);
    } else {
        pm->target = id;
    }
}

void prefs_mui_set_mcicon(McPrefsMui *pm, BOOL on) {
    struct TagItem st[2];
    if (!pm->is_open || pm->live_cfg != pm->main_cfg || !pm->chk_mcicon) return;
    st[0].ti_Tag = MUIA_Selected;   st[0].ti_Data = (ULONG)on;
    st[1].ti_Tag = TAG_DONE;
    SetAttrsA(pm->chk_mcicon, st);
}

/* The list is made anew for each object: MUI may change a tag it has handled. */
static void set_check(APTR chk, BOOL on) {
    struct TagItem st[2];
    st[0].ti_Tag = MUIA_Selected; st[0].ti_Data = (ULONG)on;
    st[1].ti_Tag = TAG_DONE;      st[1].ti_Data = 0;
    if (chk) SetAttrsA(chk, st);
}

void prefs_mui_sync_bar(McPrefsMui *pm) {
    int i;
    if (!pm->is_open || pm->live_cfg != pm->main_cfg) return;
    for (i = 0; i < 3; i++) set_check(pm->chk_bar[i], bar_icon_on(pm->main_cfg, i));
    for (i = 0; i < g_plug_count; i++) set_check(pm->chk_plug[i], bar_plug_on(pm->main_cfg, i));
}

void prefs_mui_rebuild(McPrefsMui *pm) {
    if (!pm->is_open) return;
    read_widgets_to_cfg(pm, pm->live_cfg, NULL, TRUE);
    rebuild(pm);
}

static LONG style_requester(McStrId text, McStrId gads, const char *name) {
    struct EasyStruct es;
    ULONG args[1];

    es.es_StructSize = sizeof(es);
    es.es_Flags = 0;
    es.es_Title = (UBYTE *)"Amigravity";
    es.es_TextFormat = (UBYTE *)mc_str(text);
    es.es_GadgetFormat = (UBYTE *)(gads == MC_MSG_BTN_OK ? "OK" : mc_str(gads));
    args[0] = (ULONG)name;
    return mc_easy_request(&es, args);
}

static BOOL file_there(const char *path) {
    BPTR lock = Lock((CONST_STRPTR)path, ACCESS_READ);
    if (lock) UnLock(lock);
    return (BOOL)(lock != 0);
}

/* A Workbench icon, so the style can also be started by double click. */
static void give_style_icon(const char *path) {
    char info[80];
    struct DiskObject *dobj;

    if (!IconBase) return;
    rt_strncpy(info, path, sizeof(info));
    rt_strcat_safe(info, ".info", sizeof(info));
    if (file_there(info)) return;
    dobj = GetDiskObject((CONST_STRPTR)"PROGDIR:Presets/Default");
    if (!dobj) return;
    dobj->do_CurrentX = NO_ICON_POSITION;
    dobj->do_CurrentY = NO_ICON_POSITION;
    PutDiskObject((CONST_STRPTR)path, dobj);
    FreeDiskObject(dobj);
}

/* "Save as...": the look on screen becomes a style of its own. */
static BOOL save_style_as(McPrefsMui *pm) {
    const char *typed = (const char *)get_mui_attr(pm->str_style, MUIA_String_Contents);
    char name[32], path[64];
    ULONG len, i;
    int n, k;

    rt_strncpy(name, typed ? typed : "", sizeof(name));

    /* a plain file name without spaces around it */
    for (i = 0; name[i] == ' '; i++) { }
    if (i) rt_strncpy(name, name + i, sizeof(name));
    for (len = rt_strlen(name); len && name[len - 1] == ' '; ) name[--len] = '\0';
    for (i = 0; i < len; i++)
        if (name[i] == '/' || name[i] == ':') name[i] = '-';
    if (!len || name[0] == '.' || name[0] == '_' || rt_stricmp(name, "Default") == 0 ||
        (len > 5 && rt_stricmp(name + len - 5, ".info") == 0)) {
        style_requester(MC_MSG_PRESET_FAIL, MC_MSG_BTN_OK, name);
        return FALSE;
    }

    rt_strncpy(path, "PROGDIR:Presets", sizeof(path));
    if (!file_there(path)) {
        BPTR dir = CreateDir((CONST_STRPTR)path);
        if (dir) UnLock(dir);
    }
    rt_strcat_safe(path, "/", sizeof(path));
    rt_strcat_safe(path, name, sizeof(path));
    if (file_there(path) && style_requester(MC_MSG_PRESET_ASK, MC_MSG_PRESET_ASK_GADS, name) != 1)
        return FALSE;

    read_widgets_to_cfg(pm, pm->live_cfg, NULL, TRUE);
    if (!config_save_style(pm->live_cfg, path)) {
        style_requester(MC_MSG_PRESET_FAIL, MC_MSG_BTN_OK, name);
        return FALSE;
    }
    give_style_icon(path);

    n = scan_presets();
    for (k = 0; k < n; k++) {
        if (rt_stricmp(g_preset_names[k], name) == 0) {
            g_preset_sel = (ULONG)(k + 1);
            break;
        }
    }
    g_own_look = *pm->live_cfg;
    g_own_valid = TRUE;
    return TRUE;
}

void prefs_mui_handle(McPrefsMui *pm, ULONG recvd_sigs, McPrefsResult *out_res) {
    ULONG ret;
    struct MUIP_Application_NewInput ni;
    ULONG cur_sig = recvd_sigs;
    BOOL need_preview = FALSE;
    LONG preset = -1;
    BOOL saved_style = FALSE;
    ULONG reload = 0;
    int new_target = -1;

    if (out_res) memset(out_res, 0, sizeof(*out_res));
    if (!pm->is_open || !pm->app) return;

    pm->sig_mask = cur_sig;
    ni.MethodID = MUIM_Application_NewInput;
    ni.signal = (LONGBITS *)&pm->sig_mask;

    while (pm->is_open) {
        pm->sig_mask = cur_sig;
        cur_sig = 0;
        ret = CallHookPkt(&OCLASS(pm->app)->cl_Dispatcher, pm->app, &ni);
        if (ret == 0) break;

        if (ret == RET_PREFS_PICK_WALL) {
            pick_wallpaper_file(pm);
            need_preview = TRUE;
        } else if (ret == RET_PREFS_CLEAR_WALL) {
            struct TagItem st[2];
            st[0].ti_Tag = MUIA_String_Contents; st[0].ti_Data = (ULONG)"";
            st[1].ti_Tag = TAG_DONE;             st[1].ti_Data = 0;
            SetAttrsA(pm->str_wallpaper, st);
            if (get_mui_attr(pm->cyc_bg, MUIA_Cycle_Active) == MC_BG_WALLPAPER ||
                get_mui_attr(pm->cyc_bg, MUIA_Cycle_Active) == MC_BG_SKIN) {
                st[0].ti_Tag = MUIA_Cycle_Active; st[0].ti_Data = MC_BG_AUTO;
                SetAttrsA(pm->cyc_bg, st);
            }
            need_preview = TRUE;
        } else if (ret == RET_PREFS_TARGET) {
            ULONG pick = get_mui_attr(pm->cyc_target, MUIA_Cycle_Active);
            int id = 0;
            ULONG n;
            for (n = 0; n < pick; n++) id = docks_next_id(id);
            new_target = id;
            break;
        } else if (ret == RET_PREFS_PRESET) {
            ULONG sel = get_mui_attr(pm->cyc_preset, MUIA_Cycle_Active);
            if (sel != g_preset_sel) {
                preset = (LONG)sel;
                break;
            }
        } else if (ret == RET_PREFS_STYLE_SAVE) {
            if (save_style_as(pm)) {
                saved_style = TRUE;
                break;
            }
        } else if (ret == RET_PREFS_DEFAULTS || ret == RET_PREFS_LASTSAVED || ret == RET_PREFS_RESTORE) {
            reload = ret;
            break;
        } else if (ret >= RET_PREFS_PICK_BAR && ret < RET_PREFS_PICK_BAR + 3) {
            pick_bar_image(pm, (int)(ret - RET_PREFS_PICK_BAR));
            need_preview = TRUE;
        } else if (ret >= RET_PREFS_DPLUG && ret < RET_PREFS_DPLUG + MC_PREFS_DPLUGS) {
            int i = (int)(ret - RET_PREFS_DPLUG);
            McDock *dk = dock_by_id(pm->target);
            if (dk && i < g_dplug_count && g_dplug_chk[i]) {
                g_dplug_hit[pm->target] |= 1UL << i;
                dock_set_plugin(dk, g_dplug[i], (BOOL)(get_mui_attr(g_dplug_chk[i], MUIA_Selected) != 0));
                set_check(g_dplug_chk[i], dock_has_plugin(dk, g_dplug[i]));    /* a full Dock takes no more */
            }
        } else if (ret == RET_PREFS_PICK_SEP) {
            pick_separator_file(pm);
            need_preview = TRUE;
        } else if (ret == RET_PREFS_UPDATE) {
            update_check();
        } else if (ret == RET_PREFS_ABOUT) {
            prefs_mui_about();
        } else if (ret == RET_PREFS_COPY) {
            /* with the times up to now */
            const char *text = sysinfo_text(pm->main_cfg);
            set_mui_attr(pm->lst_sys, MUIA_Floattext_Text, (ULONG)text);
            set_mui_attr(pm->txt_sys, MUIA_Text_Contents,
                         (ULONG)mc_str(sysinfo_copy(text) ? MC_MSG_SYS_COPIED : MC_MSG_SYS_NOCOPY));
        } else if (ret == RET_PREFS_PREVIEW) {
            need_preview = TRUE;
        } else if (ret == RET_PREFS_TEST) {
            /* everything as "Use" would do it, the hotkey too, but nothing is
             * written and the window stays: "Cancel" takes it all back */
            read_widgets_to_cfg(pm, pm->live_cfg, NULL, TRUE);
            pm->popkey_tested = TRUE;
            if (out_res) {
                out_res->preview_changed = TRUE;
                out_res->popkey_changed = TRUE;
            }
        } else if (ret == RET_PREFS_SAVE || ret == RET_PREFS_USE) {
            BOOL pk_chg;
            BOOL permanent = (ret == RET_PREFS_SAVE);
            read_widgets_to_cfg(pm, pm->live_cfg, NULL, TRUE);
            pk_chg = (BOOL)(pm->popkey_tested || rt_strcmp(pm->main_cfg->popkey, pm->backup_cfg.popkey) != 0);
            pm->popkey_tested = FALSE;
            config_save_prefs(pm->main_cfg, permanent);
            docks_prefs_save(permanent);
            prefs_mui_close(pm);
            if (out_res) {
                out_res->closed = TRUE;
                out_res->applied = TRUE;
                out_res->saved_permanent = permanent;
                out_res->popkey_changed = pk_chg;
            }
            return;
        } else if (ret == RET_PREFS_CANCEL || ret == RET_PREFS_QUIT ||
                   ret == (ULONG)MUIV_Application_ReturnID_Quit) {
            *pm->main_cfg = pm->backup_cfg;
            docks_prefs_cancel();
            undo_dock_plugins();
            prefs_mui_close(pm);
            if (out_res) {
                out_res->closed = TRUE;
                out_res->applied = FALSE;
                out_res->popkey_changed = pm->popkey_tested;
                out_res->quit = (ret == RET_PREFS_QUIT);
            }
            pm->popkey_tested = FALSE;
            return;
        }
    }

    if (new_target >= 0 && pm->is_open) {
        prefs_mui_show_dock(pm, new_target);
        if (out_res) out_res->preview_changed = TRUE;
        return;
    }

    if (saved_style && pm->is_open) {
        rebuild(pm);   /* the new name joins the cycle */
        return;
    }

    if ((preset >= 0 || reload) && pm->is_open) {
        /* Change the settings and build the window again from the result. */
        read_widgets_to_cfg(pm, pm->live_cfg, NULL, TRUE);
        if (preset >= 0) {
            apply_style(pm, (ULONG)preset);
        } else if (reload == RET_PREFS_RESTORE) {
            if (pm->target) docks_prefs_restore(pm->target);
            else *pm->main_cfg = pm->backup_cfg;
        } else if (pm->target) {
            docks_look_defaults(pm->target, reload == RET_PREFS_LASTSAVED);
        } else {
            config_init_defaults(pm->live_cfg);
            if (reload == RET_PREFS_LASTSAVED) config_apply_preset(pm->live_cfg, "ENVARC:Amigravity.prefs");
        }
        if (reload) forget_style_choice();
        rebuild(pm);
        if (out_res) out_res->preview_changed = TRUE;
        return;
    }

    if (need_preview && pm->is_open) {
        read_widgets_to_cfg(pm, pm->live_cfg, NULL, FALSE);
        if (out_res) out_res->preview_changed = TRUE;
    }
}

/* A help bubble; returns the object, for use inside other calls. */
static APTR with_help(APTR o, McStrId text) {
    struct TagItem t[2];
    t[0].ti_Tag = MUIA_ShortHelp; t[0].ti_Data = (ULONG)mc_str(text);
    t[1].ti_Tag = TAG_DONE;       t[1].ti_Data = 0;
    if (o) SetAttrsA(o, t);
    return o;
}

#define ITEM_ROWS 8   /* text fields of the item settings window */
#define RET_ITEM_PICK 2000

BOOL prefs_mui_edit_item(struct Screen *scr, const char *name, char *path, ULONG path_max,
                         McItemExtra *x) {
    static const char *drop_entries[4], *cap_entries[4];
    /* label, program, icon, middle, menu name, menu command, drop command */
    static const McStrId labels[ITEM_ROWS] = {
        MC_MSG_IT_LABEL, MC_MSG_IT_PROGRAM, MC_MSG_IT_ICON, MC_MSG_IT_MIDDLE,
        MC_MSG_IT_MENU_NAME, MC_MSG_IT_MENU_CMD, MC_MSG_IT_DROP_CMD, MC_MSG_IT_OPEN
    };
    static const McStrId help[ITEM_ROWS] = {
        MC_MSG_HELP_IT_LABEL, MC_MSG_HELP_IT_PROGRAM, MC_MSG_HELP_IT_ICON, MC_MSG_HELP_IT_MIDDLE,
        MC_MSG_HELP_IT_MENU_NAME, MC_MSG_HELP_IT_MENU_CMD, MC_MSG_HELP_IT_DROP_CMD, MC_MSG_HELP_IT_OPEN
    };
    static const UBYTE has_pick[ITEM_ROWS] = { 0, 1, 1, 1, 0, 1, 1, 1 };
    struct { char *buf; ULONG len; } field[ITEM_ROWS];
    APTR str[ITEM_ROWS], pick[ITEM_ROWS], cyc_drop = NULL, cyc_cap;
    BOOL shown[ITEM_ROWS], plugin;
    APTR btn_ok, btn_cancel, grp_form, grp_btns, root, win, app;
    char title[96];
    BOOL accepted = FALSE;
    int i, k;

    if (!UtilityBase) UtilityBase = OpenLibrary((CONST_STRPTR)"utility.library", 37);
    if (!MUIMasterBase) MUIMasterBase = OpenLibrary((CONST_STRPTR)MUIMASTER_NAME, MUIMASTER_VMIN);
    if (!MUIMasterBase || !UtilityBase || !path || !x) return FALSE;

    field[0].buf = x->label;      field[0].len = sizeof(x->label);
    field[1].buf = path;          field[1].len = path_max;
    field[2].buf = x->icon;       field[2].len = sizeof(x->icon);
    field[3].buf = x->middle;     field[3].len = sizeof(x->middle);
    field[4].buf = x->menu_label; field[4].len = sizeof(x->menu_label);
    field[5].buf = x->menu_cmd;   field[5].len = sizeof(x->menu_cmd);
    field[6].buf = x->drop_cmd;   field[6].len = sizeof(x->drop_cmd);
    field[7].buf = x->open;       field[7].len = sizeof(x->open);
    /* What is dropped on a plugin is its own business; the program to open is a matter
     * of plugins, and only of those that open one. Its own file is not to be edited. */
    plugin = dplug_is_plugin(path);
    for (i = 0; i < ITEM_ROWS; i++) shown[i] = TRUE;
    shown[1] = shown[6] = (BOOL)!plugin;
    shown[7] = (BOOL)(plugin && dplug_opens_program(path));

    g_pick_count = 0;
    drop_entries[0] = mc_str(MC_MSG_IT_DROP_ADD);
    drop_entries[1] = mc_str(MC_MSG_IT_DROP_OPEN);
    drop_entries[2] = mc_str(MC_MSG_IT_DROP_RUN);
    drop_entries[3] = NULL;
    cap_entries[0] = mc_str(MC_MSG_CAP_COMMON);
    cap_entries[1] = mc_str(MC_MSG_CAP_SHOW);
    cap_entries[2] = mc_str(MC_MSG_CAP_HIDE);
    cap_entries[3] = NULL;
    cyc_cap = make_cycle(cap_entries, (ULONG)(x->caption % 3));
    if (shown[6]) cyc_drop = make_cycle(drop_entries, (ULONG)(x->drop_mode % 3));
    with_help(cyc_cap, MC_MSG_HELP_IT_CAPTION);
    with_help(cyc_drop, MC_MSG_HELP_IT_DROP);
    btn_ok = make_button(mc_str(MC_MSG_BTN_OK));
    btn_cancel = make_button(mc_str(MC_MSG_BTN_CANCEL));

    {
        struct TagItem t[3 + 2 * (ITEM_ROWS + 2) + 4];
        k = 0;
        t[k].ti_Tag = MUIA_Group_Columns; t[k++].ti_Data = 2;
        for (i = 0; i < ITEM_ROWS; i++) {
            APTR row;
            str[i] = pick[i] = NULL;
            if (!shown[i]) continue;
            str[i] = with_help(make_string(field[i].buf, (LONG)(field[i].len - 1)), help[i]);
            pick[i] = has_pick[i] ? with_help(make_compact_button("..."), help[i]) : NULL;
            if (pick[i]) {
                struct TagItem rt[5];
                rt[0].ti_Tag = MUIA_Group_Horiz;   rt[0].ti_Data = TRUE;
                rt[1].ti_Tag = MUIA_Group_Spacing; rt[1].ti_Data = 2;
                rt[2].ti_Tag = MUIA_Group_Child;   rt[2].ti_Data = (ULONG)str[i];
                rt[3].ti_Tag = MUIA_Group_Child;   rt[3].ti_Data = (ULONG)pick[i];
                rt[4].ti_Tag = TAG_DONE;           rt[4].ti_Data = 0;
                row = MUI_NewObjectA(MUIC_Group, rt);
            } else {
                row = str[i];
            }
            /* the drop choice sits above the command it may use */
            if (i == 6) {
                t[k].ti_Tag = MUIA_Group_Child; t[k++].ti_Data = (ULONG)with_help(make_label2(mc_str(MC_MSG_IT_DROP)), MC_MSG_HELP_IT_DROP);
                t[k].ti_Tag = MUIA_Group_Child; t[k++].ti_Data = (ULONG)cyc_face(cyc_drop);
            }
            t[k].ti_Tag = MUIA_Group_Child; t[k++].ti_Data = (ULONG)with_help(make_label2(mc_str(labels[i])), help[i]);
            t[k].ti_Tag = MUIA_Group_Child; t[k++].ti_Data = (ULONG)row;
            if (i == 0) {
                t[k].ti_Tag = MUIA_Group_Child; t[k++].ti_Data = (ULONG)with_help(make_label2(mc_str(MC_MSG_IT_CAPTION)), MC_MSG_HELP_IT_CAPTION);
                t[k].ti_Tag = MUIA_Group_Child; t[k++].ti_Data = (ULONG)cyc_face(cyc_cap);
            }
        }
        t[k].ti_Tag = TAG_DONE; t[k].ti_Data = 0;
        grp_form = MUI_NewObjectA(MUIC_Group, t);
    }
    {
        struct TagItem t[4];
        t[0].ti_Tag = MUIA_Group_Horiz; t[0].ti_Data = TRUE;
        t[1].ti_Tag = MUIA_Group_Child; t[1].ti_Data = (ULONG)btn_ok;
        t[2].ti_Tag = MUIA_Group_Child; t[2].ti_Data = (ULONG)btn_cancel;
        t[3].ti_Tag = TAG_DONE;         t[3].ti_Data = 0;
        grp_btns = MUI_NewObjectA(MUIC_Group, t);
    }
    {
        struct TagItem t[3];
        t[0].ti_Tag = MUIA_Group_Child; t[0].ti_Data = (ULONG)grp_form;
        t[1].ti_Tag = MUIA_Group_Child; t[1].ti_Data = (ULONG)grp_btns;
        t[2].ti_Tag = TAG_DONE;         t[2].ti_Data = 0;
        root = MUI_NewObjectA(MUIC_Group, t);
    }
    rt_strncpy(title, mc_str(MC_MSG_IT_TITLE), sizeof(title));
    rt_strcat_safe(title, name, sizeof(title));
    {
        struct TagItem wt[6];
        k = 0;
        wt[k].ti_Tag = MUIA_Window_Title;      wt[k++].ti_Data = (ULONG)title;
        wt[k].ti_Tag = MUIA_Window_ID;         wt[k++].ti_Data = 0x4D434954UL;
        wt[k].ti_Tag = MUIA_Window_Width;      wt[k++].ti_Data = 440;
        if (scr) { wt[k].ti_Tag = MUIA_Window_Screen; wt[k++].ti_Data = (ULONG)scr; }
        wt[k].ti_Tag = MUIA_Window_RootObject; wt[k++].ti_Data = (ULONG)root;
        wt[k].ti_Tag = TAG_DONE;               wt[k].ti_Data = 0;
        win = MUI_NewObjectA(MUIC_Window, wt);
    }
    {
        struct TagItem at[4];
        at[0].ti_Tag = MUIA_Application_Title;  at[0].ti_Data = (ULONG)"Amigravity Prefs";
        at[1].ti_Tag = MUIA_Application_Base;   at[1].ti_Data = (ULONG)"MCITEM";
        at[2].ti_Tag = MUIA_Application_Window; at[2].ti_Data = (ULONG)win;
        at[3].ti_Tag = TAG_DONE;                at[3].ti_Data = 0;
        app = MUI_NewObjectA(MUIC_Application, at);
    }
    if (!app || !win) {
        if (app) MUI_DisposeObject(app);
        return FALSE;
    }

    mui_notify_retid(win, MUIA_Window_CloseRequest, TRUE, app, RET_PREFS_CANCEL);
    mui_notify_retid(btn_ok, MUIA_Pressed, FALSE, app, RET_PREFS_USE);
    mui_notify_retid(btn_cancel, MUIA_Pressed, FALSE, app, RET_PREFS_CANCEL);
    for (i = 0; i < ITEM_ROWS; i++) {
        if (pick[i]) mui_notify_retid(pick[i], MUIA_Pressed, FALSE, app, (ULONG)(RET_ITEM_PICK + i));
    }

    {
        struct TagItem ot[2];
        ot[0].ti_Tag = MUIA_Window_Open; ot[0].ti_Data = TRUE;
        ot[1].ti_Tag = TAG_DONE;         ot[1].ti_Data = 0;
        SetAttrsA(win, ot);
    }

    if (get_mui_attr(win, MUIA_Window_Open)) {
        ULONG sigs = 0;
        struct MUIP_Application_NewInput ni;
        ni.MethodID = MUIM_Application_NewInput;
        ni.signal = (LONGBITS *)&sigs;

        for (;;) {
            ULONG ret = CallHookPkt(&OCLASS(app)->cl_Dispatcher, app, &ni);
            if (ret == RET_PREFS_USE) {
                for (i = 0; i < ITEM_ROWS; i++) {
                    const char *val = str[i] ? (const char *)get_mui_attr(str[i], MUIA_String_Contents) : NULL;
                    if (val) rt_strncpy(field[i].buf, val, field[i].len);
                }
                if (cyc_drop) x->drop_mode = (UBYTE)get_mui_attr(cyc_drop, MUIA_Cycle_Active);
                x->caption = (UBYTE)get_mui_attr(cyc_cap, MUIA_Cycle_Active);
                accepted = TRUE;
                break;
            }
            if (ret == RET_PREFS_CANCEL || ret == (ULONG)MUIV_Application_ReturnID_Quit) break;
            if (ret >= RET_ITEM_PICK && ret < RET_ITEM_PICK + ITEM_ROWS) {
                char picked[160];
                i = (int)(ret - RET_ITEM_PICK);
                if (pick_asl_file((struct Window *)get_mui_attr(win, MUIA_Window_Window), scr,
                                  mc_str(labels[i]),
                                  (const char *)get_mui_attr(str[i], MUIA_String_Contents),
                                  (BOOL)(i == 1 || i == 7), NULL,
                                  picked, sizeof(picked))) {
                    ULONG n = rt_strlen(picked);
                    struct TagItem st[2];
                    if (n > 5 && rt_stricmp(picked + n - 5, ".info") == 0) picked[n - 5] = '\0';
                    st[0].ti_Tag = MUIA_String_Contents; st[0].ti_Data = (ULONG)picked;
                    st[1].ti_Tag = TAG_DONE;             st[1].ti_Data = 0;
                    SetAttrsA(str[i], st);
                }
                continue;
            }
            if (ret != 0) {
                sigs = 0;
                continue;
            }
            if (sigs) {
                ULONG recvd = Wait(sigs | SIGBREAKF_CTRL_C);
                if (recvd & SIGBREAKF_CTRL_C) break;
                sigs = recvd;
            } else {
                Delay(1);
            }
        }
        {
            struct TagItem ot[2];
            ot[0].ti_Tag = MUIA_Window_Open; ot[0].ti_Data = FALSE;
            ot[1].ti_Tag = TAG_DONE;         ot[1].ti_Data = 0;
            SetAttrsA(win, ot);
        }
    }

    MUI_DisposeObject(app);
    return accepted;
}
