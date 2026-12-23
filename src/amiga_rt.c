#include "amiga_rt.h"
#include <exec/memory.h>
#include <exec/ports.h>
#include <intuition/intuition.h>
#include <utility/tagitem.h>
#include <proto/exec.h>
#include <proto/intuition.h>

void *memset(void *dst, int c, unsigned long n) {
    unsigned char *p = (unsigned char *)dst;
    unsigned char v = (unsigned char)c;
    while (n--) {
        *p++ = v;
    }
    return dst;
}

void *memcpy(void *dst, const void *src, unsigned long n) {
    unsigned char *d = (unsigned char *)dst;
    const unsigned char *s = (const unsigned char *)src;
    while (n--) {
        *d++ = *s++;
    }
    return dst;
}

void *memmove(void *dst, const void *src, unsigned long n) {
    unsigned char *d = (unsigned char *)dst;
    const unsigned char *s = (const unsigned char *)src;
    if (d < s) {
        while (n--) *d++ = *s++;
    } else if (d > s) {
        d += n;
        s += n;
        while (n--) *--d = *--s;
    }
    return dst;
}

ULONG rt_strlen(const char *s) {
    ULONG len = 0;
    if (!s) return 0;
    while (*s++) len++;
    return len;
}

static char to_lower(char c) {
    if (c >= 'A' && c <= 'Z') return (char)(c + ('a' - 'A'));
    return c;
}

LONG rt_strcmp(const char *a, const char *b) {
    if (!a && !b) return 0;
    if (!a) return -1;
    if (!b) return 1;
    while (*a && *a == *b) {
        a++;
        b++;
    }
    return (LONG)(unsigned char)*a - (LONG)(unsigned char)*b;
}

LONG rt_stricmp(const char *a, const char *b) {
    if (!a && !b) return 0;
    if (!a) return -1;
    if (!b) return 1;
    while (*a && to_lower(*a) == to_lower(*b)) {
        a++;
        b++;
    }
    return (LONG)(unsigned char)to_lower(*a) - (LONG)(unsigned char)to_lower(*b);
}

LONG rt_strnicmp(const char *a, const char *b, ULONG n) {
    if (n == 0) return 0;
    if (!a && !b) return 0;
    if (!a) return -1;
    if (!b) return 1;
    while (n > 0 && *a && to_lower(*a) == to_lower(*b)) {
        a++;
        b++;
        n--;
    }
    if (n == 0) return 0;
    return (LONG)(unsigned char)to_lower(*a) - (LONG)(unsigned char)to_lower(*b);
}

void rt_strncpy(char *dst, const char *src, ULONG max_len) {
    ULONG i = 0;
    if (!dst || max_len == 0) return;
    if (!src) {
        dst[0] = '\0';
        return;
    }
    while (i + 1 < max_len && src[i] != '\0') {
        dst[i] = src[i];
        i++;
    }
    dst[i] = '\0';
}

void rt_strcat_safe(char *dst, const char *src, ULONG max_len) {
    ULONG len;
    if (!dst || !src || max_len == 0) return;
    len = rt_strlen(dst);
    if (len >= max_len - 1) return;
    rt_strncpy(dst + len, src, max_len - len);
}

BOOL rt_strcasestr(const char *haystack, const char *needle) {
    ULONG nlen;
    if (!needle || needle[0] == '\0') return TRUE;
    if (!haystack) return FALSE;
    nlen = rt_strlen(needle);
    while (*haystack) {
        if (rt_strnicmp(haystack, needle, nlen) == 0) return TRUE;
        haystack++;
    }
    return FALSE;
}

LONG rt_atoi(const char *s) {
    LONG sign = 1;
    LONG val = 0;
    if (!s) return 0;
    while (*s == ' ' || *s == '\t') s++;
    if (*s == '-') {
        sign = -1;
        s++;
    } else if (*s == '+') {
        s++;
    }
    while (*s >= '0' && *s <= '9') {
        val = val * 10 + (*s - '0');
        s++;
    }
    return val * sign;
}

void rt_newlist(struct List *list) {
    list->lh_Head = (struct Node *)&list->lh_Tail;
    list->lh_Tail = NULL;
    list->lh_TailPred = (struct Node *)&list->lh_Head;
}

void rt_fmt_u32(char *dst, ULONG val) {
    char tmp[16];
    int idx = 0;
    int out = 0;
    if (val == 0) {
        dst[0] = '0';
        dst[1] = '\0';
        return;
    }
    while (val > 0 && idx < 15) {
        tmp[idx++] = (char)('0' + (val % 10));
        val /= 10;
    }
    while (idx > 0) {
        dst[out++] = tmp[--idx];
    }
    dst[out] = '\0';
}

void rt_fmt_s32(char *dst, LONG val) {
    if (val < 0) {
        *dst++ = '-';
        rt_fmt_u32(dst, (ULONG)(-val));
    } else {
        rt_fmt_u32(dst, (ULONG)val);
    }
}

static const char g_win_port_name[] = "Amigravity window";
static BYTE g_win_sigbit = -1;

struct Window *rt_open_window(struct TagItem *tags) {
    struct TagItem *t;
    struct MsgPort *port;
    struct Window *win;
    ULONG idcmp = 0;

    for (t = tags; t->ti_Tag != TAG_DONE && t->ti_Tag != WA_IDCMP; t++) { }
    if (t->ti_Tag != WA_IDCMP || !t->ti_Data) return OpenWindowTagList(NULL, tags);

    if (g_win_sigbit < 0) g_win_sigbit = AllocSignal(-1);
    if (g_win_sigbit < 0) return OpenWindowTagList(NULL, tags);
    port = (struct MsgPort *)AllocMem(sizeof(*port), MEMF_PUBLIC | MEMF_CLEAR);
    if (!port) return NULL;
    port->mp_Node.ln_Type = NT_MSGPORT;
    port->mp_Node.ln_Name = (char *)g_win_port_name;
    port->mp_Flags = PA_SIGNAL;
    port->mp_SigBit = (UBYTE)g_win_sigbit;
    port->mp_SigTask = FindTask(NULL);
    port->mp_MsgList.lh_Head = (struct Node *)&port->mp_MsgList.lh_Tail;
    port->mp_MsgList.lh_TailPred = (struct Node *)&port->mp_MsgList.lh_Head;

    idcmp = t->ti_Data;
    t->ti_Data = 0;            /* or Intuition would make a port, with a signal */
    win = OpenWindowTagList(NULL, tags);
    t->ti_Data = idcmp;
    if (win) {
        win->UserPort = port;
        if (ModifyIDCMP(win, idcmp)) return win;
        win->UserPort = NULL;
        CloseWindow(win);
    }
    FreeMem(port, sizeof(*port));
    return NULL;
}

void rt_close_window(struct Window *win) {
    struct MsgPort *port;
    struct Message *msg;

    if (!win) return;
    port = win->UserPort;
    if (!port || port->mp_Node.ln_Name != (char *)g_win_port_name) {
        CloseWindow(win);
        return;
    }
    Forbid();
    while ((msg = GetMsg(port)) != NULL) ReplyMsg(msg);
    win->UserPort = NULL;      /* it is ours, Intuition must not free it */
    ModifyIDCMP(win, 0);
    Permit();
    CloseWindow(win);
    FreeMem(port, sizeof(*port));
}

static BYTE g_port_sigbit = -1;
static UWORD g_port_count;

struct MsgPort *rt_create_port(void) {
    struct MsgPort *port = (struct MsgPort *)AllocMem(sizeof(*port), MEMF_PUBLIC | MEMF_CLEAR);

    if (!port) return NULL;
    if (g_port_sigbit < 0) g_port_sigbit = AllocSignal(-1);
    if (g_port_sigbit < 0) {
        FreeMem(port, sizeof(*port));
        return NULL;
    }
    port->mp_Node.ln_Type = NT_MSGPORT;
    port->mp_Flags = PA_SIGNAL;
    port->mp_SigBit = (UBYTE)g_port_sigbit;
    port->mp_SigTask = FindTask(NULL);
    port->mp_MsgList.lh_Head = (struct Node *)&port->mp_MsgList.lh_Tail;
    port->mp_MsgList.lh_TailPred = (struct Node *)&port->mp_MsgList.lh_Head;
    g_port_count++;
    return port;
}

void rt_delete_port(struct MsgPort *port) {
    if (!port) return;
    FreeMem(port, sizeof(*port));
    if (--g_port_count == 0) {
        FreeSignal(g_port_sigbit);
        g_port_sigbit = -1;
    }
}
