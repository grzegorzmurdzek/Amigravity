/* A newer version of the program. Aminet serves files without encryption, so nothing
 * from there is believed as it comes: the readme carries the size, the SHA-512 and an
 * Ed25519 signature of the archive, and only what the key in update_key.h has signed
 * gets unpacked. An older version than this one is never installed, signed or not.
 *
 * Two processes: one shows the window, the other does the work and may hang in the
 * network for as long as the TCP/IP stack likes. */
#include "update.h"
#include "amiga_rt.h"
#include "config.h"
#include "dock.h"
#include "mc_locale.h"
#include "sign.h"
#include "update_key.h"
#include "version.h"

#include <dos/dosextens.h>
#include <dos/dostags.h>
#include <exec/memory.h>
#include <intuition/classes.h>
#include <intuition/intuition.h>
#include <libraries/mui.h>
#include <proto/dos.h>
#include <proto/exec.h>
#include <proto/intuition.h>
#include <proto/muimaster.h>
#include <proto/utility.h>

extern struct ExecBase *SysBase;
extern struct DosLibrary *DOSBase;
extern struct IntuitionBase *IntuitionBase;
extern struct Library *UtilityBase;
extern struct Library *MUIMasterBase;

#ifndef UPDATE_HOST
#define UPDATE_HOST "aminet.net"
#define UPDATE_PORT 80
#endif
#define UPDATE_PATH "/util/wb/Amigravity"
#define WAIT_TICKS  (15 * 50)
#define QUIET_SECS  30          /* so long without a byte, and the connection is dead */
#define README_MAX  32768L
#define ARCHIVE_MAX (16L * 1024L * 1024L)
#define BLOCK       8192L
#define WORK_DRAWER "Amigravity-update"
#define NEWS_MAX    1200
#define PATH_LEN    256

enum { JOB_CHECK, JOB_INSTALL };
/* what the worker is doing, and how it ended */
enum { UPD_CHECKING, UPD_LOADING, UPD_VERIFYING, UPD_UNPACKING,
       UPD_LATEST, UPD_NEW, UPD_DONE, UPD_NONET, UPD_ANSWER, UPD_BADSIG, UPD_NOLHA, UPD_NOWRITE,
       UPD_STOPPED };
#define BUSY(s) ((s) < UPD_LATEST)

static struct {
    char dir[PATH_LEN];         /* the drawer of the program */
    char name[40];              /* and its file there */
    /* the window's process */
    struct Task *task;
    volatile BOOL alive;
    volatile BOOL quit;
    volatile BOOL sleeps;       /* waits for the user, a break wakes it */
    volatile BOOL manual;       /* the user waits for an answer */
    /* the worker */
    struct Task *w_task;
    volatile BOOL w_alive;
    volatile BOOL w_stop;
    UBYTE job;
    volatile UBYTE state;
    volatile ULONG got;
    BOOL restart;
    /* of the newer version */
    char ver[16];
    BOOL is_signed;
    ULONG size;
    UBYTE sha[64], sig[64];
    char news[NEWS_MAX];
    char kept[PATH_LEN];        /* the archive nobody could unpack */
} u;

/* ---- the network --------------------------------------------------------- */

LONG mc_lib_call(struct Library *base, LONG offset, LONG d0, LONG d1, LONG d2, LONG d3,
                 const void *a0, const void *a1, const void *a2, const void *a3);

#define S_SOCKET(d, t, p)       mc_lib_call(sb, -30, d, t, p, 0, 0, 0, 0, 0)
#define S_CONNECT(s, a, l)      mc_lib_call(sb, -54, s, l, 0, 0, a, 0, 0, 0)
#define S_SEND(s, b, l)         mc_lib_call(sb, -66, s, l, 0, 0, b, 0, 0, 0)
#define S_RECV(s, b, l)         mc_lib_call(sb, -78, s, l, 0, 0, b, 0, 0, 0)
#define S_GETSOCKOPT(s, v, l)   mc_lib_call(sb, -96, s, 0xffff, 0x1007, 0, v, l, 0, 0)
#define S_IOCTL(s, r, v)        mc_lib_call(sb, -114, s, (LONG)(r), 0, 0, v, 0, 0, 0)
#define S_CLOSE(s)              mc_lib_call(sb, -120, s, 0, 0, 0, 0, 0, 0, 0)
#define S_SELECT(n, r, w, t, m) mc_lib_call(sb, -126, n, (LONG)(m), 0, 0, r, w, 0, t)
#define S_ERRNO()               mc_lib_call(sb, -162, 0, 0, 0, 0, 0, 0, 0, 0)
#define S_HOST(n)               ((struct Host *)mc_lib_call(sb, -210, 0, 0, 0, 0, n, 0, 0, 0))

#define NONBLOCKING 0x8004667eUL
#define INPROGRESS  36

struct Host { char *name; char **aliases; LONG type; LONG len; UBYTE **addrs; };
struct Addr { UBYTE len, family; UWORD port; ULONG ip; UBYTE zero[8]; };

/* Ready to be read or written within QUIET_SECS, and nobody wants us to stop. */
static BOOL sock_wait(struct Library *sb, LONG s, BOOL write) {
    LONG i;
    for (i = 0; i < QUIET_SECS * 10; i++) {
        ULONG set[8], tv[2], sigs = SIGBREAKF_CTRL_C;
        LONG n;
        if (u.w_stop) return FALSE;
        memset(set, 0, sizeof(set));
        set[s >> 5] = 1UL << (s & 31);
        tv[0] = 0;
        tv[1] = 100000;
        n = S_SELECT(s + 1, write ? NULL : set, write ? set : NULL, tv, &sigs);
        if (n > 0) return TRUE;
        if (n < 0) return FALSE;
    }
    return FALSE;
}

typedef BOOL (*Sink)(APTR data, const UBYTE *buf, LONG len);

/* GET of one file; its bytes go to the sink. TRUE only if all of them came. */
static BOOL http_get(const char *ext, LONG most, Sink sink, APTR data, UBYTE *state) {
    struct Library *sb;
    struct Host *host;
    struct Addr to;
    char req[200];
    UBYTE *buf;
    LONG s = -1, n, len = 0, body = 0, want = -1, i, one = 1;
    BOOL ok = FALSE, head = TRUE;

    *state = UPD_NONET;
    sb = OpenLibrary((CONST_STRPTR)"bsdsocket.library", 3);
    if (!sb) return FALSE;
    buf = (UBYTE *)AllocVec(BLOCK, MEMF_PUBLIC);
    if (!buf) goto out;
    host = S_HOST(UPDATE_HOST);
    if (u.w_stop || !host || !host->addrs || !host->addrs[0]) goto out;
    memset(&to, 0, sizeof(to));
    to.len = sizeof(to);
    to.family = 2;
    to.port = UPDATE_PORT;
    CopyMem(host->addrs[0], &to.ip, 4);
    s = S_SOCKET(2, 1, 0);
    if (s < 0) goto out;
    if (s > 255) goto out;
    S_IOCTL(s, NONBLOCKING, &one);
    if (S_CONNECT(s, &to, sizeof(to)) != 0) {
        LONG err = 0, el = sizeof(err);
        if (S_ERRNO() != INPROGRESS || !sock_wait(sb, s, TRUE)) goto out;
        if (S_GETSOCKOPT(s, &err, &el) < 0 || err) goto out;
    }
    rt_strncpy(req, "GET " UPDATE_PATH, sizeof(req));
    rt_strcat_safe(req, ext, sizeof(req));
    rt_strcat_safe(req, " HTTP/1.0\r\nHost: " UPDATE_HOST "\r\nUser-Agent: Amigravity/" MC_VERSION
                        "\r\nConnection: close\r\n\r\n", sizeof(req));
    n = (LONG)rt_strlen(req);
    for (i = 0; i < n; ) {
        LONG k;
        if (!sock_wait(sb, s, TRUE)) goto out;
        k = S_SEND(s, req + i, n - i);
        if (k <= 0) goto out;
        i += k;
    }
    for (;;) {
        if (want >= 0 && body >= want) { ok = TRUE; break; }
        if (!sock_wait(sb, s, FALSE)) goto out;
        n = S_RECV(s, buf + len, BLOCK - len);
        if (n < 0) goto out;
        if (n == 0) break;                   /* short, unless "want" says otherwise */
        if (head) {
            LONG end = -1;
            len += n;
            for (i = 3; i < len && end < 0; i++) {
                if (buf[i] == '\n' && buf[i - 1] == '\r' && buf[i - 2] == '\n') end = i + 1;
            }
            if (end < 0) {
                if (len >= BLOCK) { *state = UPD_ANSWER; goto out; }
                continue;
            }
            *state = UPD_ANSWER;
            if (end < 16 || rt_strnicmp((char *)buf, "HTTP/1.", 7) != 0 ||
                rt_strnicmp((char *)buf + 9, "200", 3) != 0) goto out;
            for (i = 1; i < end - 16; i++) {
                if (buf[i - 1] == '\n' && rt_strnicmp((char *)buf + i, "Content-Length:", 15) == 0) {
                    want = 0;
                    for (i += 15; buf[i] == ' '; i++) { }
                    for (; buf[i] >= '0' && buf[i] <= '9' && want < ARCHIVE_MAX; i++) want = want * 10 + buf[i] - '0';
                    break;
                }
            }
            if (want < 0 || want > most) goto out;
            *state = UPD_NONET;
            head = FALSE;
            n = len - end;
            if (n > want) n = want;
            if (n && !sink(data, buf + end, n)) { *state = UPD_NOWRITE; goto out; }
            body = n;
            len = 0;
        } else {
            if (n > want - body) n = want - body;
            if (!sink(data, buf, n)) { *state = UPD_NOWRITE; goto out; }
            body += n;
        }
        u.got = (ULONG)body;
    }
out:
    if (s >= 0) S_CLOSE(s);
    if (buf) FreeVec(buf);
    CloseLibrary(sb);
    if (u.w_stop) { *state = UPD_STOPPED; ok = FALSE; }
    return ok;
}

/* ---- what the readme says ------------------------------------------------- */

typedef struct { char *text; LONG len; } Text;

static BOOL text_sink(APTR data, const UBYTE *buf, LONG len) {
    Text *t = (Text *)data;
    if (t->len + len >= README_MAX) return FALSE;
    CopyMem((APTR)buf, t->text + t->len, (ULONG)len);
    t->len += len;
    t->text[t->len] = '\0';
    return TRUE;
}

/* The rest of the first line at or after p that starts with the key. */
static const char *line_of(const char *p, const char *key) {
    ULONG n = rt_strlen(key);
    while (*p) {
        if (rt_strnicmp(p, key, n) == 0) {
            for (p += n; *p == ' ' || *p == '\t'; p++) { }
            return p;
        }
        while (*p && *p != '\n') p++;
        if (*p) p++;
    }
    return NULL;
}

static const char *take_version(const char *p, char *out, ULONG max) {
    ULONG n = 0;
    while (n < max - 1 && ((*p >= '0' && *p <= '9') || *p == '.')) out[n++] = *p++;
    out[n] = '\0';
    return p;
}

static LONG compare_versions(const char *a, const char *b) {
    while (*a || *b) {
        ULONG x = 0, y = 0;
        while (*a >= '0' && *a <= '9') x = x * 10 + (ULONG)(*a++ - '0');
        while (*b >= '0' && *b <= '9') y = y * 10 + (ULONG)(*b++ - '0');
        if (x != y) return x > y ? 1 : -1;
        if (*a) a++;
        if (*b) b++;
    }
    return 0;
}

static BOOL take_hex(const char *p, UBYTE *out, LONG n) {
    LONG i;
    for (i = 0; i < n * 2; i++) {
        UBYTE c = (UBYTE)p[i], v;
        if (c >= '0' && c <= '9') v = (UBYTE)(c - '0');
        else if (c >= 'a' && c <= 'f') v = (UBYTE)(c - 'a' + 10);
        else return FALSE;
        if (i & 1) out[i >> 1] = (UBYTE)(out[i >> 1] | v);
        else out[i >> 1] = (UBYTE)(v << 4);
    }
    return TRUE;
}

/* Two lines of 32 bytes each. */
static BOOL take_64(const char *p, const char *key, UBYTE *out) {
    p = line_of(p, key);
    if (!p || !take_hex(p, out, 32)) return FALSE;
    p = line_of(p, key);
    return (BOOL)(p && take_hex(p, out + 32, 32));
}

/* "Changes in 1.2.3" and the lines under it, up to the next such heading. */
static void take_news(const char *p) {
    char key[32];
    ULONG n = 0;
    BOOL bol = TRUE;

    u.news[0] = '\0';
    rt_strncpy(key, "Changes in ", sizeof(key));
    rt_strcat_safe(key, u.ver, sizeof(key));
    p = line_of(p, key);
    if (!p) return;
    while (*p && *p != '\n') p++;
    if (*p) p++;
    if (*p == '-') {
        while (*p && *p != '\n') p++;
        if (*p) p++;
    }
    while (*p && n < sizeof(u.news) - 2) {
        UBYTE c = (UBYTE)*p;
        if (bol && rt_strnicmp(p, "Changes in ", 11) == 0) break;
        if (c == '\n') {
            /* lines of one entry are joined: the window has a width of its own */
            if (p[1] == ' ' && p[2] == ' ') {
                while (p[1] == ' ') p++;
                u.news[n++] = ' ';
            } else u.news[n++] = '\n';
            bol = TRUE;
        } else {
            /* no escape sequences for MUI from the network */
            if (c >= 32 && c < 127) u.news[n++] = (char)c;
            bol = FALSE;
        }
        p++;
    }
    while (n && (u.news[n - 1] == '\n' || u.news[n - 1] == ' ')) n--;
    u.news[n] = '\0';
}

static UBYTE do_check(void) {
    Text t;
    const char *p;
    char ver[16];
    UBYTE st;

    u.ver[0] = '\0';
    u.is_signed = FALSE;
    t.len = 0;
    t.text = (char *)AllocVec(README_MAX, MEMF_PUBLIC | MEMF_CLEAR);
    if (!t.text) return UPD_NONET;
    if (http_get(".readme", README_MAX - 1, text_sink, &t, &st)) {
        st = UPD_ANSWER;
        p = line_of(t.text, "Version:");
        if (p) take_version(p, u.ver, sizeof(u.ver));
        if (u.ver[0] >= '0' && u.ver[0] <= '9') {
            st = UPD_LATEST;
            if (compare_versions(u.ver, MC_VERSION) > 0) {
                st = UPD_NEW;
                take_news(t.text);
                p = line_of(t.text, "Update-File:");
                if (p) {
                    p = take_version(p, ver, sizeof(ver));
                    while (*p == ' ') p++;
                    u.size = 0;
                    while (*p >= '0' && *p <= '9' && u.size < (ULONG)ARCHIVE_MAX) u.size = u.size * 10 + (ULONG)(*p++ - '0');
                    u.is_signed = (BOOL)(rt_strcmp(ver, u.ver) == 0 && u.size > 0 && u.size <= (ULONG)ARCHIVE_MAX &&
                                         take_64(t.text, "Update-Hash:", u.sha) &&
                                         take_64(t.text, "Update-Sign:", u.sig));
                }
            }
        }
    }
    FreeVec(t.text);
    return st;
}

/* The key's owner made exactly this archive, for exactly this version. */
static BOOL signature_ok(void) {
    static const char hx[] = "0123456789abcdef";
    char msg[240], nb[12], hex[130];
    int i;

    for (i = 0; i < 64; i++) {
        hex[i * 2] = hx[u.sha[i] >> 4];
        hex[i * 2 + 1] = hx[u.sha[i] & 15];
    }
    hex[128] = '\0';
    rt_fmt_u32(nb, u.size);
    rt_strncpy(msg, "AMIGRAVITY-UPDATE 1\n", sizeof(msg));
    rt_strcat_safe(msg, u.ver, sizeof(msg));
    rt_strcat_safe(msg, "\n", sizeof(msg));
    rt_strcat_safe(msg, nb, sizeof(msg));
    rt_strcat_safe(msg, "\n", sizeof(msg));
    rt_strcat_safe(msg, hex, sizeof(msg));
    rt_strcat_safe(msg, "\n", sizeof(msg));
    return (BOOL)(ed25519_verify(u.sig, (const unsigned char *)msg, rt_strlen(msg), update_key) != 0);
}

/* ---- files ---------------------------------------------------------------- */

typedef struct { char src[PATH_LEN], dst[PATH_LEN]; } Item;
#define ITEMS_MAX 64

typedef struct {
    BPTR fh;
    Sha512 sum;
    Item *items;
    LONG count;
    UBYTE *buf;
} Install;

static BOOL exists(const char *path) {
    BPTR l = Lock((CONST_STRPTR)path, ACCESS_READ);
    if (l) UnLock(l);
    return (BOOL)(l != 0);
}

static void path_of(char *out, const char *dir, const char *name) {
    rt_strncpy(out, dir, PATH_LEN);
    AddPart((STRPTR)out, (CONST_STRPTR)name, PATH_LEN);
}

static BOOL file_sink(APTR data, const UBYTE *buf, LONG len) {
    Install *in = (Install *)data;
    if (Write(in->fh, (APTR)buf, len) != len) return FALSE;
    sha512_update(&in->sum, buf, (unsigned long)len);
    return TRUE;
}

/* Only ever our own drawer. The first entry again and again: a drawer that shrinks
 * under ExNext() confuses some file systems. */
static void remove_tree(const char *path) {
    struct FileInfoBlock *fib = (struct FileInfoBlock *)AllocDosObject(DOS_FIB, NULL);
    char *sub = (char *)AllocVec(PATH_LEN, MEMF_PUBLIC);
    while (fib && sub) {
        BPTR l = Lock((CONST_STRPTR)path, ACCESS_READ);
        BOOL more;
        if (!l) break;
        more = (BOOL)(Examine(l, fib) && fib->fib_DirEntryType > 0 && ExNext(l, fib));
        UnLock(l);
        if (!more) break;
        path_of(sub, path, (const char *)fib->fib_FileName);
        if (fib->fib_DirEntryType > 0) remove_tree(sub);
        else {
            SetProtection((CONST_STRPTR)sub, 0);
            DeleteFile((CONST_STRPTR)sub);
        }
        if (exists(sub)) break;
    }
    if (sub) FreeVec(sub);
    if (fib) FreeDosObject(DOS_FIB, fib);
    DeleteFile((CONST_STRPTR)path);
}

static void add_item(Install *in, const char *sdir, const char *sname, const char *ddir, const char *dname) {
    Item *it;
    if (in->count >= ITEMS_MAX) return;
    it = &in->items[in->count];
    path_of(it->src, sdir, sname);
    path_of(it->dst, ddir, dname);
    in->count++;
}

/* What gets replaced: the program, its plugins, and those texts and languages that
 * are there already. Settings, icons and presets are the user's. */
static void collect(Install *in, const char *from) {
    static const char *const docs[] = { "Amigravity.guide", "Amigravity.readme", "README.txt", NULL };
    struct FileInfoBlock *fib = (struct FileInfoBlock *)AllocDosObject(DOS_FIB, NULL);
    char *a = (char *)AllocVec(PATH_LEN * 3, MEMF_PUBLIC), *b = a + PATH_LEN, *c = b + PATH_LEN;
    BPTR l;
    int i;

    in->count = 0;
    if (!fib || !a) goto out;
    add_item(in, from, "Amigravity", u.dir, u.name);
    for (i = 0; docs[i]; i++) {
        path_of(a, u.dir, docs[i]);
        path_of(b, from, docs[i]);
        if (exists(a) && exists(b)) add_item(in, from, docs[i], u.dir, docs[i]);
    }
    path_of(a, from, "Plugins");
    path_of(b, u.dir, "Plugins");
    if (exists(b) && (l = Lock((CONST_STRPTR)a, ACCESS_READ)) != 0) {
        if (Examine(l, fib)) while (ExNext(l, fib)) {
            if (fib->fib_DirEntryType < 0) add_item(in, a, (char *)fib->fib_FileName, b, (char *)fib->fib_FileName);
        }
        UnLock(l);
    }
    path_of(a, from, "Catalogs");
    if ((l = Lock((CONST_STRPTR)a, ACCESS_READ)) != 0) {
        if (Examine(l, fib)) while (ExNext(l, fib)) {
            const char *lang = (const char *)fib->fib_FileName;
            if (fib->fib_DirEntryType < 0) continue;
            for (i = 0; i < 2; i++) {
                if (i) rt_strncpy(b, "LOCALE:Catalogs", PATH_LEN);
                else path_of(b, u.dir, "Catalogs");
                AddPart((STRPTR)b, (CONST_STRPTR)lang, PATH_LEN);
                path_of(c, b, "Amigravity.catalog");
                if (exists(c)) {
                    path_of(c, a, lang);
                    add_item(in, c, "Amigravity.catalog", b, "Amigravity.catalog");
                }
            }
        }
        UnLock(l);
    }
out:
    if (a) FreeVec(a);
    if (fib) FreeDosObject(DOS_FIB, fib);
}

static char *with(char *out, const char *path, const char *ext) {
    rt_strncpy(out, path, PATH_LEN);
    rt_strcat_safe(out, ext, PATH_LEN);
    return out;
}

static BOOL copy_file(Install *in, const char *from, const char *to) {
    BPTR a = Open((CONST_STRPTR)from, MODE_OLDFILE), b = 0;
    BOOL ok = FALSE;
    LONG n;
    if (a && (b = Open((CONST_STRPTR)to, MODE_NEWFILE)) != 0) {
        while ((n = Read(a, in->buf, BLOCK)) > 0 && Write(b, in->buf, n) == n) { }
        ok = (BOOL)(n == 0);
        if (!Close(b)) ok = FALSE;
    }
    if (a) Close(a);
    return ok;
}

/* First every new file next to the old one, then all names at once. If anything goes
 * wrong, the old files get their names back. */
static BOOL put_files(Install *in) {
    static char x[PATH_LEN + 8], y[PATH_LEN + 8];
    LONG i, done = 0;
    BOOL ok = (BOOL)(in->count > 0);

    for (i = 0; i < in->count && ok; i++) {
        ok = (BOOL)(!u.w_stop && copy_file(in, in->items[i].src, with(x, in->items[i].dst, ".new")));
    }
    for (i = 0; i < in->count && ok; i++) {
        const char *dst = in->items[i].dst;
        BOOL had = exists(dst);
        with(x, dst, ".new");
        with(y, dst, ".old");
        SetProtection((CONST_STRPTR)y, 0);
        DeleteFile((CONST_STRPTR)y);
        if (had && !Rename((CONST_STRPTR)dst, (CONST_STRPTR)y)) ok = FALSE;
        else if (!Rename((CONST_STRPTR)x, (CONST_STRPTR)dst)) {
            if (had) Rename((CONST_STRPTR)y, (CONST_STRPTR)dst);
            ok = FALSE;
        } else done = i + 1;
    }
    for (i = 0; i < in->count; i++) {
        const char *dst = in->items[i].dst;
        with(x, dst, ".new");
        with(y, dst, ".old");
        if (!ok) {
            if (i < done) {
                DeleteFile((CONST_STRPTR)dst);
                Rename((CONST_STRPTR)y, (CONST_STRPTR)dst);
            }
            DeleteFile((CONST_STRPTR)x);
        } else if (i > 0) DeleteFile((CONST_STRPTR)y);    /* the old program stays, as .old */
    }
    return ok;
}

static BOOL unpack(const char *archive, const char *to) {
    struct TagItem t[4];
    char *line = (char *)AllocVec(PATH_LEN * 2 + 40, MEMF_PUBLIC);
    BPTR in = Open((CONST_STRPTR)"NIL:", MODE_OLDFILE), out = Open((CONST_STRPTR)"NIL:", MODE_NEWFILE);
    LONG rc = 20;
    if (line && in && out) {
        ULONG max = PATH_LEN * 2 + 40;
        rt_strncpy(line, "C:lha -q -m x \"", max);
        rt_strcat_safe(line, archive, max);
        rt_strcat_safe(line, "\" \"", max);
        rt_strcat_safe(line, to, max);
        rt_strcat_safe(line, "/\"", max);
        t[0].ti_Tag = SYS_Input;    t[0].ti_Data = (ULONG)in;
        t[1].ti_Tag = SYS_Output;   t[1].ti_Data = (ULONG)out;
        t[2].ti_Tag = NP_StackSize; t[2].ti_Data = 32768;
        t[3].ti_Tag = TAG_DONE;     t[3].ti_Data = 0;
        rc = SystemTagList((CONST_STRPTR)line, t);
    }
    if (in) Close(in);
    if (out) Close(out);
    if (line) FreeVec(line);
    return (BOOL)(rc >= 0 && rc < 10);
}

static UBYTE do_install(void) {
    static char work[PATH_LEN], arc[PATH_LEN], from[PATH_LEN];
    Install *in;
    UBYTE st, sum[64];
    BPTR l;
    BOOL ok, keep = FALSE;
    int i, bad = 0;

    u.state = UPD_VERIFYING;
    if (!signature_ok()) return UPD_BADSIG;
    in = (Install *)AllocVec(sizeof(*in), MEMF_PUBLIC | MEMF_CLEAR);
    if (!in) return UPD_NOWRITE;
    in->items = (Item *)AllocVec(sizeof(Item) * ITEMS_MAX, MEMF_PUBLIC);
    in->buf = (UBYTE *)AllocVec(BLOCK, MEMF_PUBLIC);
    path_of(work, u.dir, WORK_DRAWER);
    path_of(arc, work, "Amigravity.lha");
    path_of(from, work, "Amigravity");
    remove_tree(work);
    st = UPD_NOWRITE;
    if (!in->items || !in->buf) goto out;
    l = CreateDir((CONST_STRPTR)work);
    if (!l) goto out;
    UnLock(l);
    in->fh = Open((CONST_STRPTR)arc, MODE_NEWFILE);
    if (!in->fh) goto out;
    sha512_init(&in->sum);
    u.got = 0;
    u.state = UPD_LOADING;
    ok = http_get(".lha", (LONG)u.size, file_sink, in, &st);
    if (!Close(in->fh) && ok) { ok = FALSE; st = UPD_NOWRITE; }
    if (!ok) goto out;
    sha512_final(&in->sum, sum);
    for (i = 0; i < 64; i++) bad |= sum[i] ^ u.sha[i];
    st = UPD_BADSIG;
    if (bad || u.got != u.size) goto out;
    u.state = UPD_UNPACKING;
    st = UPD_NOLHA;
    if (!exists("C:lha") || !unpack(arc, work)) { keep = TRUE; goto out; }
    path_of(u.kept, from, "Amigravity");
    if (!exists(u.kept)) { keep = TRUE; goto out; }
    collect(in, from);
    st = put_files(in) ? UPD_DONE : UPD_NOWRITE;
out:
    if (keep) {
        /* checked and good: the user can unpack it */
        remove_tree(from);
        rt_strncpy(u.kept, arc, sizeof(u.kept));
    } else remove_tree(work);
    if (in->items) FreeVec(in->items);
    if (in->buf) FreeVec(in->buf);
    FreeVec(in);
    return u.w_stop && st != UPD_DONE ? UPD_STOPPED : st;
}

/* ---- the worker ------------------------------------------------------------ */

static void worker(void) {
    struct Process *me = (struct Process *)FindTask(NULL);
    UBYTE st;
    me->pr_WindowPtr = (APTR)-1;     /* no "please insert volume" */
    u.w_task = (struct Task *)me;
    st = (u.job == JOB_INSTALL) ? do_install() : do_check();
    Forbid();                        /* until this code is left */
    u.w_task = NULL;
    u.state = st;
    u.w_alive = FALSE;
}

static BOOL start_process(APTR entry, const char *name, ULONG stack) {
    struct TagItem t[5];
    t[0].ti_Tag = NP_Entry;     t[0].ti_Data = (ULONG)entry;
    t[1].ti_Tag = NP_Name;      t[1].ti_Data = (ULONG)name;
    t[2].ti_Tag = NP_StackSize; t[2].ti_Data = stack;
    t[3].ti_Tag = NP_Priority;  t[3].ti_Data = (ULONG)-1;
    t[4].ti_Tag = TAG_DONE;     t[4].ti_Data = 0;
    return (BOOL)(CreateNewProc(t) != NULL);
}

static void start_worker(UBYTE job) {
    u.job = job;
    u.got = 0;
    u.w_stop = FALSE;
    u.state = (job == JOB_INSTALL) ? UPD_VERIFYING : UPD_CHECKING;
    u.w_alive = TRUE;
    if (!start_process((APTR)worker, "Amigravity network", 24576)) {
        u.w_alive = FALSE;
        u.state = UPD_NONET;
    }
}

/* The break reaches also a stack that waits for an answer of the name server. */
static void stop_worker(void) {
    u.w_stop = TRUE;
    while (u.w_alive) {
        Forbid();
        if (u.w_alive && u.w_task) Signal(u.w_task, SIGBREAKF_CTRL_C);
        Permit();
        Delay(5);
    }
}

/* ---- the window ------------------------------------------------------------ */

enum { ID_CLOSE = 1, ID_UPDATE, ID_RESTART };

static BOOL can_install(void) {
#ifdef MC_LOCAL_VARIANT
    return FALSE;                    /* the published program is not this one */
#else
    return u.is_signed;
#endif
}

static void say(UBYTE st, char *out, ULONG max) {
    McStrId id = MC_MSG_UPD_CHECKING;
    switch (st) {
        case UPD_LOADING:   id = MC_MSG_UPD_LOADING; break;
        case UPD_VERIFYING: id = MC_MSG_UPD_VERIFYING; break;
        case UPD_UNPACKING: id = MC_MSG_UPD_UNPACKING; break;
        case UPD_LATEST:    id = MC_MSG_UPD_LATEST; break;
        case UPD_NEW:       id = MC_MSG_UPD_NEW; break;
        case UPD_DONE:      id = MC_MSG_UPD_DONE; break;
        case UPD_NONET:     id = MC_MSG_UPD_NONET; break;
        case UPD_ANSWER:    id = MC_MSG_UPD_ANSWER; break;
        case UPD_BADSIG:    id = MC_MSG_UPD_BADSIG; break;
        case UPD_NOLHA:     id = MC_MSG_UPD_NOLHA; break;
        case UPD_NOWRITE:   id = MC_MSG_UPD_NOWRITE; break;
        default: break;
    }
    rt_strncpy(out, mc_str(id), max);
    if (st == UPD_NEW) {
        rt_strcat_safe(out, " ", max);
        rt_strcat_safe(out, u.ver, max);
    }
    if (st == UPD_NEW || st == UPD_LATEST) {
        rt_strcat_safe(out, "\n", max);
        rt_strcat_safe(out, mc_str(MC_MSG_UPD_YOURS), max);
        rt_strcat_safe(out, " " MC_VERSION, max);
    }
    if (st == UPD_NEW && !can_install()) {
        rt_strcat_safe(out, "\n", max);
        rt_strcat_safe(out, mc_str(MC_MSG_ABOUT_PAGE), max);
        rt_strcat_safe(out, " " MC_PAGE, max);
    }
    if (st == UPD_NOLHA) {
        rt_strcat_safe(out, "\n", max);
        rt_strcat_safe(out, u.kept, max);
    }
}

static ULONG method(APTR obj, APTR msg) {
    return CallHookPkt(&OCLASS(obj)->cl_Dispatcher, obj, msg);
}

static void set_attr(APTR obj, ULONG attr, ULONG val) {
    struct TagItem t[2];
    if (!obj) return;
    t[0].ti_Tag = attr;     t[0].ti_Data = val;
    t[1].ti_Tag = TAG_DONE; t[1].ti_Data = 0;
    SetAttrsA(obj, t);
}

static ULONG get_attr(APTR obj, ULONG attr) {
    ULONG v = 0;
    GetAttr(attr, obj, &v);
    return v;
}

static void on(APTR obj, ULONG attr, ULONG val, APTR app, ULONG id) {
    struct { ULONG m, attr, val; APTR dest; ULONG n, p1, p2; } msg;
    msg.m = MUIM_Notify;
    msg.attr = attr;
    msg.val = val;
    msg.dest = app;
    msg.n = 2;
    msg.p1 = MUIM_Application_ReturnID;
    msg.p2 = id;
    method(obj, &msg);
}

static APTR button(const char *text) {
    ULONG p[1];
    APTR b;
    p[0] = (ULONG)text;
    b = MUI_MakeObjectA(MUIO_Button, p);
    set_attr(b, MUIA_CycleChain, 1);
    return b;
}

static APTR group(BOOL horiz, const APTR *kids, int n) {
    struct TagItem t[10];
    int i, k = 0;
    t[k].ti_Tag = MUIA_Group_Horiz;   t[k++].ti_Data = (ULONG)horiz;
    t[k].ti_Tag = MUIA_Group_Spacing; t[k++].ti_Data = 6;
    for (i = 0; i < n; i++) {
        if (!kids[i]) continue;
        t[k].ti_Tag = MUIA_Group_Child; t[k++].ti_Data = (ULONG)kids[i];
    }
    t[k].ti_Tag = TAG_DONE; t[k].ti_Data = 0;
    return MUI_NewObjectA(MUIC_Group, t);
}

/* FALSE: no window, somebody must ask without MUI. */
static BOOL mui_window(void) {
    static char text[640];
    struct TagItem t[7];
    APTR a[5], app, win, txt, gauge, news = NULL, lv = NULL, b_upd, b_res, b_later, b_cancel, b_ok;
    struct MUIP_Application_NewInput ni;
    ULONG sigs = 0, kb = 0;
    UBYTE shown = 255;
    BOOL ok = FALSE;

    t[0].ti_Tag = MUIA_Frame;         t[0].ti_Data = MUIV_Frame_Text;
    t[1].ti_Tag = MUIA_Background;    t[1].ti_Data = MUII_TextBack;
    t[2].ti_Tag = MUIA_Text_PreParse; t[2].ti_Data = (ULONG)"\33c";
    t[3].ti_Tag = MUIA_InnerLeft;     t[3].ti_Data = 32;
    t[4].ti_Tag = MUIA_InnerRight;    t[4].ti_Data = 32;
    t[5].ti_Tag = TAG_DONE;           t[5].ti_Data = 0;
    txt = MUI_NewObjectA(MUIC_Text, t);
    t[0].ti_Tag = MUIA_Frame;         t[0].ti_Data = MUIV_Frame_Gauge;
    t[1].ti_Tag = MUIA_Gauge_Horiz;   t[1].ti_Data = TRUE;
    t[2].ti_Tag = MUIA_Gauge_Max;     t[2].ti_Data = 100;
    t[3].ti_Tag = MUIA_ShowMe;        t[3].ti_Data = FALSE;
    t[4].ti_Tag = TAG_DONE;           t[4].ti_Data = 0;
    gauge = MUI_NewObjectA(MUIC_Gauge, t);
    t[0].ti_Tag = MUIA_Frame;         t[0].ti_Data = MUIV_Frame_ReadList;
    t[1].ti_Tag = TAG_DONE;           t[1].ti_Data = 0;
    news = MUI_NewObjectA(MUIC_Floattext, t);
    if (news) {
        t[0].ti_Tag = MUIA_Listview_List;  t[0].ti_Data = (ULONG)news;
        t[1].ti_Tag = MUIA_Listview_Input; t[1].ti_Data = FALSE;
        t[2].ti_Tag = MUIA_ShowMe;         t[2].ti_Data = FALSE;
        t[3].ti_Tag = TAG_DONE;            t[3].ti_Data = 0;
        lv = MUI_NewObjectA(MUIC_Listview, t);
    }
    a[0] = b_upd    = button(mc_str(MC_MSG_UPD_INSTALL));
    a[1] = b_res    = button(mc_str(MC_MSG_UPD_RESTART));
    a[2] = b_later  = button(mc_str(MC_MSG_UPD_LATER));
    a[3] = b_cancel = button(mc_str(MC_MSG_BTN_CANCEL));
    a[4] = b_ok     = button(mc_str(MC_MSG_BTN_OK));
    a[3] = group(TRUE, a, 5);
    a[0] = txt; a[1] = gauge; a[2] = lv;
    t[0].ti_Tag = MUIA_Window_Title;      t[0].ti_Data = (ULONG)mc_str(MC_MSG_UPD_TITLE);
    /* no Window_ID: its size would be remembered, and what it shows changes */
    t[1].ti_Tag = MUIA_Window_RootObject; t[1].ti_Data = (ULONG)group(FALSE, a, 4);
    t[2].ti_Tag = TAG_DONE;               t[2].ti_Data = 0;
    win = MUI_NewObjectA(MUIC_Window, t);
    t[0].ti_Tag = MUIA_Application_Title;  t[0].ti_Data = (ULONG)"Amigravity Update";
    t[1].ti_Tag = MUIA_Application_Base;   t[1].ti_Data = (ULONG)"MCUPDATE";
    t[2].ti_Tag = MUIA_Application_Window; t[2].ti_Data = (ULONG)win;
    app = win ? MUI_NewObjectA(MUIC_Application, t) : NULL;
    if (!app) {
        if (win) MUI_DisposeObject(win);
        return FALSE;
    }
    on(win, MUIA_Window_CloseRequest, TRUE, app, ID_CLOSE);
    on(b_later, MUIA_Pressed, FALSE, app, ID_CLOSE);
    on(b_cancel, MUIA_Pressed, FALSE, app, ID_CLOSE);
    on(b_ok, MUIA_Pressed, FALSE, app, ID_CLOSE);
    on(b_upd, MUIA_Pressed, FALSE, app, ID_UPDATE);
    on(b_res, MUIA_Pressed, FALSE, app, ID_RESTART);

    ni.MethodID = MUIM_Application_NewInput;
    ni.signal = (LONGBITS *)&sigs;
    while (!u.quit) {
        UBYTE st = u.state;
        ULONG id;

        if (st != shown) {
            shown = st;
            kb = 0;
            if (st == UPD_STOPPED) break;
            /* opened anew for the news and after them: only then MUI gives it the size it needs */
            if (ok && (st == UPD_NEW || (st == UPD_VERIFYING && lv))) {
                set_attr(win, MUIA_Window_Open, FALSE);
                ok = FALSE;
            }
            say(st, text, sizeof(text));
            set_attr(txt, MUIA_Text_Contents, (ULONG)text);
            set_attr(gauge, MUIA_ShowMe, st == UPD_LOADING);
            if (st == UPD_NEW && lv && u.news[0]) {
                set_attr(news, MUIA_Floattext_Text, (ULONG)u.news);
                set_attr(lv, MUIA_ShowMe, TRUE);
            } else set_attr(lv, MUIA_ShowMe, FALSE);
            set_attr(b_upd, MUIA_ShowMe, st == UPD_NEW && can_install());
            set_attr(b_res, MUIA_ShowMe, st == UPD_DONE);
            set_attr(b_later, MUIA_ShowMe, st == UPD_DONE || (st == UPD_NEW && can_install()));
            set_attr(b_cancel, MUIA_ShowMe, st <= UPD_VERIFYING);
            set_attr(b_ok, MUIA_ShowMe, !BUSY(st) && st != UPD_DONE && !(st == UPD_NEW && can_install()));
            if (!ok) {
                set_attr(win, MUIA_Window_Open, TRUE);
                ok = (BOOL)(get_attr(win, MUIA_Window_Open) != 0);
                if (!ok) break;
            }
            if (st == UPD_NEW && can_install()) set_attr(win, MUIA_Window_ActiveObject, (ULONG)b_upd);
        }
        if (st == UPD_LOADING && u.size && (u.got >> 10) != kb) {
            kb = u.got >> 10;
            set_attr(gauge, MUIA_Gauge_Current, kb * 100 / ((u.size >> 10) + 1));
        }
        id = method(app, &ni);
        if (id == ID_CLOSE || id == (ULONG)MUIV_Application_ReturnID_Quit) {
            if (st == UPD_UNPACKING) continue;       /* files are being replaced: a moment */
            break;
        }
        if (id == ID_UPDATE && shown == UPD_NEW && !u.w_alive) { start_worker(JOB_INSTALL); continue; }
        if (id == ID_RESTART && shown == UPD_DONE) { u.restart = TRUE; break; }
        if (id) continue;
        if (BUSY(st)) {
            Delay(4);
            sigs = SetSignal(0, sigs) & sigs;
        } else if (sigs) {
            u.sleeps = TRUE;
            if (!u.quit) sigs = Wait(sigs | SIGBREAKF_CTRL_C);
            u.sleeps = FALSE;
        }
    }
    set_attr(win, MUIA_Window_Open, FALSE);
    stop_worker();
    SetSignal(0, SIGBREAKF_CTRL_C);
    MUI_DisposeObject(app);
    return ok;
}

/* The system's requester; the button on the left gives TRUE. */
static BOOL plain_ask(const char *gadgets) {
    static char text[640];
    struct EasyStruct es;
    say(u.state, text, sizeof(text));
    es.es_StructSize = sizeof(es);
    es.es_Flags = 0;
    es.es_Title = (UBYTE *)mc_str(MC_MSG_UPD_TITLE);
    es.es_TextFormat = (UBYTE *)"%s";
    es.es_GadgetFormat = (UBYTE *)gadgets;
    {
        ULONG arg = (ULONG)text;
        struct Window *req = BuildEasyRequestArgs(NULL, &es, 0, &arg);
        LONG n = 0;
        if (!req || req == (struct Window *)1) return FALSE;
        /* looked at from time to time: the program may want to end */
        while (!u.quit && (n = SysReqHandler(req, NULL, FALSE)) == -2) Delay(5);
        FreeSysRequest(req);
        return (BOOL)(!u.quit && n == 1);
    }
}

static void wait_for_worker(void) {
    while (u.w_alive && !u.quit) Delay(5);
    if (u.quit) stop_worker();
}

static void plain_window(void) {
    char gads[80];
    wait_for_worker();
    if (u.quit) return;
    if (u.state == UPD_NEW && can_install()) {
        rt_strncpy(gads, mc_str(MC_MSG_UPD_INSTALL), sizeof(gads));
        rt_strcat_safe(gads, "|", sizeof(gads));
        rt_strcat_safe(gads, mc_str(MC_MSG_UPD_LATER), sizeof(gads));
        if (!plain_ask(gads) || u.quit) return;
        start_worker(JOB_INSTALL);
        wait_for_worker();
        if (u.quit) return;
    }
    if (u.state == UPD_DONE) {
        rt_strncpy(gads, mc_str(MC_MSG_UPD_RESTART), sizeof(gads));
        rt_strcat_safe(gads, "|", sizeof(gads));
        rt_strcat_safe(gads, mc_str(MC_MSG_UPD_LATER), sizeof(gads));
        u.restart = plain_ask(gads);
    } else plain_ask(mc_str(MC_MSG_BTN_OK));
}

static struct Task *g_main;

static void window_process(void) {
    struct Library *mui;
    LONG i;

    u.task = FindTask(NULL);
    for (i = 0; i < WAIT_TICKS && !u.manual && !u.quit; i += 10) Delay(10);
    if (!u.quit) {
        start_worker(JOB_CHECK);
        if (!u.manual) {
            /* not a word unless there is news, or the user asks meanwhile */
            while (u.w_alive && !u.quit && !u.manual) Delay(10);
        }
        if (u.quit) stop_worker();
        else if (u.manual || u.state == UPD_NEW) {
            mui = OpenLibrary((CONST_STRPTR)MUIMASTER_NAME, 19);
            if (mui) {
                /* one base for all who open it; the preferences keep theirs open */
                if (!MUIMasterBase) MUIMasterBase = OpenLibrary((CONST_STRPTR)MUIMASTER_NAME, 19);
                if (!mui_window() && !u.quit) plain_window();
                CloseLibrary(mui);
            } else plain_window();
        }
    }
    Forbid();                        /* until this code is left */
    u.task = NULL;
    if (u.restart && g_main && !u.quit) Signal(g_main, SIGBREAKF_CTRL_C);
    u.alive = FALSE;
}

static void start_window(BOOL manual) {
    if (u.alive) {
        if (manual) u.manual = TRUE;
        return;
    }
    if (!u.dir[0] || u.restart) return;
    u.manual = manual;
    u.quit = FALSE;
    u.alive = TRUE;
    if (!start_process((APTR)window_process, "Amigravity update", 32768)) u.alive = FALSE;
}

/* ---- the program's side ------------------------------------------------------ */

void update_init(struct WBStartup *wb) {
    BPTR home = GetProgramDir();

    g_main = FindTask(NULL);
    if (!home || !NameFromLock(home, (STRPTR)u.dir, sizeof(u.dir))) u.dir[0] = '\0';
    if (rt_strlen(u.dir) > PATH_LEN - 80) u.dir[0] = '\0';
    u.name[0] = '\0';
    if (wb && wb->sm_NumArgs > 0 && wb->sm_ArgList[0].wa_Name) {
        rt_strncpy(u.name, (const char *)FilePart((CONST_STRPTR)wb->sm_ArgList[0].wa_Name), sizeof(u.name));
    } else {
        char full[PATH_LEN];
        if (GetProgramName((STRPTR)full, sizeof(full))) {
            rt_strncpy(u.name, (const char *)FilePart((CONST_STRPTR)full), sizeof(u.name));
        }
    }
    if (!u.name[0]) rt_strncpy(u.name, "Amigravity", sizeof(u.name));
}

void update_check(void) {
    start_window(TRUE);
}

void update_check_later(void) {
    start_window(FALSE);
}

void update_shutdown(void) {
    if (!DOSBase) return;
    u.quit = TRUE;
    while (u.alive) {
        /* Once, and only out of its sleep: a break that comes while MUI 5 disposes of
         * the window's application brings the whole machine down. */
        Forbid();
        if (u.alive && u.sleeps) {
            u.sleeps = FALSE;
            Signal(u.task, SIGBREAKF_CTRL_C);
        }
        Permit();
        Delay(5);
    }
}

void update_restart(void) {
    struct TagItem t[1];
    char line[PATH_LEN + 60];
    APTR all;
    if (!u.restart || !DOSBase) return;
    /* More than there is: the system throws out what nobody uses, among it the old
     * catalog. Without this the new program would get its texts from the old one. */
    all = AllocMem(0x7ffffff0UL, MEMF_PUBLIC);
    if (all) FreeMem(all, 0x7ffffff0UL);
    rt_strncpy(line, "Run >NIL: <NIL: \"", sizeof(line));
    rt_strcat_safe(line, u.dir, sizeof(line));
    AddPart((STRPTR)line + 17, (CONST_STRPTR)u.name, PATH_LEN);
    rt_strcat_safe(line, "\"", sizeof(line));
    t[0].ti_Tag = TAG_DONE;
    t[0].ti_Data = 0;
    SystemTagList((CONST_STRPTR)line, t);
}
