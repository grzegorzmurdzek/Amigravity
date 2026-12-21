/* clock.mcbar: HH:MM in the screen title bar. */
#include "mcbar.h"

#include <dos/dos.h>
#include <exec/memory.h>
#include <proto/dos.h>
#include <proto/exec.h>
#include <proto/graphics.h>

struct DosLibrary *DOSBase;
struct GfxBase *GfxBase;

const char mcbar_name[] = "clock.mcbar";
const char mcbar_id[] = "clock.mcbar 1.0 (17.12.2026)\r\n";

typedef struct {
    UWORD pen_bg, pen_fg, height;
    LONG minute;   /* minute of day shown last */
} Clock;

ULONG mcbar_lib_init(void) {
    DOSBase = (struct DosLibrary *)OpenLibrary((CONST_STRPTR)"dos.library", 39);
    GfxBase = (struct GfxBase *)OpenLibrary((CONST_STRPTR)"graphics.library", 39);
    if (DOSBase && GfxBase) return 1;
    mcbar_lib_exit();
    return 0;
}

void mcbar_lib_exit(void) {
    if (GfxBase) CloseLibrary((struct Library *)GfxBase);
    if (DOSBase) CloseLibrary((struct Library *)DOSBase);
    GfxBase = NULL;
    DOSBase = NULL;
}

static LONG minute_now(void) {
    struct DateStamp ds;
    DateStamp(&ds);
    return ds.ds_Minute;
}

ULONG mcbar_create(const struct McBarInfo *info) {
    Clock *c = AllocVec(sizeof(Clock), MEMF_ANY | MEMF_CLEAR);
    if (!c) return 0;
    c->pen_bg = info->pen_bg;
    c->pen_fg = info->pen_fg;
    c->height = info->height;
    c->minute = minute_now();
    return (ULONG)c;
}

void mcbar_dispose(ULONG inst) {
    FreeVec((APTR)inst);
}

ULONG mcbar_width(ULONG inst, struct RastPort *rp) {
    return (ULONG)TextLength(rp, (CONST_STRPTR)"00:00", 5) + 10;
}

void mcbar_render(ULONG inst, struct RastPort *rp, LONG left) {
    Clock *c = (Clock *)inst;
    char t[5];
    LONG h = c->minute / 60, m = c->minute % 60;

    t[0] = (char)('0' + h / 10);
    t[1] = (char)('0' + h % 10);
    t[2] = ':';
    t[3] = (char)('0' + m / 10);
    t[4] = (char)('0' + m % 10);

    SetAPen(rp, c->pen_fg);
    SetBPen(rp, c->pen_bg);
    Move(rp, (WORD)(left + 5), (WORD)((c->height - 1 - rp->TxHeight) / 2 + rp->TxBaseline));
    Text(rp, (CONST_STRPTR)t, 5);
}

ULONG mcbar_tick(ULONG inst) {
    Clock *c = (Clock *)inst;
    LONG now = minute_now();
    if (now == c->minute) return 0;
    c->minute = now;
    return 1;
}

ULONG mcbar_click(ULONG inst, LONG x) {
    return 0;
}
