#include "docks.h"
#include "prefs_mui.h"
#include "amiga_rt.h"
#include "mc_locale.h"

#include <exec/memory.h>
#include <dos/dosextens.h>
#include <intuition/intuitionbase.h>
#include <intuition/screens.h>
#include <proto/exec.h>
#include <proto/dos.h>
#include <proto/intuition.h>

extern struct IntuitionBase *IntuitionBase;

#define LIST_ENV    "ENV:Amigravity.docks"
#define LIST_ARC    "ENVARC:Amigravity.docks"

typedef struct McExtra {
    McDock dk;
    McConfig look;           /* this Dock's own settings */
    McConfig cfg;            /* what it runs with: look, held to a launcher */
    McConfig look_bak;       /* before the preferences window changed it */
    char name_bak[32];
    BOOL vertical_bak, has_bak;
    struct MsgPort *port;    /* icons dropped on it */
    char name[32];
    BOOL vertical;
} McExtra;

static McExtra *g_x[MC_MAX_EXTRA_DOCKS];   /* slot i holds the Dock with id i+1 */
static const McConfig *g_main;

static struct Screen *front_screen(void) {
    struct Screen *scr;
    ULONG lock = LockIBase(0);
    scr = IntuitionBase->FirstScreen;
    UnlockIBase(lock);
    return scr;
}

/* "ENV:Amigravity.look1" and so on. */
static void dock_path(const char *base, int id, char *out, ULONG len) {
    char n[2];
    rt_strncpy(out, base, len);
    n[0] = (char)('0' + id);
    n[1] = '\0';
    rt_strcat_safe(out, n, len);
}

static void save_look(const McExtra *x, BOOL permanent) {
    char path[40];
    dock_path("ENV:Amigravity.look", x->dk.dock_id, path, sizeof(path));
    config_save_file(&x->look, path);
    if (permanent) {
        dock_path("ENVARC:Amigravity.look", x->dk.dock_id, path, sizeof(path));
        config_save_file(&x->look, path);
    }
}

/* A Dock that has no settings of its own yet starts from the main ones. */
static void start_look(McConfig *look) {
    *look = *g_main;
    look->dock_icon_size = 24;
    look->dock_show_labels = FALSE;
}

static BOOL read_look(McConfig *look, const char *base, int id) {
    char path[40];
    dock_path(base, id, path, sizeof(path));
    config_init_defaults(look);
    return config_apply_preset(look, path);
}

/* The Dock's own settings, turned into those of a launcher that stays put. */
static void sync_cfg(McExtra *x) {
    struct Screen *scr = front_screen();

    x->cfg = x->look;
    rt_strncpy(x->cfg.ignore_titles, g_main->ignore_titles, sizeof(x->cfg.ignore_titles));
    x->cfg.dock_enabled = TRUE;
    x->cfg.dock_style = MC_DOCK_MACOS;
    /* the side the popups open to */
    x->cfg.dock_pos = !x->vertical ? MC_DOCK_BOTTOM
                    : (scr && x->dk.free_x > scr->Width / 2) ? MC_DOCK_RIGHT : MC_DOCK_LEFT;
    x->cfg.dock_mc_icon = FALSE;
    x->cfg.dock_windows = MC_WINS_NONE;
    x->cfg.dock_visibility = MC_DOCK_VIS_NORMAL;
    x->cfg.edge_raise = FALSE;
}

/* "DOCK:id:x:y:vertical:name", the line of one Dock in the list. */
static void list_line(const McExtra *x, int id, char *line, ULONG len) {
    char nb[12];
    LONG v[3];
    int k;

    v[0] = x->dk.free_x;
    v[1] = x->dk.free_y;
    v[2] = x->vertical ? 1 : 0;
    rt_strncpy(line, "DOCK:", len);
    rt_fmt_s32(nb, id);
    rt_strcat_safe(line, nb, len);
    for (k = 0; k < 3; k++) {
        rt_strcat_safe(line, ":", len);
        rt_fmt_s32(nb, v[k]);
        rt_strcat_safe(line, nb, len);
    }
    rt_strcat_safe(line, ":", len);
    rt_strcat_safe(line, x->name, len);
    rt_strcat_safe(line, "\n", len);
}

static void save_to(const char *fname) {
    BPTR fh = Open((CONST_STRPTR)fname, MODE_NEWFILE);
    int i;

    if (!fh) return;
    for (i = 0; i < MC_MAX_EXTRA_DOCKS; i++) {
        char line[120];

        if (!g_x[i]) continue;
        list_line(g_x[i], i + 1, line, sizeof(line));
        Write(fh, line, (LONG)rt_strlen(line));
    }
    Close(fh);
}

static void save_list(void) {
    struct Process *me = (struct Process *)FindTask(NULL);
    APTR old = me->pr_WindowPtr;
    me->pr_WindowPtr = (APTR)-1L;
    save_to(LIST_ENV);
    save_to(LIST_ARC);
    me->pr_WindowPtr = old;
}

static McExtra *create(int id, const char *name, WORD x0, WORD y0, BOOL vertical) {
    McExtra *x;

    if (id < 1 || id > MC_MAX_EXTRA_DOCKS || g_x[id - 1]) return NULL;
    x = (McExtra *)AllocVec(sizeof(McExtra), MEMF_PUBLIC | MEMF_CLEAR);
    if (!x) return NULL;
    x->port = rt_create_port();
    if (!x->port) {
        FreeVec(x);
        return NULL;
    }
    rt_strncpy(x->name, name, sizeof(x->name));
    x->vertical = vertical;
    if (!read_look(&x->look, "ENV:Amigravity.look", id) &&
        !read_look(&x->look, "ENVARC:Amigravity.look", id)) {
        start_look(&x->look);
    }
    dock_init(&x->dk, &x->cfg, x->port, (UBYTE)id, x0, y0);
    x->dk.title = x->name;
    sync_cfg(x);
    g_x[id - 1] = x;
    return x;
}

static void destroy(int slot) {
    McExtra *x = g_x[slot];
    struct Message *m;

    if (!x) return;
    dock_shutdown(&x->dk);
    while ((m = GetMsg(x->port)) != NULL) ReplyMsg(m);
    rt_delete_port(x->port);
    FreeVec(x);
    g_x[slot] = NULL;
}

/* v gets id, x, y and vertical; name 32 bytes. */
static BOOL parse_line(const char *p, LONG *v, char *name) {
    int k;

    if (rt_strnicmp(p, "DOCK:", 5) != 0) return FALSE;
    p += 5;
    for (k = 0; k < 4; k++) {
        v[k] = rt_atoi(p);
        while (*p && *p != ':') p++;
        if (*p == ':') p++;
    }
    rt_strncpy(name, p, 32);
    return TRUE;
}

static void load_line(const char *p) {
    LONG v[4];
    char name[32];

    if (!parse_line(p, v, name)) return;
    create((int)v[0], name, (WORD)v[1], (WORD)v[2], v[3] != 0);
}

void docks_init(const McConfig *main_cfg) {
    char line[120];
    BPTR fh;
    LONG ch;
    int n = 0;

    g_main = main_cfg;
    fh = Open((CONST_STRPTR)LIST_ENV, MODE_OLDFILE);
    if (!fh) fh = Open((CONST_STRPTR)LIST_ARC, MODE_OLDFILE);
    if (!fh) return;
    while ((ch = FGetC(fh)) >= 0) {
        if (ch == '\n') {
            line[n] = '\0';
            load_line(line);
            n = 0;
        } else if (n + 1 < (int)sizeof(line)) {
            line[n++] = (char)ch;
        }
    }
    Close(fh);
}

void docks_shutdown(void) {
    int i;
    for (i = 0; i < MC_MAX_EXTRA_DOCKS; i++) destroy(i);
}

void docks_open_all(void) {
    int i;
    for (i = 0; i < MC_MAX_EXTRA_DOCKS; i++) {
        if (g_x[i] && !g_x[i]->dk.is_open) {
            sync_cfg(g_x[i]);
            dock_open(&g_x[i]->dk);
        }
    }
}

void docks_close_all(void) {
    int i;
    for (i = 0; i < MC_MAX_EXTRA_DOCKS; i++) {
        if (g_x[i]) dock_close(&g_x[i]->dk);
    }
}

void docks_reapply(void) {
    int i;
    for (i = 0; i < MC_MAX_EXTRA_DOCKS; i++) {
        if (g_x[i]) {
            sync_cfg(g_x[i]);
            dock_reapply_layout_and_bg(&g_x[i]->dk, TRUE);
        }
    }
}

void docks_backdrop_changed(void) {
    int i;
    for (i = 0; i < MC_MAX_EXTRA_DOCKS; i++) {
        if (g_x[i]) dock_backdrop_changed(&g_x[i]->dk);
    }
}

/* A removed Dock's items and settings must not come back with the next one. */
static void delete_files(int id) {
    static const char *const bases[4] = {
        "ENV:Amigravity.dock", "ENVARC:Amigravity.dock",
        "ENV:Amigravity.look", "ENVARC:Amigravity.look"
    };
    int b;
    for (b = 0; b < 4; b++) {
        char path[40];
        dock_path(bases[b], id, path, sizeof(path));
        DeleteFile((CONST_STRPTR)path);
    }
    dock_forget_folded(id);
}

void docks_add(void) {
    struct Screen *scr = front_screen();
    McExtra *x;
    char name[32], nb[12];
    int id;

    for (id = 1; id <= MC_MAX_EXTRA_DOCKS && g_x[id - 1]; id++) {}
    if (id > MC_MAX_EXTRA_DOCKS || !scr) {
        DisplayBeep(NULL);
        return;
    }
    delete_files(id);
    rt_strncpy(name, "Dock ", sizeof(name));
    rt_fmt_s32(nb, id + 1);
    rt_strcat_safe(name, nb, sizeof(name));
    x = create(id, name, (WORD)(scr->Width / 2 - 110 + 24 * id), (WORD)(scr->Height / 4 + 70 * id),
               FALSE);
    if (!x) return;
    save_look(x, TRUE);
    dock_open(&x->dk);
    save_list();
}

static McExtra *by_id(int id) {
    return (id >= 1 && id <= MC_MAX_EXTRA_DOCKS) ? g_x[id - 1] : NULL;
}

BOOL docks_confirm_remove(int id) {
    McExtra *x = by_id(id);
    struct EasyStruct es;
    ULONG args[1];

    if (!x) return FALSE;
    es.es_StructSize = sizeof(es);
    es.es_Flags = 0;
    es.es_Title = (UBYTE *)"Amigravity";
    es.es_TextFormat = (UBYTE *)mc_str(MC_MSG_REQ_REMOVE_DOCK);
    es.es_GadgetFormat = (UBYTE *)mc_str(MC_MSG_REQ_REMOVE_GADS);
    args[0] = (ULONG)x->name;
    return (BOOL)(mc_easy_request(&es, args) == 1);
}

/* ---- the copy of the Dock removed last --------------------------------- */

#define GONE_ENTRY  "ENVARC:Amigravity.removed"
#define GONE_ITEMS  "ENVARC:Amigravity.removed.dock"
#define GONE_LOOK   "ENVARC:Amigravity.removed.look"

static BOOL file_there(const char *path) {
    BPTR lock = Lock((CONST_STRPTR)path, ACCESS_READ);
    if (!lock) return FALSE;
    UnLock(lock);
    return TRUE;
}

static BOOL copy_file(const char *from, const char *to) {
    BPTR in, out;
    char buf[256];
    LONG got;
    BOOL ok = TRUE;

    in = Open((CONST_STRPTR)from, MODE_OLDFILE);
    if (!in) return FALSE;
    out = Open((CONST_STRPTR)to, MODE_NEWFILE);
    if (!out) {
        Close(in);
        return FALSE;
    }
    while ((got = Read(in, buf, sizeof(buf))) > 0) {
        if (Write(out, buf, got) != got) {
            ok = FALSE;
            break;
        }
    }
    if (got < 0) ok = FALSE;
    Close(out);
    Close(in);
    return ok;
}

BOOL docks_has_removed(void) {
    struct Process *me = (struct Process *)FindTask(NULL);
    APTR old = me->pr_WindowPtr;
    BOOL there;
    me->pr_WindowPtr = (APTR)-1L;
    there = file_there(GONE_ENTRY);
    me->pr_WindowPtr = old;
    return there;
}

/* FALSE when something of the Dock could not be written: then it must stay. */
static BOOL keep_copy(const McExtra *x) {
    char items[40], line[120];
    BPTR fh;
    LONG len;
    BOOL ok;
    int id = x->dk.dock_id;

    /* an empty Dock has nothing to lose: leave an older copy alone */
    if (x->dk.pinned_count == 0 && file_there(GONE_ENTRY)) return TRUE;

    /* the entry goes last and comes first: with it the copy is complete */
    DeleteFile((CONST_STRPTR)GONE_ENTRY);
    DeleteFile((CONST_STRPTR)GONE_ITEMS);
    dock_path("ENV:Amigravity.dock", id, items, sizeof(items));
    if (!file_there(items)) dock_path("ENVARC:Amigravity.dock", id, items, sizeof(items));
    if (file_there(items)) {
        if (!copy_file(items, GONE_ITEMS)) return FALSE;
    } else if (x->dk.pinned_count > 0) {
        return FALSE;
    }
    if (!config_save_file(&x->look, GONE_LOOK)) return FALSE;

    list_line(x, id, line, sizeof(line));
    len = (LONG)rt_strlen(line);
    fh = Open((CONST_STRPTR)GONE_ENTRY, MODE_NEWFILE);
    if (!fh) return FALSE;
    ok = (BOOL)(Write(fh, line, len) == len);
    Close(fh);
    if (!ok) DeleteFile((CONST_STRPTR)GONE_ENTRY);
    return ok;
}

void docks_restore(void) {
    static const char *const items_to[2] = { "ENV:Amigravity.dock", "ENVARC:Amigravity.dock" };
    static const char *const look_to[2] = { "ENV:Amigravity.look", "ENVARC:Amigravity.look" };
    struct Process *me = (struct Process *)FindTask(NULL);
    APTR old = me->pr_WindowPtr;
    McExtra *x = NULL;
    char line[120], name[32], path[40];
    LONG v[4];
    BPTR fh;
    LONG got = 0;
    BOOL ok = TRUE;
    int id, k;

    for (id = 1; id <= MC_MAX_EXTRA_DOCKS && g_x[id - 1]; id++) {}
    me->pr_WindowPtr = (APTR)-1L;
    fh = Open((CONST_STRPTR)GONE_ENTRY, MODE_OLDFILE);
    if (fh) {
        got = Read(fh, line, sizeof(line) - 1);
        Close(fh);
    }
    line[got > 0 ? got : 0] = '\0';
    for (k = 0; line[k]; k++) {
        if (line[k] == '\n') line[k] = '\0';
    }
    if (id <= MC_MAX_EXTRA_DOCKS && parse_line(line, v, name)) {
        delete_files(id);
        for (k = 0; k < 2; k++) {
            if (file_there(GONE_ITEMS)) {
                dock_path(items_to[k], id, path, sizeof(path));
                if (!copy_file(GONE_ITEMS, path)) ok = FALSE;
            }
            dock_path(look_to[k], id, path, sizeof(path));
            if (!copy_file(GONE_LOOK, path)) ok = FALSE;
        }
        if (ok) x = create(id, name, (WORD)v[1], (WORD)v[2], v[3] != 0);
    }
    me->pr_WindowPtr = old;
    if (!x) {
        DisplayBeep(NULL);   /* no room for another Dock, or the copy is damaged */
        return;
    }
    dock_open(&x->dk);
    save_list();
    me->pr_WindowPtr = (APTR)-1L;
    DeleteFile((CONST_STRPTR)GONE_ENTRY);
    DeleteFile((CONST_STRPTR)GONE_ITEMS);
    DeleteFile((CONST_STRPTR)GONE_LOOK);
    me->pr_WindowPtr = old;
}

void docks_remove(int id) {
    McExtra *x = by_id(id);
    struct Process *me = (struct Process *)FindTask(NULL);
    APTR old = me->pr_WindowPtr;
    BOOL kept;

    if (!x) return;
    me->pr_WindowPtr = (APTR)-1L;
    kept = keep_copy(x);
    me->pr_WindowPtr = old;
    if (!kept) {
        DisplayBeep(NULL);   /* better a Dock too many than one lost */
        return;
    }
    destroy(id - 1);
    delete_files(id);
    save_list();
}

/* ---- for the preferences window --------------------------------------- */

int docks_next_id(int after) {
    int id;
    for (id = after + 1; id <= MC_MAX_EXTRA_DOCKS; id++) {
        if (g_x[id - 1]) return id;
    }
    return 0;
}

char *docks_name(int id) {
    McExtra *x = by_id(id);
    return x ? x->name : NULL;
}

McConfig *docks_look(int id) {
    McExtra *x = by_id(id);
    return x ? &x->look : NULL;
}

BOOL *docks_vertical(int id) {
    McExtra *x = by_id(id);
    return x ? &x->vertical : NULL;
}

void docks_prefs_begin(void) {
    int i;
    for (i = 0; i < MC_MAX_EXTRA_DOCKS; i++) {
        McExtra *x = g_x[i];
        if (!x) continue;
        x->look_bak = x->look;
        x->vertical_bak = x->vertical;
        rt_strncpy(x->name_bak, x->name, sizeof(x->name_bak));
        x->has_bak = TRUE;
    }
}

void docks_prefs_restore(int id) {
    McExtra *x = by_id(id);
    if (!x || !x->has_bak) return;
    x->look = x->look_bak;
    x->vertical = x->vertical_bak;
    rt_strncpy(x->name, x->name_bak, sizeof(x->name));
}

void docks_prefs_cancel(void) {
    int id;
    for (id = 1; id <= MC_MAX_EXTRA_DOCKS; id++) docks_prefs_restore(id);
}

void docks_prefs_save(BOOL permanent) {
    int i;
    for (i = 0; i < MC_MAX_EXTRA_DOCKS; i++) {
        if (g_x[i]) save_look(g_x[i], permanent);
    }
    save_list();
}

void docks_look_defaults(int id, BOOL last_saved) {
    McExtra *x = by_id(id);
    if (!x) return;
    if (last_saved && read_look(&x->look, "ENVARC:Amigravity.look", id)) return;
    config_init_defaults(&x->look);
    x->look.dock_icon_size = 24;
    x->look.dock_show_labels = FALSE;
}

ULONG docks_wait_mask(void) {
    ULONG mask = 0;
    int i;

    for (i = 0; i < MC_MAX_EXTRA_DOCKS; i++) {
        const McDock *dk;
        if (!g_x[i]) continue;
        dk = &g_x[i]->dk;
        mask |= 1UL << g_x[i]->port->mp_SigBit;
        if (dk->is_open && dk->win && dk->win->UserPort) mask |= 1UL << dk->win->UserPort->mp_SigBit;
        if (dk->popup.is_open && dk->popup.win && dk->popup.win->UserPort)
            mask |= 1UL << dk->popup.win->UserPort->mp_SigBit;
        if (dk->sub_open && dk->sub_win && dk->sub_win->UserPort)
            mask |= 1UL << dk->sub_win->UserPort->mp_SigBit;
        if (dk->tt_win && dk->tt_win->UserPort) mask |= 1UL << dk->tt_win->UserPort->mp_SigBit;
        if (dk->fl_open && dk->fl_win && dk->fl_win->UserPort)
            mask |= 1UL << dk->fl_win->UserPort->mp_SigBit;
    }
    return mask;
}

static void collect(McDockActions *out, const McDockActions *act, int id) {
    if (act->new_dock) out->new_dock = TRUE;
    if (act->restore_dock) out->restore_dock = TRUE;
    if (act->edit_dock) out->edit_dock_id = (UBYTE)id;
    if (act->remove_dock) out->remove_dock_id = (UBYTE)id;
    if (act->toggle_mc) out->toggle_mc = TRUE;
    if (act->open_prefs) out->open_prefs = TRUE;
    if (act->about) out->about = TRUE;
    if (act->quit_app) out->quit_app = TRUE;
    if (act->toggle_bar) out->toggle_bar = TRUE;
}

static BOOL signalled(ULONG sigs, const struct Window *win) {
    return (BOOL)(win && win->UserPort && (sigs & (1UL << win->UserPort->mp_SigBit)) != 0);
}

void docks_handle(ULONG sigs, McDockActions *out) {
    int i;

    memset(out, 0, sizeof(*out));
    for (i = 0; i < MC_MAX_EXTRA_DOCKS; i++) {
        McExtra *x = g_x[i];
        McDock *dk;

        if (!x) continue;
        dk = &x->dk;
        if (sigs & (1UL << x->port->mp_SigBit)) dock_handle_app_messages(dk);
        if (dk->popup.is_open && signalled(sigs, dk->popup.win)) {
            McDockActions pa;
            dock_handle_popup_events(dk, &pa);
            collect(out, &pa, i + 1);
        }
        if (dk->sub_open && signalled(sigs, dk->sub_win)) dock_handle_subdock_events(dk);
        if (dk->fl_open && signalled(sigs, dk->fl_win)) dock_handle_folder_events(dk);
        if (signalled(sigs, dk->tt_win)) dock_handle_tooltip_events(dk);
        if (dk->is_open && signalled(sigs, dk->win)) {
            McDockActions ea;
            dock_handle_events(dk, &ea);
            collect(out, &ea, i + 1);
        }
        if (dk->moved && !dk->win_drag && !dk->win_follow) {
            dk->moved = FALSE;
            sync_cfg(x);   /* the other side of the screen, other popup direction */
            save_list();
        }
    }
}

void docks_handle_rmb(void) {
    int i;
    for (i = 0; i < MC_MAX_EXTRA_DOCKS; i++) {
        if (g_x[i]) dock_handle_rmb(&g_x[i]->dk);
    }
}

void docks_tick(struct Window *ov_win, struct Window *prefs_win, BOOL refresh) {
    int i;
    for (i = 0; i < MC_MAX_EXTRA_DOCKS; i++) {
        McDock *dk;
        if (!g_x[i] || !g_x[i]->dk.is_open) continue;
        dk = &g_x[i]->dk;
        if (dk->win_drag || dk->win_follow) continue;
        dock_tick(dk, ov_win, prefs_win);
        if (refresh && dk->is_open && !dk->win_drag) dock_refresh_if_changed(dk, FALSE);
    }
}

BOOL docks_any_open(void) {
    int i;
    for (i = 0; i < MC_MAX_EXTRA_DOCKS; i++) {
        if (g_x[i] && g_x[i]->dk.is_open) return TRUE;
    }
    return FALSE;
}

void docks_fast_hover(void) {
    int i;
    for (i = 0; i < MC_MAX_EXTRA_DOCKS; i++) {
        if (g_x[i]) dock_fast_hover(&g_x[i]->dk);
    }
}

BOOL docks_calm(void) {
    int i;
    for (i = 0; i < MC_MAX_EXTRA_DOCKS; i++) {
        if (g_x[i] && !dock_calm(&g_x[i]->dk)) return FALSE;
    }
    return TRUE;
}

ULONG docks_live_next_ms(void) {
    ULONG next = 0xFFFFUL;
    int i;
    for (i = 0; i < MC_MAX_EXTRA_DOCKS; i++) {
        ULONG ms = g_x[i] ? dock_live_next_ms(&g_x[i]->dk) : next;
        if (ms < next) next = ms;
    }
    return next;
}

BOOL docks_wants_live(void) {
    int i;
    for (i = 0; i < MC_MAX_EXTRA_DOCKS; i++) {
        if (g_x[i] && dock_wants_live(&g_x[i]->dk)) return TRUE;
    }
    return FALSE;
}

void docks_live(ULONG ms) {
    int i;
    for (i = 0; i < MC_MAX_EXTRA_DOCKS; i++) {
        if (g_x[i]) dock_live(&g_x[i]->dk, ms);
    }
}

BOOL docks_wants_fast_poll(void) {
    int i;
    for (i = 0; i < MC_MAX_EXTRA_DOCKS; i++) {
        if (g_x[i] && dock_wants_fast_poll(&g_x[i]->dk) && dock_pointer_near(&g_x[i]->dk)) return TRUE;
    }
    return FALSE;
}
