/* Clipboard.mcdock: remembers the texts copied last and puts one back when it is chosen.
 * They are kept in memory only, never on disk. Needs API 3. */
#include "mcdock_call.h"
#include "mcdock_proc.h"

#include <devices/clipboard.h>
#include <exec/memory.h>
#include <exec/semaphores.h>
#include <libraries/iffparse.h>
#include <proto/dos.h>
#include <proto/exec.h>
#include <utility/hooks.h>

struct Library *IFFParseBase;
#define IP(lvo, a0, a1, d0, d1, d2) lib_call(IFFParseBase, lvo, (ULONG)(a0), (ULONG)(a1), (ULONG)(d0), (ULONG)(d1), (ULONG)(d2))
#define AllocIFF()                  ((struct IFFHandle *)IP(-30, 0, 0, 0, 0, 0))
#define OpenIFF(i, mode)            ((LONG)IP(-36, i, 0, mode, 0, 0))
#define ParseIFF(i, how)            ((LONG)IP(-42, i, 0, how, 0, 0))
#define CloseIFF(i)                 IP(-48, i, 0, 0, 0, 0)
#define FreeIFF(i)                  IP(-54, i, 0, 0, 0, 0)
#define ReadChunkBytes(i, buf, n)   ((LONG)IP(-60, i, buf, n, 0, 0))
#define WriteChunkBytes(i, buf, n)  ((LONG)IP(-66, i, buf, n, 0, 0))
#define PushChunk(i, type, id, n)   ((LONG)IP(-84, i, 0, type, id, n))
#define PopChunk(i)                 IP(-90, i, 0, 0, 0, 0)
#define StopChunk(i, type, id)      ((LONG)IP(-126, i, 0, type, id, 0))
#define CurrentChunk(i)             ((struct ContextNode *)IP(-174, i, 0, 0, 0, 0))
#define InitIFFasClip(i)            IP(-240, i, 0, 0, 0, 0)
#define OpenClipboard(unit)         IP(-246, 0, 0, unit, 0, 0)
#define CloseClipboard(h)           IP(-252, h, 0, 0, 0, 0)

const char mcdock_name[] = "Clipboard.mcdock";
const char mcdock_id[] = "Clipboard.mcdock 1.0 (24.12.2026)\r\n";

#define TEXTS 7
#define LONGEST 65536UL
#define ID_FTXT MAKE_ID('F','T','X','T')
#define ID_CHRS MAKE_ID('C','H','R','S')

typedef struct Text {
    char *s;
    ULONG len;
} Text;

typedef struct Clip {
    McProc proc;
    struct Hook hook;                    /* h_Data: this */
    struct SignalSemaphore lock;         /* for what follows */
    Text text[TEXTS];                    /* the newest first */
    UWORD count;
    Text wanted;                         /* to go to the clipboard */
    /* the Dock's side */
    UWORD drawn;
} Clip;

static BOOL g_polish;
#define PL(p, e) (g_polish ? (p) : (e))

void mcdock_lib_exit(void) {
    if (IFFParseBase) CloseLibrary(IFFParseBase);
    IFFParseBase = NULL;
    mp_libs_close();
}

ULONG mcdock_lib_init(void) {
    g_polish = mcdock_polish();
    IFFParseBase = OpenLibrary((CONST_STRPTR)"iffparse.library", 39);
    if (mp_libs_open() && IFFParseBase) return 1;
    mcdock_lib_exit();
    return 0;
}

/* ---- in the process -------------------------------------------------------- */

/* Called by whoever writes to the clipboard, with the hook in A0. */
__attribute__((used)) void clip_changed(struct Hook *h) {
    mp_signal(&((Clip *)h->h_Data)->proc, SIGBREAKF_CTRL_F);
}

__asm__("	.text\n"
        "clip_entry:\n"
        "	movem.l	%d2-%d7/%a2-%a6,-(%sp)\n"
        "	move.l	%a0,-(%sp)\n"
        "	jsr	clip_changed\n"
        "	addq.l	#4,%sp\n"
        "	movem.l	(%sp)+,%d2-%d7/%a2-%a6\n"
        "	moveq	#0,%d0\n"
        "	rts\n");
extern void clip_entry(void);

static struct IFFHandle *clip_iff(LONG mode) {
    struct IFFHandle *iff = AllocIFF();
    if (!iff) return NULL;
    iff->iff_Stream = (ULONG)OpenClipboard(PRIMARY_CLIP);
    if (iff->iff_Stream) {
        InitIFFasClip(iff);
        if (OpenIFF(iff, mode) == 0) return iff;
        CloseClipboard((struct ClipboardHandle *)iff->iff_Stream);
    }
    FreeIFF(iff);
    return NULL;
}

static void end_iff(struct IFFHandle *iff) {
    CloseIFF(iff);
    CloseClipboard((struct ClipboardHandle *)iff->iff_Stream);
    FreeIFF(iff);
}

/* All CHRS chunks in one text; none when it is no text or too long. */
static Text read_clip(void) {
    struct IFFHandle *iff = clip_iff(IFFF_READ);
    Text t;
    BOOL bad = FALSE;

    t.s = NULL; t.len = 0;
    if (!iff) return t;
    if (StopChunk(iff, ID_FTXT, ID_CHRS) == 0) {
        while (!bad && ParseIFF(iff, IFFPARSE_SCAN) == 0) {
            struct ContextNode *cn = CurrentChunk(iff);
            char *more;
            if (!cn || cn->cn_ID != ID_CHRS || cn->cn_Type != ID_FTXT || cn->cn_Size <= 0) continue;
            if (t.len + (ULONG)cn->cn_Size > LONGEST) { bad = TRUE; break; }
            more = AllocVec(t.len + (ULONG)cn->cn_Size + 1, MEMF_PUBLIC);
            if (!more) { bad = TRUE; break; }
            if (t.s) { memcpy(more, t.s, t.len); FreeVec(t.s); }
            t.s = more;
            if (ReadChunkBytes(iff, t.s + t.len, cn->cn_Size) != cn->cn_Size) { bad = TRUE; break; }
            t.len += (ULONG)cn->cn_Size;
            t.s[t.len] = '\0';
        }
    }
    end_iff(iff);
    if (bad && t.s) { FreeVec(t.s); t.s = NULL; t.len = 0; }
    return t;
}

static void write_clip(const Text *t) {
    struct IFFHandle *iff = clip_iff(IFFF_WRITE);
    if (!iff) return;
    if (PushChunk(iff, ID_FTXT, ID_FORM, IFFSIZE_UNKNOWN) == 0) {
        if (PushChunk(iff, ID_FTXT, ID_CHRS, IFFSIZE_UNKNOWN) == 0) {
            WriteChunkBytes(iff, t->s, (LONG)t->len);
            PopChunk(iff);
        }
        PopChunk(iff);
    }
    end_iff(iff);
}

static BOOL equal(const Text *a, const Text *b) {
    ULONG i;
    if (a->len != b->len) return FALSE;
    for (i = 0; i < a->len; i++) if (a->s[i] != b->s[i]) return FALSE;
    return TRUE;
}

/* To the front; a text that is there already only moves. */
static void remember(Clip *c, Text t) {
    UWORD i;
    char *old = NULL;
    ObtainSemaphore(&c->lock);
    for (i = 0; i < c->count && !equal(&c->text[i], &t); i++) { }
    if (i < c->count) old = c->text[i].s;
    else if (c->count < TEXTS) i = c->count++;
    else { i = TEXTS - 1; old = c->text[i].s; }
    for (; i > 0; i--) c->text[i] = c->text[i - 1];
    c->text[0] = t;
    ReleaseSemaphore(&c->lock);
    if (old) FreeVec(old);
}

static void set_hook(struct IOClipReq *io, struct Hook *h, LONG on) {
    io->io_Command = CBD_CHANGEHOOK;
    io->io_Data = (STRPTR)h;
    io->io_Length = on;
    DoIO((struct IORequest *)io);
}

static void run(McProc *p) {
    Clip *c = (Clip *)p->data;
    struct MsgPort *port = CreateMsgPort();
    struct IOClipReq *io = port ? (struct IOClipReq *)CreateIORequest(port, sizeof(*io)) : NULL;
    BOOL open = FALSE;

    if (io) open = (BOOL)(OpenDevice((CONST_STRPTR)"clipboard.device", PRIMARY_CLIP, (struct IORequest *)io, 0) == 0);
    if (open) set_hook(io, &c->hook, 1);
    while (open && !p->quit) {
        Text t, w;
        ObtainSemaphore(&c->lock);
        w = c->wanted;
        c->wanted.s = NULL;
        ReleaseSemaphore(&c->lock);
        if (w.s) { write_clip(&w); FreeVec(w.s); }
        t = read_clip();
        if (t.s) remember(c, t);
        if (p->quit) break;
        Wait(SIGBREAKF_CTRL_C | SIGBREAKF_CTRL_F);
    }
    if (open) {
        set_hook(io, &c->hook, 0);
        CloseDevice((struct IORequest *)io);
    }
    if (io) DeleteIORequest((struct IORequest *)io);
    if (port) DeleteMsgPort(port);
}

/* ---- the Dock's side -------------------------------------------------------- */

ULONG mcdock_create(void) {
    Clip *c = AllocVec(sizeof(Clip), MEMF_PUBLIC | MEMF_CLEAR);
    if (!c) return 0;
    InitSemaphore(&c->lock);
    c->hook.h_Entry = (ULONG (*)())clip_entry;
    c->hook.h_Data = c;
    if (!mp_start(&c->proc, run, c)) {
        FreeVec(c);
        return 0;
    }
    return (ULONG)c;
}

static void forget(Clip *c) {
    UWORD i;
    ObtainSemaphore(&c->lock);
    for (i = 0; i < c->count; i++) FreeVec(c->text[i].s);
    c->count = 0;
    ReleaseSemaphore(&c->lock);
}

void mcdock_dispose(ULONG inst) {
    Clip *c = (Clip *)inst;
    mp_stop(&c->proc);
    forget(c);
    if (c->wanted.s) FreeVec(c->wanted.s);
    FreeVec(c);
}

ULONG mcdock_live(ULONG inst, struct McDockFrame *f) {
    Clip *c = (Clip *)inst;
    UWORD now = c->count ? 2 : 1;
    if (now == c->drawn) return 1000;
    c->drawn = now;
    return MCDOCK_LIVE_REDRAW | 1000;
}

/* The beginning, in one line. */
static void label(const Text *t, char *to, ULONG size) {
    ULONG i, n = 0;
    BOOL space = TRUE;                   /* none in front */
    for (i = 0; i < t->len && n + 3 < size; i++) {
        UBYTE ch = (UBYTE)t->s[i];
        if (ch <= 32 || (ch >= 127 && ch <= 160)) {
            if (!space) to[n++] = ' ';
            space = TRUE;
        } else { to[n++] = (char)ch; space = FALSE; }
    }
    while (i < t->len && (UBYTE)t->s[i] <= 32) i++;
    if (i < t->len) { to[n++] = '.'; to[n++] = '.'; }
    to[n] = '\0';
    if (!n) mp_add(to, PL("(same odst\352py)", "(only spaces)"), size);
}

void mcdock_menu(ULONG inst, struct McDockMenu *m) {
    Clip *c = (Clip *)inst;
    int i;
    ObtainSemaphore(&c->lock);
    for (i = 0; i < c->count; i++) {
        label(&c->text[i], m->item[i].label, sizeof(m->item[i].label));
        m->item[i].check = TRUE;
        m->item[i].checked = (BOOL)(i == 0);
    }
    ReleaseSemaphore(&c->lock);
    mp_add(m->item[i].label, i ? PL("Zapomnij teksty", "Forget the texts") : PL("Nic jeszcze nie skopiowano", "Nothing copied yet"),
           sizeof(m->item[i].label));
    m->count = (UWORD)(i + 1);
}

void mcdock_pick(ULONG inst, ULONG entry) {
    Clip *c = (Clip *)inst;
    if (entry >= c->count) { forget(c); c->drawn = 0; return; }
    ObtainSemaphore(&c->lock);
    if (entry < c->count) {
        Text *t = &c->text[entry];
        char *copy = AllocVec(t->len + 1, MEMF_PUBLIC);
        if (copy) {
            memcpy(copy, t->s, t->len + 1);
            if (c->wanted.s) FreeVec(c->wanted.s);
            c->wanted.s = copy;
            c->wanted.len = t->len;
        }
    }
    ReleaseSemaphore(&c->lock);
    mp_signal(&c->proc, SIGBREAKF_CTRL_F);
}

ULONG mcdock_tick(ULONG inst) { return 0; }
ULONG mcdock_click(ULONG inst) { return MCDOCK_CLICK_MENU; }
ULONG mcdock_drop(ULONG inst, const struct McDockDrop *d) { return 0; }
ULONG mcdock_open(ULONG inst, char *buf, ULONG size) { return 0; }

void mcdock_draw(ULONG inst, struct McDockCanvas *c) {
    Clip *k = (Clip *)inst;
    md_round_rect(c, 38, 36, 222, 248, 24, 0x50000000);
    md_round_rect(c, 38, 30, 222, 242, 24, 0xFF9A6B3E);
    md_round_rect(c, 42, 34, 218, 238, 20, 0xFFB9834F);
    md_round_rect(c, 58, 56, 202, 222, 6, 0xFFF4F6F9);
    if (k->count) {
        md_line(c, 80, 102, 180, 102, 11, 0xFF5E6877);
        md_line(c, 80, 132, 166, 132, 11, 0xFF8C98AA);
        md_line(c, 80, 162, 178, 162, 11, 0xFF8C98AA);
        md_line(c, 80, 192, 136, 192, 11, 0xFF8C98AA);
    }
    md_round_rect(c, 86, 18, 174, 68, 14, 0xFF76818F);
    md_round_rect(c, 90, 22, 170, 64, 11, 0xFFB4BDCB);
    md_circle(c, 130, 34, 8, 0xFF5E6877);
}

void mcdock_text(ULONG inst, char *buf, ULONG size) {
    Clip *c = (Clip *)inst;
    char t[36];
    buf[0] = '\0';
    ObtainSemaphore(&c->lock);
    t[0] = '\0';
    if (c->count) label(&c->text[0], t, sizeof(t));
    ReleaseSemaphore(&c->lock);
    mp_add(buf, t[0] ? PL("Schowek: ", "Clipboard: ") : PL("Schowek: brak tekst\363w", "Clipboard: no texts"), size);
    mp_add(buf, t, size);
}
