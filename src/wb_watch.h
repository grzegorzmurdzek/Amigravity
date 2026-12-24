#ifndef MC_WB_WATCH_H
#define MC_WB_WATCH_H

#include <exec/types.h>

/* Call often. TRUE once, when the Workbench backdrop was changed in the
 * WBPattern preferences and the new one has had time to appear. */
BOOL wbwatch_tick(void);
/* Before the Dock opens: what it will have seen. */
void wbwatch_start(void);

/* Workbench Setup/Cleanup hook (workbench.library V45+, OS 3.5+/3.2) plus
 * DOS StartNotify on ENV:Sys display/GUI prefs files (OS 2.x/3.x):
 * automatically closes Amigravity windows when Workbench resets (e.g.
 * ScreenMode, Font, Palette/GUI prefs changes) and reopens them afterward. */
BOOL  wbwatch_sc_install(void);
void  wbwatch_sc_remove(void);
ULONG wbwatch_sc_sigmask(void);
void  wbwatch_sc_set_active(BOOL has_windows);
void  wbwatch_sc_take(ULONG sigs, BOOL *do_cleanup, BOOL *do_setup);
BOOL  wbwatch_wb_is_open(void);

#endif
