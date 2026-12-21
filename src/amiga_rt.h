#ifndef AMIGA_RT_H
#define AMIGA_RT_H

#include <exec/types.h>
#include <exec/lists.h>
#include <exec/nodes.h>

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

#endif
