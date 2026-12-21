/* Zegar.mcdock: a clock with hands. */
#include "mcdock.h"

#include <dos/dos.h>
#include <exec/memory.h>
#include <proto/dos.h>
#include <proto/exec.h>

struct DosLibrary *DOSBase;

const char mcdock_name[] = "Zegar.mcdock";
const char mcdock_id[] = "Zegar.mcdock 1.0 (19.12.2026)\r\n";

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

/* sin(k * 6 degrees) * 1024 for the first quarter */
static const WORD g_sin[16] = {
    0, 107, 213, 316, 416, 512, 602, 685, 761, 828, 887, 935, 974, 1002, 1018, 1024
};

static LONG sin60(LONG k) {
    k %= 60;
    if (k <= 15) return g_sin[k];
    if (k <= 30) return g_sin[30 - k];
    if (k <= 45) return -g_sin[k - 30];
    return -g_sin[60 - k];
}

static void ray(struct McDockCanvas *c, LONG pos, LONG from, LONG to, LONG width, ULONG argb) {
    LONG s = sin60(pos), co = sin60(pos + 15);
    md_line(c, 128 + from * s / 1024, 128 - from * co / 1024,
            128 + to * s / 1024, 128 - to * co / 1024, width, argb);
}

void mcdock_draw(ULONG inst, struct McDockCanvas *c) {
    LONG minute = *(LONG *)inst, k;

    md_circle(c, 128, 128, 124, 0xFF3A3D44);
    md_circle(c, 128, 128, 112, 0xFFF7F7F5);
    for (k = 0; k < 12; k++) {
        ray(c, k * 5, k % 3 ? 96 : 86, 100, k % 3 ? 7 : 11, 0xFF55585F);
    }
    ray(c, (minute / 60 % 12) * 5 + minute % 60 / 12, -10, 60, 19, 0xFF1C1E22);
    ray(c, minute % 60, -12, 90, 13, 0xFF1C1E22);
    md_circle(c, 128, 128, 13, 0xFFD23B30);
}
