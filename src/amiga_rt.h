#ifndef AMIGA_RT_H
#define AMIGA_RT_H

#include <exec/types.h>
#include <exec/lists.h>
#include <exec/nodes.h>

/* v / 255 for v up to 65789, without a division. */
static __inline__ ULONG rt_div255(ULONG v) {
    v++;
    return (v + (v >> 8)) >> 8;
}

struct TagItem;
struct Window;
struct MsgPort;

void *memset(void *dst, int c, unsigned long n);
void *memcpy(void *dst, const void *src, unsigned long n);
void *memmove(void *dst, const void *src, unsigned long n);

ULONG rt_strlen(const char *s);
LONG rt_strcmp(const char *a, const char *b);
LONG rt_stricmp(const char *a, const char *b);
LONG rt_strnicmp(const char *a, const char *b, ULONG n);
void rt_strncpy(char *dst, const char *src, ULONG max_len);
BOOL rt_strcasestr(const char *haystack, const char *needle);
LONG rt_atoi(const char *s);
void rt_newlist(struct List *list);
void rt_fmt_u32(char *dst, ULONG val);
void rt_fmt_s32(char *dst, LONG val);
void rt_strcat_safe(char *dst, const char *src, ULONG max_len);

/* Windows of the program share one signal bit, each with a port of its own. A task
 * has 16 signals, and with the MUI preferences open none is left for a new window.
 * Close such a window only with rt_close_window(). */
struct Window *rt_open_window(struct TagItem *tags);
void rt_close_window(struct Window *win);

/* A message port on the one signal bit all such ports share, for the same reason:
 * four extra Docks would leave MUI no signal to open the Preferences with. Empty
 * every port when the signal comes. Only for rt_delete_port(). */
struct MsgPort *rt_create_port(void);
void rt_delete_port(struct MsgPort *port);

#endif
