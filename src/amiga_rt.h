#ifndef AMIGA_RT_H
#define AMIGA_RT_H

#include <exec/types.h>
#include <exec/lists.h>
#include <exec/nodes.h>

struct TagItem;
struct Window;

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

#endif
