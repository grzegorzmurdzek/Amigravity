/* memory.mcbar: free memory in MB; click switches between all and Chip. */
#include "mcbar.h"

#include <exec/memory.h>
#include <proto/exec.h>
#include <proto/graphics.h>

struct GfxBase *GfxBase;

const char mcbar_name[] = "memory.mcbar";
const char mcbar_id[] = "memory.mcbar 1.0 (17.12.2026)\r\n";

typedef struct {
    UWORD pen_bg, pen_fg, height;
    ULONG mb;
    BOOL chip;
} Mem;

ULONG mcbar_lib_init(void) {
    GfxBase = (struct GfxBase *)OpenLibrary((CONST_STRPTR)"graphics.library", 39);
    return GfxBase != NULL;
}

void mcbar_lib_exit(void) {
    if (GfxBase) CloseLibrary((struct Library *)GfxBase);
    GfxBase = NULL;
}

static ULONG free_mb(BOOL chip) {
    return AvailMem(chip ? MEMF_CHIP : MEMF_ANY) >> 20;
}

ULONG mcbar_create(const struct McBarInfo *info) {
    Mem *m = AllocVec(sizeof(Mem), MEMF_ANY | MEMF_CLEAR);
    if (!m) return 0;
    m->pen_bg = info->pen_bg;
    m->pen_fg = info->pen_fg;
    m->height = info->height;
    m->mb = free_mb(FALSE);
    return (ULONG)m;
}

void mcbar_dispose(ULONG inst) {
    FreeVec((APTR)inst);
}

ULONG mcbar_width(ULONG inst, struct RastPort *rp) {
    return (ULONG)TextLength(rp, (CONST_STRPTR)"C 8888M", 7) + 10;
}

void mcbar_render(ULONG inst, struct RastPort *rp, LONG left) {
    Mem *m = (Mem *)inst;
    char t[16], digits[10];
    ULONG v = m->mb;
    int n = 0, len = 0;

    if (v > 9999) v = 9999;
    do {
        digits[n++] = (char)('0' + v % 10);
        v /= 10;
    } while (v);
    if (m->chip) {
        t[len++] = 'C';
        t[len++] = ' ';
    }
    while (n) t[len++] = digits[--n];
    t[len++] = 'M';

    SetAPen(rp, m->pen_fg);
    SetBPen(rp, m->pen_bg);
    Move(rp, (WORD)(left + 5), (WORD)((m->height - 1 - rp->TxHeight) / 2 + rp->TxBaseline));
    Text(rp, (CONST_STRPTR)t, (ULONG)len);
}

ULONG mcbar_tick(ULONG inst) {
    Mem *m = (Mem *)inst;
    ULONG now = free_mb(m->chip);
    if (now == m->mb) return 0;
    m->mb = now;
    return 1;
}

ULONG mcbar_click(ULONG inst, LONG x) {
    Mem *m = (Mem *)inst;
    m->chip = !m->chip;
    m->mb = free_mb(m->chip);
    return 1;
}
