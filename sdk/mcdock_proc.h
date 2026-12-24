#ifndef MCDOCK_PROC_H
#define MCDOCK_PROC_H

/* A process of a plugin's own, for what takes time or needs a window, and a few small
 * helpers. The Dock's task must not wait, and MUI allows one application in a task. */

#include "mcdock.h"
#include <dos/dos.h>
#include <exec/tasks.h>
#include <intuition/screens.h>
#include <utility/tagitem.h>

extern struct ExecBase *SysBase;
extern struct DosLibrary *DOSBase;
extern struct IntuitionBase *IntuitionBase;
extern struct Library *UtilityBase;
extern struct Library *MUIMasterBase;

/* Opens dos, intuition and utility (39); for mcdock_lib_init() and _exit(). */
BOOL mp_libs_open(void);
void mp_libs_close(void);

typedef struct McProc {
    volatile BOOL alive, quit;       /* quit: the process is to end */
    volatile BOOL closing;           /* no signals now: it is taking a window down */
    struct Task *volatile task;
    void (*run)(struct McProc *p);
    APTR data;
} McProc;

BOOL mp_start(McProc *p, void (*run)(McProc *p), APTR data);
void mp_signal(McProc *p, ULONG sig);
/* Asks it to end; mp_stop() also waits until it has. */
void mp_end(McProc *p);
void mp_stop(McProc *p);

/* In the process: a question in a MUI window, in a system one without MUI. Returns as
 * EasyRequest() does: 1.. from the left, 0 for the last one. slider: a number to set. */
typedef struct McAskNumber {
    LONG value, min, max;
} McAskNumber;
LONG mp_ask(McProc *p, const char *title, const char *text, const char *gadgets, McAskNumber *slider);
/* The same for windows of a plugin's own. */
void mp_set(APTR o, ULONG tag, ULONG value);
ULONG mp_get(APTR o, ULONG tag);
ULONG mp_method(APTR o, APTR msg);
void mp_notify(APTR o, ULONG attr, ULONG value, APTR app, ULONG id);
void mp_dispose(McProc *p, APTR app);

ULONG mp_len(const char *s);
BOOL mp_same(const char *a, const char *b);      /* upper and lower case are the same */
/* Appends to a text of at most size bytes, the end mark included. */
void mp_add(char *to, const char *s, ULONG size);
void mp_add_num(char *to, LONG n, ULONG size);
/* "1.2" from tenths, with the comma of the language. */
void mp_add_tenths(char *to, ULONG tenths, char point, ULONG size);
/* ENV: and ENVARC:. */
BOOL mp_load(const char *name, char *buf, LONG size);
void mp_save(const char *name, const char *value);
#endif
