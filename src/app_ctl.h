#ifndef MC_APP_CTL_H
#define MC_APP_CTL_H

/*
 * Controlling other programs. AmigaOS has no general "quit" or "iconify", but
 * every MUI application has an ARexx port with the built-in commands QUIT,
 * HIDE (iconify), SHOW and INFO. Other programs can only be asked to close
 * their windows.
 */

#include <exec/types.h>
#include <intuition/intuition.h>

#define APP_PORT_LEN 32

void app_ctl_init(void);
void app_ctl_shutdown(void);
/* Collects replies; call now and then. */
void app_ctl_poll(void);

BOOL app_ctl_is_workbench(struct Window *win);
BOOL app_ctl_has_close_gadget(struct Window *win);

/* ARexx port of the MUI application that owns win. May block for a moment. */
BOOL app_ctl_find_mui(struct Window *win, char *port, ULONG len);
/* Sends an ARexx command without waiting for the result. */
BOOL app_ctl_command(const char *port, const char *command);
/* Same as clicking the close gadget of each window. */
void app_ctl_close_windows(struct Window *const *wins, int count);

/* Applications iconified from the Dock, keyed by the pinned program path. */
void app_ctl_remember_hidden(const char *key, const char *port);
/* Port of the hidden application, or NULL if there is none or it has quit. */
const char *app_ctl_hidden_port(const char *key);

#endif
