#ifndef MC_UPDATE_H
#define MC_UPDATE_H

#include <exec/types.h>
#include <workbench/startup.h>

/* A newer version: looked for on Aminet, shown in a window of its own and, if the
 * user wants it, fetched, checked against its signature and installed. All of it in
 * processes of its own: the Dock never waits for the network. */

void update_init(struct WBStartup *wb);
/* From a menu or a button: at once, and with an answer whatever it is. */
void update_check(void);
/* After the start of the program: waits 15 seconds, says something only if there is news. */
void update_check_later(void);
/* Ends what still runs. The code must not go away under it. */
void update_shutdown(void);
/* After the last thing of the program is closed: starts the new one, if asked to. */
void update_restart(void);

#endif
