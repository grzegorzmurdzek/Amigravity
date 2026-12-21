/* Ops.mcdock: the window overview, for any Dock. */
#include "mcdock.h"
#include "../../src/ops_icon.h"

const char mcdock_name[] = "Ops.mcdock";
const char mcdock_id[] = "Ops.mcdock 1.1 (20.12.2026)\r\n";

ULONG mcdock_lib_init(void) { return 1; }
void mcdock_lib_exit(void) { }
ULONG mcdock_create(void) { return 1; }
void mcdock_dispose(ULONG inst) { }
ULONG mcdock_tick(ULONG inst) { return 0; }
ULONG mcdock_click(ULONG inst) { return MCDOCK_CLICK_OPS; }

void mcdock_text(ULONG inst, char *buf, ULONG size) {
    if (size >= 4) {
        buf[0] = 'O';
        buf[1] = 'p';
        buf[2] = 's';
        buf[3] = '\0';
    }
}

/* the same picture as the Dock's own Ops icon */
void mcdock_draw(ULONG inst, struct McDockCanvas *c) {
    ops_icon_render(c->rgba, c->size, 0);
}
