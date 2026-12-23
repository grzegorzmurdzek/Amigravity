#ifndef MC_RMB_TRAP_H
#define MC_RMB_TRAP_H

/*
 * Intuition gives the right mouse button to the active window, so a right click
 * over the inactive Dock would open the other program's menu. An input handler
 * in front of the commodities (Magic Menu is one of them) catches exactly that
 * case and reports it to the main task.
 */

#include <exec/types.h>
#include <intuition/intuition.h>

/* Call once from the main task, and remove before the program exits. */
BOOL rmb_trap_install(void);
void rmb_trap_remove(void);
ULONG rmb_trap_signal(void);
/* Clicks are caught where win is visible; NULL disarms. 0 is the main Dock. */
void rmb_trap_watch(int dock_id, struct Window *win);
/* The same for the screen bar icons, which would else lose to the screen menu. */
/* The same for the window of the group open above that Dock. */
void rmb_trap_watch_sub(int dock_id, struct Window *win);
void rmb_trap_watch_bar(struct Window *win);
/* TRUE while the left button is held (an icon or window is being dragged). */
BOOL rmb_trap_lmb_down(void);
/* Another number after each use of the mouse or the keyboard. FALSE: nobody counts. */
BOOL rmb_trap_input(ULONG *count);
/* The next use of either sends rmb_trap_signal() once. */
void rmb_trap_wake_me(BOOL wake);
/* The same, but only if it was pressed outside our Docks: something is dragged here. */
BOOL rmb_trap_lmb_from_outside(void);
/* TRUE once per caught right or middle click, with coordinates inside win. */
BOOL rmb_trap_take(struct Window *win, WORD *mx, WORD *my, BOOL *middle);

/* "The close gadget of the active window was clicked", for windows that get no
   IDCMP message about it (CON: and Shell windows). */
void rmb_trap_send_close(struct Window *win);

#endif
