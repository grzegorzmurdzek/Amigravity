/* DigitalClock.mcdock: hours above, minutes below. */
#include "mcdock.h"

#include <dos/dos.h>
#include <exec/memory.h>
#include <proto/dos.h>
#include <proto/exec.h>

struct DosLibrary *DOSBase;

const char mcdock_name[] = "DigitalClock.mcdock";
const char mcdock_id[] = "DigitalClock.mcdock 1.0 (19.12.2026)\r\n";

ULONG mcdock_lib_init(void) {
    DOSBase = (struct DosLibrary *)OpenLibrary((CONST_STRPTR)"dos.library", 39);
    return DOSBase != NULL;
}

void mcdock_lib_exit(void) {
    if (DOSBase) CloseLibrary((struct Library *)DOSBase);
    DOSBase = NULL;
}

/* The instance holds what it shows. */
static LONG now(void) {
    struct DateStamp ds;
    DateStamp(&ds);
    return ds.ds_Minute;
}

ULONG mcdock_create(void) {
    LONG *shown = AllocVec(sizeof(LONG), MEMF_ANY);
    if (shown) *shown = now();
    return (ULONG)shown;
}

void mcdock_dispose(ULONG inst) {
    FreeVec((APTR)inst);
}

ULONG mcdock_tick(ULONG inst) {
    LONG *shown = (LONG *)inst, t = now();
    if (t == *shown) return 0;
    *shown = t;
    return 1;
}

ULONG mcdock_click(ULONG inst) {
    return MCDOCK_CLICK_OPEN;
}

static void clock_text(LONG minute, char *t) {
    t[0] = (char)('0' + minute / 600);
    t[1] = (char)('0' + minute / 60 % 10);
    t[2] = ':';
    t[3] = (char)('0' + minute % 60 / 10);
    t[4] = (char)('0' + minute % 10);
    t[5] = '\0';
}

void mcdock_text(ULONG inst, char *buf, ULONG size) {
    if (size >= 6) clock_text(*(LONG *)inst, buf);
}

void mcdock_draw(ULONG inst, struct McDockCanvas *c) {
    char t[6];

    clock_text(*(LONG *)inst, t);
    md_round_rect(c, 8, 8, 248, 248, 44, 0xFF23262E);
    t[2] = '\0';
    md_text(c, 128, 76, 98, t, 0xFFFFFFFF);
    md_text(c, 128, 182, 98, t + 3, 0xFFFFB347);
}
