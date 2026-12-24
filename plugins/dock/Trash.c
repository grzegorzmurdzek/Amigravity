/* Trash.mcdock: what is dropped on it goes to the Trashcan of the same disk, the one
 * Workbench uses. A click opens the trashcans that hold something, the menu empties
 * them after a question. Needs API 3. Everything on disk is done by its own process.
 *
 * Moving is a rename, so nothing is ever copied or half done. */
#include "mcdock_proc.h"

#include <dos/dosextens.h>
#include <exec/lists.h>
#include <exec/memory.h>
#include <exec/semaphores.h>
#include <proto/dos.h>
#include <proto/exec.h>
#include <proto/icon.h>
#include <proto/wb.h>
#include <workbench/workbench.h>

struct Library *IconBase;
struct Library *WorkbenchBase;

const char mcdock_name[] = "Trash.mcdock";
const char mcdock_id[] = "Trash.mcdock 1.0 (24.12.2026)\r\n";

#define CAN      "Trashcan"
#define VOL_MAX  36
#define VOLS     24
#define PATH_MAX 512

typedef struct Dropped {
    struct MinNode node;
    BPTR lock;                   /* a drawer; the thing itself when name is empty */
    char name[1];
} Dropped;

typedef struct Trash {
    McProc proc;
    struct SignalSemaphore lock;         /* for what follows */
    struct MinList jobs;
    char full[VOLS][VOL_MAX];            /* the disks with something in the trashcan */
    UWORD count;
    volatile BOOL empty_it;
    /* the Dock's side */
    char open[VOLS][VOL_MAX];
    UWORD opens;
    UWORD drawn;                         /* 1 empty, 2 full */
    LONG wait;                           /* ms to the next look at the disks */
} Trash;

static BOOL g_polish;
#define PL(p, e) (g_polish ? (p) : (e))

void mcdock_lib_exit(void) {
    if (WorkbenchBase) CloseLibrary(WorkbenchBase);
    if (IconBase) CloseLibrary(IconBase);
    WorkbenchBase = IconBase = NULL;
    mp_libs_close();
}

ULONG mcdock_lib_init(void) {
    g_polish = mcdock_polish();
    IconBase = OpenLibrary((CONST_STRPTR)"icon.library", 39);
    WorkbenchBase = OpenLibrary((CONST_STRPTR)"workbench.library", 39);
    if (mp_libs_open() && IconBase) return 1;
    mcdock_lib_exit();
    return 0;
}

/* ---- in the process: names ------------------------------------------------ */

static BOOL there(const char *path) {
    BPTR l = Lock((CONST_STRPTR)path, ACCESS_READ);
    if (l) UnLock(l);
    return (BOOL)(l != 0);
}

/* "Work:" of "Work:Texts/a"; FALSE if it has none. */
static BOOL disk_of(const char *path, char *to, ULONG size) {
    ULONG i;
    for (i = 0; path[i] && path[i] != ':'; i++) if (i + 2 < size) to[i] = path[i];
    if (path[i] != ':' || i + 2 > size) return FALSE;
    to[i] = ':';
    to[i + 1] = '\0';
    return TRUE;
}

static BOOL writable(const char *disk) {
    struct InfoData *id = AllocVec(sizeof(*id), MEMF_PUBLIC | MEMF_CLEAR);
    BPTR l = Lock((CONST_STRPTR)disk, ACCESS_READ);
    BOOL ok = (BOOL)(id && l && Info(l, id) && id->id_DiskState == ID_VALIDATED);
    if (l) UnLock(l);
    if (id) FreeVec(id);
    return ok;
}

static void tell_workbench(const char *drawer, const char *name, LONG action) {
    BPTR l;
    if (!WorkbenchBase) return;
    l = Lock((CONST_STRPTR)drawer, ACCESS_READ);
    if (!l) return;
    UpdateWorkbench((CONST_STRPTR)name, l, action);
    UnLock(l);
}

/* The trashcan of a disk, made if there is none. */
static BOOL have_can(const char *disk, char *can, ULONG size) {
    BPTR l;
    struct DiskObject *icon;

    can[0] = '\0';
    mp_add(can, disk, size);
    mp_add(can, CAN, size);
    l = Lock((CONST_STRPTR)can, ACCESS_READ);
    if (l) {
        struct FileInfoBlock *fib = AllocDosObject(DOS_FIB, NULL);
        BOOL drawer = (BOOL)(fib && Examine(l, fib) && fib->fib_DirEntryType > 0);
        if (fib) FreeDosObject(DOS_FIB, fib);
        UnLock(l);
        return drawer;
    }
    l = CreateDir((CONST_STRPTR)can);
    if (!l) return FALSE;
    UnLock(l);
    icon = GetDefDiskObject(WBGARBAGE);
    if (icon) {
        PutDiskObject((CONST_STRPTR)can, icon);
        FreeDiskObject(icon);
        tell_workbench(disk, CAN, UPDATEWB_ObjectAdded);
    }
    return TRUE;
}

/* ---- in the process: throwing away ----------------------------------------- */

/* "name", "name 2", "name 3"... : what neither has nor would hide something there. */
static BOOL free_name(const char *can, const char *name, char *out, ULONG size) {
    char path[PATH_MAX], tail[8];
    ULONG len = mp_len(name), most = len > 30 ? len : 30, stem;
    LONG n;

    for (n = 1; n < 1000; n++) {
        tail[0] = '\0';
        if (n > 1) { mp_add(tail, " ", sizeof(tail)); mp_add_num(tail, n, sizeof(tail)); }
        /* the old file system takes 30 letters, ".info" included */
        stem = len;
        if (n > 1 && stem + mp_len(tail) + 5 > most) stem = most > mp_len(tail) + 5 ? most - mp_len(tail) - 5 : 1;
        if (stem > len) stem = len;
        if (stem + mp_len(tail) + 1 > size) return FALSE;
        memcpy(out, name, stem);
        out[stem] = '\0';
        mp_add(out, tail, size);
        path[0] = '\0';
        mp_add(path, can, sizeof(path));
        if (!AddPart((STRPTR)path, (CONST_STRPTR)out, sizeof(path) - 6)) return FALSE;
        if (there(path)) continue;
        mp_add(path, ".info", sizeof(path));
        if (!there(path)) return TRUE;
    }
    return FALSE;
}

enum { DONE, IS_DISK, IS_CAN, READ_ONLY, FAILED };

static int throw_one(Dropped *d, char *shown, ULONG shown_size) {
    static const char info[] = ".info";
    char drawer[PATH_MAX], from[PATH_MAX], to[PATH_MAX], can[VOL_MAX + 12], disk[VOL_MAX + 2];
    char name[110], fresh[110];
    ULONG n;

    shown[0] = '\0';
    if (d->name[0]) {
        if (!NameFromLock(d->lock, (STRPTR)drawer, sizeof(drawer))) return FAILED;
        name[0] = '\0';
        if (mp_len(d->name) >= sizeof(name)) return FAILED;
        mp_add(name, d->name, sizeof(name));
    } else {                     /* a drawer or a disk */
        char *last;
        if (!NameFromLock(d->lock, (STRPTR)drawer, sizeof(drawer))) return FAILED;
        last = (char *)FilePart((CONST_STRPTR)drawer);
        mp_add(shown, drawer, shown_size);
        if (!*last) return IS_DISK;
        if (mp_len(last) >= sizeof(name)) return FAILED;
        name[0] = '\0';
        mp_add(name, last, sizeof(name));
        *PathPart((CONST_STRPTR)drawer) = '\0';
        shown[0] = '\0';
    }
    mp_add(shown, name, shown_size);
    UnLock(d->lock);             /* ours would stand in the way */
    d->lock = 0;

    if (!disk_of(drawer, disk, sizeof(disk))) return FAILED;
    can[0] = '\0';
    mp_add(can, disk, sizeof(can));
    mp_add(can, CAN, sizeof(can));
    from[0] = '\0';
    mp_add(from, drawer, sizeof(from));
    if (!AddPart((STRPTR)from, (CONST_STRPTR)name, sizeof(from) - 6)) return FAILED;
    n = mp_len(can);
    {
        char head[VOL_MAX + 12];
        ULONG i;
        for (i = 0; i < n && from[i]; i++) head[i] = from[i];
        head[i] = '\0';
        if (mp_same(head, can) && (!from[n] || from[n] == '/' || mp_same(from + n, info))) return IS_CAN;
    }
    if (!writable(disk)) return READ_ONLY;
    if (!have_can(disk, can, sizeof(can))) return FAILED;
    if (!free_name(can, name, fresh, sizeof(fresh))) return FAILED;
    to[0] = '\0';
    mp_add(to, can, sizeof(to));
    if (!AddPart((STRPTR)to, (CONST_STRPTR)fresh, sizeof(to) - 6)) return FAILED;
    if (!Rename((CONST_STRPTR)from, (CONST_STRPTR)to)) return FAILED;
    mp_add(from, info, sizeof(from));
    mp_add(to, info, sizeof(to));
    if (there(from)) Rename((CONST_STRPTR)from, (CONST_STRPTR)to);
    tell_workbench(drawer, name, UPDATEWB_ObjectRemoved);
    tell_workbench(can, fresh, UPDATEWB_ObjectAdded);
    return DONE;
}

static void throw_all(Trash *t) {
    char text[300], shown[80], bad[80];
    LONG failed = 0;
    int why = DONE;

    bad[0] = '\0';
    while (!t->proc.quit) {
        Dropped *d;
        int r;
        ObtainSemaphore(&t->lock);
        d = (Dropped *)RemHead((struct List *)&t->jobs);
        ReleaseSemaphore(&t->lock);
        if (!d) break;
        r = throw_one(d, shown, sizeof(shown));
        if (d->lock) UnLock(d->lock);
        FreeVec(d);
        if (r == DONE || r == IS_CAN) continue;
        if (!failed++) { why = r; mp_add(bad, shown, sizeof(bad)); }
    }
    if (!failed || t->proc.quit) return;
    text[0] = '\0';
    mp_add(text, why == IS_DISK ? PL("Kosz nie przyjmuje ca\263ych dysk\363w:\n", "The trashcan takes no whole disks:\n")
               : why == READ_ONLY ? PL("Na tym dysku nie mo\277na nic zmieni\346:\n", "Nothing can be changed on this disk:\n")
               : PL("Nie uda\263o si\352 wyrzuci\346 (mo\277e jest w u\277yciu):\n", "Could not be thrown away (perhaps it is in use):\n"),
           sizeof(text));
    mp_add(text, bad, sizeof(text));
    if (failed > 1) {
        mp_add(text, PL("\noraz innych: ", "\nand others: "), sizeof(text));
        mp_add_num(text, failed - 1, sizeof(text));
    }
    mp_ask(&t->proc, PL("Kosz", "Trashcan"), text, "_OK", NULL);
}

/* ---- in the process: what is in them --------------------------------------- */

static UWORD list_disks(char (*to)[VOL_MAX]) {
    struct DosList *dl = LockDosList(LDF_VOLUMES | LDF_READ);
    UWORD n = 0;
    while ((dl = NextDosEntry(dl, LDF_VOLUMES)) != NULL && n < VOLS) {
        const UBYTE *b = (const UBYTE *)BADDR(dl->dol_Name);
        ULONG i;
        if (!dl->dol_Task || !b[0] || b[0] > VOL_MAX - 2) continue;
        for (i = 0; i < b[0]; i++) to[n][i] = (char)b[i + 1];
        to[n][i] = '\0';
        n++;
    }
    UnLockDosList(LDF_VOLUMES | LDF_READ);
    return n;
}

typedef struct Entry {
    struct Entry *next;
    LONG type;
    char name[1];
} Entry;

/* The names in a drawer first, so that it may be changed afterwards. */
static Entry *read_drawer(const char *path) {
    struct FileInfoBlock *fib = AllocDosObject(DOS_FIB, NULL);
    BPTR l = Lock((CONST_STRPTR)path, ACCESS_READ);
    Entry *list = NULL;
    if (fib && l && Examine(l, fib)) {
        while (ExNext(l, fib)) {
            ULONG len = mp_len((const char *)fib->fib_FileName);
            Entry *e = AllocVec(sizeof(Entry) + len, MEMF_PUBLIC);
            if (!e) break;
            memcpy(e->name, fib->fib_FileName, len + 1);
            e->type = fib->fib_DirEntryType;
            e->next = list;
            list = e;
        }
    }
    if (l) UnLock(l);
    if (fib) FreeDosObject(DOS_FIB, fib);
    return list;
}

static void free_list(Entry *e) {
    while (e) { Entry *n = e->next; FreeVec(e); e = n; }
}

/* Counts what a drawer holds, or deletes it. path has room for PATH_MAX and comes back
 * as it was. A link is only a link: what it points to is left alone. */
static void walk(Trash *t, char *path, BOOL kill, LONG *things, LONG *kept, int depth) {
    Entry *list = read_drawer(path), *e;
    ULONG len = mp_len(path);

    for (e = list; e && !t->proc.quit; e = e->next) {
        BOOL kill_failed = FALSE;
        if (depth > 40 || !AddPart((STRPTR)path, (CONST_STRPTR)e->name, PATH_MAX)) {
            (*things)++; (*kept)++;
            path[len] = '\0';
            continue;
        }
        (*things)++;
        if (e->type == ST_USERDIR) walk(t, path, kill, things, kept, depth + 1);
        if (kill && !DeleteFile((CONST_STRPTR)path)) { (*kept)++; kill_failed = TRUE; }
        path[len] = '\0';
        if (kill && !depth && !kill_failed) tell_workbench(path, e->name, UPDATEWB_ObjectRemoved);
    }
    free_list(list);
}

static void look(Trash *t) {
    char (*disk)[VOL_MAX] = AllocVec(VOLS * VOL_MAX * 2, MEMF_PUBLIC | MEMF_CLEAR);
    char (*full)[VOL_MAX];
    UWORD n, i, k = 0;

    if (!disk) return;
    full = disk + VOLS;
    n = list_disks(disk);
    for (i = 0; i < n && !t->proc.quit; i++) {
        char can[VOL_MAX + 12];
        struct FileInfoBlock *fib;
        BPTR l;
        can[0] = '\0';
        mp_add(can, disk[i], sizeof(can));
        mp_add(can, ":" CAN, sizeof(can));
        l = Lock((CONST_STRPTR)can, ACCESS_READ);
        if (!l) continue;
        fib = AllocDosObject(DOS_FIB, NULL);
        if (fib && Examine(l, fib) && fib->fib_DirEntryType > 0) {
            while (ExNext(l, fib)) {
                if (mp_same((const char *)fib->fib_FileName, ".backdrop")) continue;
                memcpy(full[k++], disk[i], VOL_MAX);
                break;
            }
        }
        if (fib) FreeDosObject(DOS_FIB, fib);
        UnLock(l);
    }
    ObtainSemaphore(&t->lock);
    memcpy(t->full, full, VOLS * VOL_MAX);
    t->count = k;
    ReleaseSemaphore(&t->lock);
    FreeVec(disk);
}

static void empty_all(Trash *t) {
    char text[400], *path = AllocVec(PATH_MAX, MEMF_PUBLIC);
    char (*full)[VOL_MAX] = AllocVec(VOLS * VOL_MAX, MEMF_PUBLIC);
    LONG things = 0, kept = 0, i, n;

    if (!path || !full) goto out;
    look(t);
    memcpy(full, t->full, VOLS * VOL_MAX);       /* only this process changes them */
    n = t->count;
    for (i = 0; i < n; i++) {
        path[0] = '\0';
        mp_add(path, full[i], PATH_MAX);
        mp_add(path, ":" CAN, PATH_MAX);
        walk(t, path, FALSE, &things, &kept, 0);
    }
    text[0] = '\0';
    if (!things) {
        mp_ask(&t->proc, PL("Kosz", "Trashcan"), PL("Kosz jest pusty.", "The trashcan is empty."), "_OK", NULL);
        goto out;
    }
    mp_add(text, PL("Usun\261\346 na zawsze zawarto\266\346 kosza?\nPliki i szuflady: ",
                    "Delete what is in the trashcan for good?\nFiles and drawers: "), sizeof(text));
    mp_add_num(text, things, sizeof(text));
    mp_add(text, PL("\nDyski: ", "\nDisks: "), sizeof(text));
    for (i = 0; i < n; i++) {
        if (i) mp_add(text, ", ", sizeof(text));
        mp_add(text, full[i], sizeof(text));
    }
    mp_add(text, PL("\nTego nie mo\277na cofn\261\346.", "\nThis cannot be undone."), sizeof(text));
    if (mp_ask(&t->proc, PL("Kosz", "Trashcan"), text, PL("_Usu\361|_Anuluj", "_Delete|_Cancel"), NULL) != 1) goto out;
    things = kept = 0;
    for (i = 0; i < n && !t->proc.quit; i++) {
        path[0] = '\0';
        mp_add(path, full[i], PATH_MAX);
        mp_add(path, ":" CAN, PATH_MAX);
        walk(t, path, TRUE, &things, &kept, 0);
        path[0] = '\0';
        mp_add(path, full[i], PATH_MAX);
        mp_add(path, ":", PATH_MAX);
        tell_workbench(path, CAN, UPDATEWB_ObjectAdded);
    }
    if (kept && !t->proc.quit) {
        text[0] = '\0';
        mp_add(text, PL("Nie uda\263o si\352 usun\261\346: ", "Could not be deleted: "), sizeof(text));
        mp_add_num(text, kept, sizeof(text));
        mp_add(text, PL("\nS\261 w u\277yciu albo chronione przed usuni\352ciem.", "\nThey are in use or protected from deletion."), sizeof(text));
        mp_ask(&t->proc, PL("Kosz", "Trashcan"), text, "_OK", NULL);
    }
out:
    if (path) FreeVec(path);
    if (full) FreeVec(full);
}

static void run(McProc *p) {
    Trash *t = (Trash *)p->data;
    while (!p->quit) {
        throw_all(t);
        if (t->empty_it) { t->empty_it = FALSE; empty_all(t); }
        look(t);
        if (p->quit) break;
        Wait(SIGBREAKF_CTRL_C | SIGBREAKF_CTRL_F);
    }
}

/* ---- the Dock's side ----------------------------------------------------- */

ULONG mcdock_create(void) {
    Trash *t = AllocVec(sizeof(Trash), MEMF_PUBLIC | MEMF_CLEAR);
    if (!t) return 0;
    InitSemaphore(&t->lock);
    t->jobs.mlh_Head = (struct MinNode *)&t->jobs.mlh_Tail;
    t->jobs.mlh_TailPred = (struct MinNode *)&t->jobs.mlh_Head;
    if (!mp_start(&t->proc, run, t)) {
        FreeVec(t);
        return 0;
    }
    return (ULONG)t;
}

void mcdock_dispose(ULONG inst) {
    Trash *t = (Trash *)inst;
    Dropped *d;
    mp_stop(&t->proc);
    while ((d = (Dropped *)RemHead((struct List *)&t->jobs)) != NULL) {
        UnLock(d->lock);
        FreeVec(d);
    }
    FreeVec(t);
}

ULONG mcdock_live(ULONG inst, struct McDockFrame *f) {
    Trash *t = (Trash *)inst;
    UWORD now = t->count ? 2 : 1;
    t->wait -= f->ms;
    if (t->wait <= 0) {          /* others throw things away too, but seldom */
        t->wait = 60000;
        mp_signal(&t->proc, SIGBREAKF_CTRL_F);
    }
    if (now == t->drawn) return 1000;
    t->drawn = now;
    return MCDOCK_LIVE_REDRAW | 1000;
}

ULONG mcdock_drop(ULONG inst, const struct McDockDrop *drop) {
    Trash *t = (Trash *)inst;
    LONG i;
    for (i = 0; i < drop->count; i++) {
        const struct WBArg *a = &drop->args[i];
        const char *name = a->wa_Name ? (const char *)a->wa_Name : "";
        Dropped *d;
        if (!a->wa_Lock) continue;
        d = AllocVec(sizeof(Dropped) + mp_len(name), MEMF_PUBLIC);
        if (!d) break;
        memcpy(d->name, name, mp_len(name) + 1);
        d->lock = DupLock(a->wa_Lock);
        if (!d->lock) { FreeVec(d); continue; }
        ObtainSemaphore(&t->lock);
        AddTail((struct List *)&t->jobs, (struct Node *)&d->node);
        ReleaseSemaphore(&t->lock);
    }
    if (drop->count > 0) mp_signal(&t->proc, SIGBREAKF_CTRL_F);
    return 1;
}

/* Those that hold something, or else the one of the system disk. */
static void open_cans(Trash *t) {
    ObtainSemaphore(&t->lock);
    memcpy(t->open, t->full, sizeof(t->open));
    t->opens = t->count;
    ReleaseSemaphore(&t->lock);
    if (!t->opens) {
        t->open[0][0] = '\0';
        mp_add(t->open[0], "SYS", VOL_MAX);
        t->opens = 1;
    }
    if (t->opens > 4) t->opens = 4;
}

ULONG mcdock_click(ULONG inst) {
    open_cans((Trash *)inst);
    return MCDOCK_CLICK_NONE;
}

ULONG mcdock_open(ULONG inst, char *buf, ULONG size) {
    Trash *t = (Trash *)inst;
    if (!t->opens) return 0;
    buf[0] = '\0';
    mp_add(buf, t->open[--t->opens], size);
    mp_add(buf, ":" CAN, size);
    return 1;
}

void mcdock_menu(ULONG inst, struct McDockMenu *m) {
    mp_add(m->item[0].label, PL("Otw\363rz kosz", "Open the trashcan"), sizeof(m->item[0].label));
    mp_add(m->item[1].label, PL("Opr\363\277nij kosz...", "Empty the trashcan..."), sizeof(m->item[1].label));
    m->count = 2;
}

void mcdock_pick(ULONG inst, ULONG entry) {
    Trash *t = (Trash *)inst;
    if (entry == 0) open_cans(t);
    else if (entry == 1) {
        t->empty_it = TRUE;
        mp_signal(&t->proc, SIGBREAKF_CTRL_F);
    }
}

ULONG mcdock_tick(ULONG inst) { return 0; }

void mcdock_draw(ULONG inst, struct McDockCanvas *c) {
    Trash *t = (Trash *)inst;
    LONG i;

    md_line(c, 80, 238, 176, 238, 18, 0x50000000);
    if (t->count) {              /* paper looking out */
        md_line(c, 92, 34, 112, 84, 40, 0xFFF4F6F9);
        md_line(c, 160, 30, 146, 84, 40, 0xFFDDE3EC);
        md_line(c, 126, 22, 128, 84, 34, 0xFFFFFFFF);
        md_line(c, 118, 34, 134, 34, 5, 0xFF9AA5B5);
        md_line(c, 118, 48, 134, 48, 5, 0xFF9AA5B5);
    }
    /* the can: narrower at the bottom */
    for (i = 0; i <= 8; i++) md_round_rect(c, 48 + i * 2, 76 + i * 18, 208 - i * 2, 96 + i * 18, 6, 0xFF8C98AA);
    md_round_rect(c, 60, 214, 196, 240, 12, 0xFF76818F);
    md_line(c, 90, 108, 96, 214, 10, 0xFF5E6877);
    md_line(c, 128, 108, 128, 214, 10, 0xFF5E6877);
    md_line(c, 166, 108, 160, 214, 10, 0xFF5E6877);
    md_line(c, 74, 104, 82, 218, 5, 0xFFC2CAD6);
    if (!t->count) {
        md_round_rect(c, 100, 36, 156, 62, 12, 0xFF76818F);
        md_round_rect(c, 36, 50, 220, 78, 13, 0xFFA7B1C0);
        md_line(c, 50, 58, 206, 58, 5, 0xFFD5DBE5);
    } else md_round_rect(c, 38, 70, 218, 92, 11, 0xFFA7B1C0);
}

void mcdock_text(ULONG inst, char *buf, ULONG size) {
    Trash *t = (Trash *)inst;
    UWORD i;
    buf[0] = '\0';
    if (!t->count) { mp_add(buf, PL("Kosz: pusty", "Trashcan: empty"), size); return; }
    mp_add(buf, PL("Kosz: ", "Trashcan: "), size);
    ObtainSemaphore(&t->lock);
    for (i = 0; i < t->count; i++) {
        if (i) mp_add(buf, ", ", size);
        mp_add(buf, t->full[i], size);
    }
    ReleaseSemaphore(&t->lock);
}
