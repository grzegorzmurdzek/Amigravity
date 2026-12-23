#ifndef MC_DOCKS_H
#define MC_DOCKS_H

/* The extra Docks: launchers of the user's own, placed anywhere on the screen. */

#include <exec/types.h>
#include <intuition/intuition.h>
#include "config.h"
#include "dock.h"

/* Loads the list; main_cfg supplies the looks and must stay in memory. */
void docks_init(const McConfig *main_cfg);
void docks_shutdown(void);
void docks_open_all(void);
void docks_close_all(void);
/* The preferences changed. */
void docks_reapply(void);
void docks_backdrop_changed(void);
/* A new, empty Dock in the middle of the screen. */
void docks_add(void);
BOOL docks_confirm_remove(int id);
void docks_remove(int id);
/* The Dock removed last is kept until it is brought back or another goes. */
BOOL docks_has_removed(void);
void docks_restore(void);

/* For the preferences window: each extra Dock has its own settings. */
int docks_next_id(int after);          /* 0 when there is no further one */
char *docks_name(int id);              /* 32 bytes */
McConfig *docks_look(int id);
BOOL *docks_vertical(int id);
void docks_prefs_begin(void);          /* remembers all, for "Cancel" */
void docks_prefs_cancel(void);
void docks_prefs_restore(int id);
void docks_prefs_save(BOOL permanent);
void docks_look_defaults(int id, BOOL last_saved);

ULONG docks_wait_mask(void);
/* Serves every extra Dock; out collects what only the program can do. */
void docks_handle(ULONG sigs, McDockActions *out);
void docks_handle_rmb(void);
void docks_tick(struct Window *ov_win, struct Window *prefs_win, BOOL refresh);
BOOL docks_any_open(void);
void docks_fast_hover(void);
BOOL docks_wants_fast_poll(void);
BOOL docks_calm(void);
ULONG docks_live_next_ms(void);
BOOL docks_wants_live(void);
void docks_live(ULONG ms);

#endif
