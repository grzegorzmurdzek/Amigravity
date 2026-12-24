/* Monitor.mcdock: how busy the processor is and how much memory is taken, as bars or,
 * after a click, the processor's last minute as a graph. Needs API 3.
 *
 * The processor is measured by looking, some 80 times a second and at uneven moments,
 * whether a task is running. Nothing else is needed: no task that burns what is left,
 * which would keep an emulator's host busy and a laptop warm. */
#include "mcdock_proc.h"

#include <devices/timer.h>
#include <exec/execbase.h>
#include <exec/interrupts.h>
#include <exec/memory.h>
#include <proto/dos.h>
#include <proto/exec.h>

const char mcdock_name[] = "Monitor.mcdock";
const char mcdock_id[] = "Monitor.mcdock 1.0 (24.12.2026)\r\n";

#define VAR_NAME "Amigravity.monitor"
#define PAST 30

enum { SHOW_CPU = 1, SHOW_CHIP = 2, SHOW_FAST = 4, GRAPH = 8 };

typedef struct Monitor {
    /* touched by the interrupt */
    struct MsgPort port;
    struct Interrupt soft;
    struct timerequest req;
    volatile BOOL stop, going;
    ULONG dice;
    volatile ULONG looks, busy;
    /* the Dock's side */
    BOOL device;
    ULONG looks0, busy0;
    UWORD cpu;                   /* percent */
    UBYTE past[PAST];            /* the newest last */
    ULONG chip_all, chip_free, fast_all, fast_free;   /* KB */
    UWORD show;
    ULONG drawn;                 /* what the picture shows, squeezed */
} Monitor;

static BOOL g_polish;

ULONG mcdock_lib_init(void) {
    g_polish = mcdock_polish();
    return mp_libs_open();
}

void mcdock_lib_exit(void) { mp_libs_close(); }

/* ---- looking at the processor --------------------------------------------- */

static void begin_io(struct IORequest *io) {
    register struct IORequest *a1 __asm__("a1") = io;
    register struct Device *dev __asm__("a0") = io->io_Device;
    __asm__ volatile ("move.l %%a6,-(%%sp)\n\t"
                      "move.l %%a0,%%a6\n\t"
                      "jsr -30(%%a6)\n\t"
                      "move.l (%%sp)+,%%a6"
                      : "+a" (a1), "+a" (dev) : : "d0", "d1", "cc", "memory");
}

static void ask_again(Monitor *m) {
    m->dice = m->dice * 69069UL + 1UL;
    m->req.tr_node.io_Command = TR_ADDREQUEST;
    m->req.tr_node.io_Flags = 0;
    m->req.tr_time.tv_secs = 0;
    m->req.tr_time.tv_micro = 8000 + ((m->dice >> 16) & 8191);
    begin_io(&m->req.tr_node);
}

/* A software interrupt. While there is nothing to do, exec keeps the last task that
 * went to sleep as the current one, and its state says that it waits. */
__attribute__((used)) void monitor_look(Monitor *m) {
    struct ExecBase *sys = SysBase;
    struct Task *t = sys->ThisTask;
    struct Node *n = m->port.mp_MsgList.lh_Head;

    if (!n->ln_Succ) return;
    n->ln_Succ->ln_Pred = n->ln_Pred;
    n->ln_Pred->ln_Succ = n->ln_Succ;
    if (m->stop) { m->going = FALSE; return; }
    m->looks++;
    if (t && t->tc_State == TS_RUN) m->busy++;
    ask_again(m);
}

__asm__("	.text\n"
        "monitor_entry:\n"
        "	movem.l	%d2-%d7/%a2-%a6,-(%sp)\n"
        "	move.l	%a1,-(%sp)\n"
        "	jsr	monitor_look\n"
        "	addq.l	#4,%sp\n"
        "	movem.l	(%sp)+,%d2-%d7/%a2-%a6\n"
        "	rts\n");
extern void monitor_entry(void);

/* ---- */

static void memory(Monitor *m) {
    m->chip_free = AvailMem(MEMF_CHIP) >> 10;
    m->fast_free = AvailMem(MEMF_FAST) >> 10;
}

ULONG mcdock_create(void) {
    Monitor *m = AllocVec(sizeof(Monitor), MEMF_PUBLIC | MEMF_CLEAR);
    char v[8];

    if (!m) return 0;
    m->show = SHOW_CPU | SHOW_CHIP | SHOW_FAST;
    if (mp_load(VAR_NAME, v, sizeof(v)) && v[0] >= 'A' && v[0] < 'A' + 16) m->show = (UWORD)(v[0] - 'A');
    if (!(m->show & 7)) m->show |= SHOW_CPU;
    m->chip_all = AvailMem(MEMF_CHIP | MEMF_TOTAL) >> 10;
    m->fast_all = AvailMem(MEMF_FAST | MEMF_TOTAL) >> 10;
    memory(m);

    m->port.mp_Node.ln_Type = NT_MSGPORT;
    m->port.mp_Flags = PA_SOFTINT;
    m->port.mp_SigTask = (struct Task *)&m->soft;
    m->port.mp_MsgList.lh_Head = (struct Node *)&m->port.mp_MsgList.lh_Tail;
    m->port.mp_MsgList.lh_TailPred = (struct Node *)&m->port.mp_MsgList.lh_Head;
    m->soft.is_Node.ln_Type = NT_INTERRUPT;
    m->soft.is_Data = m;
    m->soft.is_Code = (void (*)())monitor_entry;
    m->req.tr_node.io_Message.mn_ReplyPort = &m->port;
    m->req.tr_node.io_Message.mn_Length = sizeof(m->req);
    m->dice = 12345;
    if (OpenDevice((CONST_STRPTR)TIMERNAME, UNIT_MICROHZ, &m->req.tr_node, 0) == 0) {
        m->device = m->going = TRUE;
        ask_again(m);
    }
    return (ULONG)m;
}

void mcdock_dispose(ULONG inst) {
    Monitor *m = (Monitor *)inst;
    if (m->device) {
        m->stop = TRUE;
        while (m->going) Delay(1);        /* 16 ms at most */
        CloseDevice(&m->req.tr_node);
    }
    FreeVec(m);
}

static UWORD taken(ULONG all, ULONG free) {
    if (!all || free >= all) return 0;
    while (all > 0xFFFFFFUL) { all >>= 1; free >>= 1; }
    return (UWORD)((all - free) * 100 / all);
}

ULONG mcdock_live(ULONG inst, struct McDockFrame *f) {
    Monitor *m = (Monitor *)inst;
    ULONG looks = m->looks, busy = m->busy, n = looks - m->looks0, now, i;

    if (n < 20) return 500;               /* too few to tell */
    now = (busy - m->busy0) * 100 / n;
    m->looks0 = looks;
    m->busy0 = busy;
    m->cpu = (UWORD)(now > 100 ? 100 : now);
    for (i = 0; i + 1 < PAST; i++) m->past[i] = m->past[i + 1];
    m->past[PAST - 1] = (UBYTE)m->cpu;
    memory(m);
    if (!f->screen) return 1000;
    if (m->show & GRAPH) return MCDOCK_LIVE_REDRAW | 2000;
    now = ((ULONG)(m->cpu / 3) << 16) | ((ULONG)(taken(m->chip_all, m->chip_free) / 2) << 8) |
          (taken(m->fast_all, m->fast_free) / 2);
    if (now == m->drawn) return 1000;
    m->drawn = now;
    return MCDOCK_LIVE_REDRAW | 1000;
}

static ULONG heat(UWORD pc) {
    return pc >= 85 ? 0xFFE5534B : pc >= 60 ? 0xFFF0A030 : 0xFF57B95F;
}

static void bar(struct McDockCanvas *c, LONG x, LONG w, UWORD pc, ULONG argb, const char *name) {
    LONG h = 156 * pc / 100;
    md_round_rect(c, x, 28, x + w, 184, 8, 0xFF3A404C);
    if (h > 6) md_round_rect(c, x, 184 - h, x + w, 184, 8, argb);
    md_text(c, x + w / 2, 212, 34, name, 0xFFC8D0DC);
}

void mcdock_draw(ULONG inst, struct McDockCanvas *c) {
    Monitor *m = (Monitor *)inst;

    md_round_rect(c, 8, 8, 248, 248, 44, 0xFF23262E);
    if (m->show & GRAPH) {
        LONG i, step = 208 / PAST;
        md_line(c, 24, 80, 232, 80, 3, 0xFF3A404C);
        md_line(c, 24, 132, 232, 132, 3, 0xFF3A404C);
        for (i = 0; i < PAST; i++) {
            LONG x = 24 + i * 208 / PAST, h = 2 + 176 * m->past[i] / 100;
            md_round_rect(c, x, 222 - h, x + step, 222, 1, heat(m->past[i]));
        }
        return;
    }
    {
        BOOL chip = (BOOL)((m->show & SHOW_CHIP) != 0);
        BOOL fast = (BOOL)((m->show & SHOW_FAST) && m->fast_all);
        LONG n = ((m->show & SHOW_CPU) != 0) + chip + fast, w, x;
        if (n < 1) return;
        w = (200 - (n - 1) * 16) / n;
        x = 28;
        if (m->show & SHOW_CPU) { bar(c, x, w, m->cpu, heat(m->cpu), n < 3 ? "CPU" : "P"); x += w + 16; }
        if (chip) { bar(c, x, w, taken(m->chip_all, m->chip_free), 0xFF4C9BE8, "C"); x += w + 16; }
        if (fast) bar(c, x, w, taken(m->fast_all, m->fast_free), 0xFFB07CE8, "F");
    }
}

ULONG mcdock_tick(ULONG inst) { return 0; }
ULONG mcdock_drop(ULONG inst, const struct McDockDrop *d) { return 0; }
ULONG mcdock_open(ULONG inst, char *buf, ULONG size) { return 0; }

static void keep(const Monitor *m) {
    char v[2];
    v[0] = (char)('A' + (m->show & 15));
    v[1] = '\0';
    mp_save(VAR_NAME, v);
}

ULONG mcdock_click(ULONG inst) {
    Monitor *m = (Monitor *)inst;
    m->show ^= GRAPH;
    keep(m);
    return MCDOCK_CLICK_REDRAW;
}

void mcdock_menu(ULONG inst, struct McDockMenu *menu) {
    static const char *const en[4] = { "Processor", "Chip memory", "Fast memory", "Graph of the last minute" };
    static const char *const pl[4] = { "Procesor", "Pami\352\346 Chip", "Pami\352\346 Fast", "Wykres z ostatniej minuty" };
    Monitor *m = (Monitor *)inst;
    int i;
    for (i = 0; i < 4; i++) {
        mp_add(menu->item[i].label, g_polish ? pl[i] : en[i], sizeof(menu->item[i].label));
        menu->item[i].check = TRUE;
        menu->item[i].checked = (BOOL)((m->show >> i) & 1);
    }
    menu->count = 4;
}

void mcdock_pick(ULONG inst, ULONG entry) {
    Monitor *m = (Monitor *)inst;
    m->show ^= (UWORD)(1 << entry);
    if (entry < 3) m->show &= (UWORD)~GRAPH;
    if (!(m->show & 7)) m->show |= (UWORD)(entry < 3 ? 1 << entry : SHOW_CPU);
    keep(m);
}

static void megabytes(char *to, const char *name, ULONG kb, ULONG size) {
    mp_add(to, name, size);
    if (kb >= 102400) mp_add_num(to, (LONG)(kb >> 10), size);
    else mp_add_tenths(to, kb * 10 >> 10, g_polish ? ',' : '.', size);
    mp_add(to, " MB", size);
}

void mcdock_text(ULONG inst, char *buf, ULONG size) {
    Monitor *m = (Monitor *)inst;
    buf[0] = '\0';
    mp_add(buf, g_polish ? "Procesor " : "Processor ", size);
    mp_add_num(buf, m->cpu, size);
    megabytes(buf, g_polish ? "%, wolne: Chip " : "%, free: Chip ", m->chip_free, size);
    if (m->fast_all) megabytes(buf, ", Fast ", m->fast_free, size);
}
