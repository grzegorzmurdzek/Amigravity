/* Disks.mcdock: how full one disk is. A click opens it, the menu of the icon or a disk
 * dropped on it chooses another. Needs API 3. A process of its own asks the disk, so
 * that a slow one cannot stop the Dock. */
#include "mcdock_proc.h"

#include <dos/dosextens.h>
#include <exec/memory.h>
#include <exec/semaphores.h>
#include <proto/dos.h>
#include <proto/exec.h>

const char mcdock_name[] = "Disks.mcdock";
const char mcdock_id[] = "Disks.mcdock 1.0 (24.12.2026)\r\n";

#define VAR_NAME "Amigravity.disks"
#define DISKS 8
#define NAME_MAX 36

typedef struct Disks {
    McProc proc;
    struct SignalSemaphore lock;         /* for what follows */
    char disk[NAME_MAX];                 /* without the colon; "": where SYS: is */
    char list[DISKS][NAME_MAX];
    UWORD count;
    BOOL there;
    UWORD used;                          /* percent */
    ULONG free_mb10, all_mb10;           /* tenths of a MB */
    /* the Dock's side */
    char open[NAME_MAX + 2];
    ULONG drawn;
} Disks;

static BOOL g_polish;

ULONG mcdock_lib_init(void) {
    g_polish = mcdock_polish();
    return mp_libs_open();
}

void mcdock_lib_exit(void) { mp_libs_close(); }

/* ---- in the process ------------------------------------------------------ */

/* Blocks to tenths of a megabyte. */
static ULONG tenths(ULONG blocks, ULONG bytes) {
    ULONG kb;
    while (bytes > 1024) { bytes >>= 1; blocks = blocks > 0x7FFFFFFFUL ? 0xFFFFFFFFUL : blocks << 1; }
    kb = (bytes == 1024) ? blocks : blocks / (1024 / (bytes ? bytes : 512));
    return (kb >> 10) * 10 + ((kb & 1023) * 10 >> 10);
}

static void list_disks(char (*to)[NAME_MAX], UWORD *count) {
    struct DosList *dl = LockDosList(LDF_VOLUMES | LDF_READ);
    UWORD n = 0;
    while ((dl = NextDosEntry(dl, LDF_VOLUMES)) != NULL && n < DISKS) {
        const UBYTE *b = (const UBYTE *)BADDR(dl->dol_Name);
        ULONG i, len = b[0], at;
        char name[NAME_MAX];
        if (!dl->dol_Task || !len) continue;          /* not in a drive */
        if (len > NAME_MAX - 1) len = NAME_MAX - 1;
        for (i = 0; i < len; i++) name[i] = (char)b[i + 1];
        name[len] = '\0';
        /* by name */
        for (at = n; at > 0 && (to[at - 1][0] | 32) > (name[0] | 32); at--) memcpy(to[at], to[at - 1], NAME_MAX);
        memcpy(to[at], name, NAME_MAX);
        n++;
    }
    UnLockDosList(LDF_VOLUMES | LDF_READ);
    *count = n;
}

static void ask_disk(Disks *d, struct InfoData *id) {
    char name[NAME_MAX + 2], full[128];
    char list[DISKS][NAME_MAX];
    UWORD count = 0;
    BPTR lock;
    BOOL ok = FALSE;

    list_disks(list, &count);
    ObtainSemaphore(&d->lock);
    name[0] = '\0';
    mp_add(name, d->disk[0] ? d->disk : "SYS", sizeof(name));
    ReleaseSemaphore(&d->lock);
    mp_add(name, ":", sizeof(name));
    full[0] = '\0';
    lock = Lock((CONST_STRPTR)name, ACCESS_READ);
    if (lock) {
        ok = (BOOL)(Info(lock, id) != 0 && id->id_NumBlocks > 0);
        if (!NameFromLock(lock, (STRPTR)full, sizeof(full))) full[0] = '\0';
        UnLock(lock);
    }
    ObtainSemaphore(&d->lock);
    memcpy(d->list, list, sizeof(list));
    d->count = count;
    d->there = ok;
    if (ok) {
        ULONG all = (ULONG)id->id_NumBlocks, used = (ULONG)id->id_NumBlocksUsed;
        if (used > all) used = all;
        d->all_mb10 = tenths(all, (ULONG)id->id_BytesPerBlock);
        d->free_mb10 = tenths(all - used, (ULONG)id->id_BytesPerBlock);
        while (all > 0xFFFFFFUL) { all >>= 1; used >>= 1; }
        d->used = (UWORD)(used * 100 / all);
        if (!d->disk[0]) {
            ULONG i;
            for (i = 0; full[i] && full[i] != ':' && i < NAME_MAX - 1; i++) d->disk[i] = full[i];
            d->disk[i] = '\0';
        }
    }
    ReleaseSemaphore(&d->lock);
}

static void run(McProc *p) {
    Disks *d = (Disks *)p->data;
    struct InfoData *id = AllocVec(sizeof(*id), MEMF_PUBLIC | MEMF_CLEAR);
    while (id && !p->quit) {
        ask_disk(d, id);
        if (p->quit) break;
        Wait(SIGBREAKF_CTRL_C | SIGBREAKF_CTRL_F);
    }
    if (id) FreeVec(id);
}

/* ---- the Dock's side ----------------------------------------------------- */

ULONG mcdock_create(void) {
    Disks *d = AllocVec(sizeof(Disks), MEMF_PUBLIC | MEMF_CLEAR);
    if (!d) return 0;
    InitSemaphore(&d->lock);
    mp_load(VAR_NAME, d->disk, sizeof(d->disk));
    if (!mp_start(&d->proc, run, d)) {
        FreeVec(d);
        return 0;
    }
    return (ULONG)d;
}

void mcdock_dispose(ULONG inst) {
    Disks *d = (Disks *)inst;
    mp_stop(&d->proc);
    FreeVec(d);
}

ULONG mcdock_live(ULONG inst, struct McDockFrame *f) {
    Disks *d = (Disks *)inst;
    ULONG now;
    mp_signal(&d->proc, SIGBREAKF_CTRL_F);        /* its answer is seen next time */
    ObtainSemaphore(&d->lock);
    now = ((ULONG)d->used << 1) | 0x10000UL | (d->there != 0);
    ReleaseSemaphore(&d->lock);
    if (now == d->drawn) return 5000;
    d->drawn = now;
    return MCDOCK_LIVE_REDRAW | 1000;
}

void mcdock_draw(ULONG inst, struct McDockCanvas *c) {
    Disks *d = (Disks *)inst;
    LONG w = d->there ? 176 * d->used / 100 : 0;
    ULONG argb = d->used >= 97 ? 0xFFE5534B : d->used >= 90 ? 0xFFF0A030 : 0xFF4C9BE8;

    md_round_rect(c, 16, 50, 240, 222, 34, 0x50000000);
    md_round_rect(c, 16, 42, 240, 214, 34, 0xFF7E8796);
    md_round_rect(c, 20, 46, 236, 210, 30, 0xFFD3D9E2);
    md_round_rect(c, 20, 130, 236, 210, 30, 0xFFAEB7C4);
    md_round_rect(c, 20, 122, 236, 160, 4, 0xFFAEB7C4);
    md_round_rect(c, 36, 66, 220, 104, 14, 0xFF343A46);
    if (w > 8) md_round_rect(c, 40, 70, 40 + w, 100, 10, argb);
    md_circle(c, 206, 176, 10, d->there ? 0xFF57B95F : 0xFF8A8F98);
    md_line(c, 46, 176, 130, 176, 10, 0xFF7E8796);
}

ULONG mcdock_tick(ULONG inst) { return 0; }

static void open_it(Disks *d) {
    ObtainSemaphore(&d->lock);
    d->open[0] = '\0';
    if (d->there && d->disk[0]) {
        mp_add(d->open, d->disk, sizeof(d->open));
        mp_add(d->open, ":", sizeof(d->open));
    }
    ReleaseSemaphore(&d->lock);
}

ULONG mcdock_click(ULONG inst) {
    open_it((Disks *)inst);
    return MCDOCK_CLICK_NONE;
}

ULONG mcdock_open(ULONG inst, char *buf, ULONG size) {
    Disks *d = (Disks *)inst;
    if (!d->open[0]) return 0;
    buf[0] = '\0';
    mp_add(buf, d->open, size);
    d->open[0] = '\0';
    return 1;
}

static void choose(Disks *d, const char *name) {
    ObtainSemaphore(&d->lock);
    d->disk[0] = '\0';
    mp_add(d->disk, name, sizeof(d->disk));
    ReleaseSemaphore(&d->lock);
    mp_save(VAR_NAME, d->disk);
    d->drawn = 0;
    mp_signal(&d->proc, SIGBREAKF_CTRL_F);
}

/* What is dropped tells the disk it is on. */
ULONG mcdock_drop(ULONG inst, const struct McDockDrop *drop) {
    char full[256];
    if (drop->count < 0) return 0;
    if (drop->count > 0 && drop->args[0].wa_Lock &&
        NameFromLock(drop->args[0].wa_Lock, (STRPTR)full, sizeof(full))) {
        ULONG i;
        for (i = 0; full[i] && full[i] != ':'; i++) { }
        full[i] = '\0';
        choose((Disks *)inst, full);
    }
    return 1;
}

void mcdock_menu(ULONG inst, struct McDockMenu *m) {
    Disks *d = (Disks *)inst;
    int i;
    ObtainSemaphore(&d->lock);
    for (i = 0; i < d->count; i++) {
        mp_add(m->item[i].label, d->list[i], sizeof(m->item[i].label));
        m->item[i].check = TRUE;
        m->item[i].checked = mp_same(d->list[i], d->disk);
    }
    m->count = d->count;
    ReleaseSemaphore(&d->lock);
}

void mcdock_pick(ULONG inst, ULONG entry) {
    Disks *d = (Disks *)inst;
    char name[NAME_MAX];
    if (entry >= d->count) return;
    ObtainSemaphore(&d->lock);
    memcpy(name, d->list[entry], NAME_MAX);
    ReleaseSemaphore(&d->lock);
    choose(d, name);
}

static void amount(char *to, ULONG mb10, ULONG size) {
    char point = g_polish ? ',' : '.';
    if (mb10 >= 10240) { mp_add_tenths(to, mb10 / 1024, point, size); mp_add(to, " GB", size); }
    else { mp_add_tenths(to, mb10, point, size); mp_add(to, " MB", size); }
}

void mcdock_text(ULONG inst, char *buf, ULONG size) {
    Disks *d = (Disks *)inst;
    buf[0] = '\0';
    ObtainSemaphore(&d->lock);
    mp_add(buf, d->disk, size);
    if (d->there) {
        mp_add(buf, g_polish ? ": wolne " : ": ", size);
        amount(buf, d->free_mb10, size);
        mp_add(buf, g_polish ? " z " : " free of ", size);
        amount(buf, d->all_mb10, size);
    } else mp_add(buf, g_polish ? ": nie ma go" : ": not there", size);
    ReleaseSemaphore(&d->lock);
}
