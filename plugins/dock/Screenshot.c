/* Screenshot.mcdock: the screen, the active window or a part chosen with the mouse, saved
 * as an IFF or PNG picture, at once or after a while. A click repeats the last kind. Needs API 3. */
#include "mcdock_proc.h"

#include <dos/datetime.h>
#include <exec/execbase.h>
#include <exec/memory.h>
#include <graphics/gfxbase.h>
#include <graphics/rpattr.h>
#include <graphics/view.h>
#include <intuition/intuition.h>
#include <intuition/intuitionbase.h>
#include <workbench/workbench.h>
#include <libraries/asl.h>
#include <proto/asl.h>
#include <proto/dos.h>
#include <proto/exec.h>
#include <proto/graphics.h>
#include <proto/icon.h>
#include <proto/intuition.h>

struct GfxBase *GfxBase;
struct Library *IconBase;
struct Library *AslBase;
static struct Library *CyberBase;

const char mcdock_name[] = "Screenshot.mcdock";
const char mcdock_id[] = "Screenshot.mcdock 1.0 (24.12.2026)\r\n";

#define VAR_NAME   "Amigravity.screenshot"
#define HOME       "SYS:Screenshots"
#define DRAWER_MAX 160

enum { WHOLE, WINDOW, PART, KINDS, ASK_DRAWER };
enum { E_WHOLE, E_WINDOW, E_PART, E_WAIT3, E_WAIT10, E_PNG, E_DRAWER, E_OPEN, ENTRIES };

typedef struct Shot {
    McProc proc;
    UWORD kind, job;
    UWORD wait;                  /* seconds */
    UWORD png;
    char drawer[DRAWER_MAX];
    struct Task *dock;
    struct Window *active;       /* the last active one that is not the Dock's */
    volatile WORD left;          /* seconds, for the icon */
    volatile BOOL taken;         /* the picture is there, now it is written */
    volatile BOOL changed;       /* the drawer: to be remembered */
    char last[40];
    BOOL open;
    LONG drawn;
} Shot;

static BOOL g_polish;
#define PL(p, e) (g_polish ? (p) : (e))

void mcdock_lib_exit(void) {
    if (CyberBase) CloseLibrary(CyberBase);
    if (IconBase) CloseLibrary(IconBase);
    if (GfxBase) CloseLibrary((struct Library *)GfxBase);
    CyberBase = IconBase = NULL; GfxBase = NULL;
    mp_libs_close();
}

ULONG mcdock_lib_init(void) {
    g_polish = mcdock_polish();
    GfxBase = (struct GfxBase *)OpenLibrary((CONST_STRPTR)"graphics.library", 39);
    IconBase = OpenLibrary((CONST_STRPTR)"icon.library", 39);
    CyberBase = OpenLibrary((CONST_STRPTR)"cybergraphics.library", 40);
    if (mp_libs_open() && GfxBase && IconBase) return 1;
    mcdock_lib_exit();
    return 0;
}

/* ---- pixels --------------------------------------------------------------- */

static ULONG cyber_attr(struct BitMap *bm, ULONG attr) {
    register ULONG a0 __asm__("a0") = (ULONG)bm;
    register ULONG d0 __asm__("d0") = attr;
    register ULONG a1 __asm__("a1") = (ULONG)CyberBase;
    __asm__ __volatile__("move.l %%a6,-(%%sp)\n\tmove.l %%a1,%%a6\n\tjsr -96(%%a6)\n\tmove.l (%%sp)+,%%a6"
                         : "+r"(a0), "+r"(d0), "+r"(a1) : : "d1", "cc", "memory");
    return d0;
}

static BOOL is_true_colour(struct BitMap *bm) {
    return (BOOL)(CyberBase && cyber_attr(bm, 0x80000008UL) && cyber_attr(bm, 0x80000007UL) > 8);
}

/* One row as R G B. */
static void read_row(struct RastPort *rp, UBYTE *rgb, LONG x, LONG y, LONG w) {
    register ULONG a0 __asm__("a0") = (ULONG)rgb;
    register ULONG d0 __asm__("d0") = 0;
    register ULONG d1 __asm__("d1") = 0;
    register ULONG d2 __asm__("d2") = (ULONG)(w * 3);
    register ULONG a1 __asm__("a1") = (ULONG)rp;
    register ULONG d3 __asm__("d3") = (ULONG)x;
    register ULONG d4 __asm__("d4") = (ULONG)y;
    register ULONG d5 __asm__("d5") = (ULONG)w;
    register ULONG d6 __asm__("d6") = 1;
    register ULONG d7 __asm__("d7") = 0;
    register ULONG a2 __asm__("a2") = (ULONG)CyberBase;
    __asm__ __volatile__("move.l %%a6,-(%%sp)\n\tmove.l %%a2,%%a6\n\tjsr -120(%%a6)\n\tmove.l (%%sp)+,%%a6"
                         : "+r"(a0), "+r"(d0), "+r"(d1), "+r"(a1)
                         : "r"(d2), "r"(d3), "r"(d4), "r"(d5), "r"(d6), "r"(d7), "r"(a2) : "cc", "memory");
}

/* ---- the file ------------------------------------------------------------- */

#define OUT_MAX 32768

typedef struct Out {
    BPTR fh;
    UBYTE *buf;
    LONG used, total;
    BOOL bad;
} Out;

static void flush(Out *o) {
    if (o->used && Write(o->fh, o->buf, o->used) != o->used) o->bad = TRUE;
    o->used = 0;
}

static void put(Out *o, const void *data, LONG n) {
    const UBYTE *s = data;
    o->total += n;
    while (n > 0) {
        LONG k = OUT_MAX - o->used;
        if (k > n) k = n;
        memcpy(o->buf + o->used, s, k);
        o->used += k;
        s += k;
        n -= k;
        if (o->used == OUT_MAX) flush(o);
    }
}

static void put_long(Out *o, ULONG v) { put(o, &v, 4); }

/* ByteRun1: runs of three and more. */
static void put_row(Out *o, const UBYTE *s, LONG n) {
    LONG i = 0;
    while (i < n) {
        LONG k = 1;
        UBYTE c;
        while (i + k < n && k < 128 && s[i + k] == s[i]) k++;
        if (k >= 3) {
            c = (UBYTE)(257 - k);
            put(o, &c, 1);
            put(o, s + i, 1);
            i += k;
            continue;
        }
        k = 0;
        while (i + k < n && k < 128 &&
               !(i + k + 2 < n && s[i + k] == s[i + k + 1] && s[i + k] == s[i + k + 2])) k++;
        c = (UBYTE)(k - 1);
        put(o, &c, 1);
        put(o, s + i, k);
        i += k;
    }
}

/* Eight pixels to one byte of each of eight planes, plane 0 first (from Hacker's Delight). */
static void turn(const UBYTE *px, LONG step, UBYTE *plane, LONG row) {
    ULONG x = ((ULONG)px[0] << 24) | ((ULONG)px[step] << 16) | ((ULONG)px[step * 2] << 8) | px[step * 3];
    ULONG y = ((ULONG)px[step * 4] << 24) | ((ULONG)px[step * 5] << 16) | ((ULONG)px[step * 6] << 8) | px[step * 7];
    ULONG t;
    t = (x ^ (x >> 7)) & 0x00AA00AAUL; x = x ^ t ^ (t << 7);
    t = (y ^ (y >> 7)) & 0x00AA00AAUL; y = y ^ t ^ (t << 7);
    t = (x ^ (x >> 14)) & 0x0000CCCCUL; x = x ^ t ^ (t << 14);
    t = (y ^ (y >> 14)) & 0x0000CCCCUL; y = y ^ t ^ (t << 14);
    t = (x & 0xF0F0F0F0UL) | ((y >> 4) & 0x0F0F0F0FUL);
    y = ((x << 4) & 0xF0F0F0F0UL) | (y & 0x0F0F0F0FUL);
    x = t;
    plane[7 * row] = (UBYTE)(x >> 24); plane[6 * row] = (UBYTE)(x >> 16);
    plane[5 * row] = (UBYTE)(x >> 8);  plane[4 * row] = (UBYTE)x;
    plane[3 * row] = (UBYTE)(y >> 24); plane[2 * row] = (UBYTE)(y >> 16);
    plane[row] = (UBYTE)(y >> 8);      plane[0] = (UBYTE)y;
}

typedef struct Picture {
    struct BitMap *bm;           /* a copy, or the screen's own when there is no memory */
    BOOL copy, colour;           /* colour: more than 8 bits */
    LONG x, y, w, h, full_w, full_h;
    LONG depth, colours;
    ULONG mode;
    ULONG pal[256 * 3];
} Picture;

/* ---- PNG: deflate with its fixed codes, one look back by a hash and one to the row
 * above, which is where the pixels of a screen repeat ---- */

#define WIN_MAX 65000L
#define FAR     32768L
#define HASHES  4096
#define IDAT    16384

typedef struct Zip {
    Out *o;
    UBYTE *win;
    ULONG *head;                 /* where a hash was seen last, plus 1 */
    ULONG crc[256];
    UBYTE *out;
    LONG fill, pos, row, used;
    ULONG bits, a, b;
    int nbits;
} Zip;

static void chunk(Zip *z, const char *name, const UBYTE *data, LONG n) {
    ULONG c = 0xFFFFFFFFUL;
    LONG i;
    put_long(z->o, (ULONG)n);
    put(z->o, name, 4);
    if (n) put(z->o, data, n);
    for (i = 0; i < 4; i++) c = z->crc[(c ^ (UBYTE)name[i]) & 255] ^ (c >> 8);
    for (i = 0; i < n; i++) c = z->crc[(c ^ data[i]) & 255] ^ (c >> 8);
    put_long(z->o, ~c);
}

static void zip_byte(Zip *z, UBYTE v) {
    z->out[z->used++] = v;
    if (z->used == IDAT) { chunk(z, "IDAT", z->out, IDAT); z->used = 0; }
}

static void zip_bits(Zip *z, ULONG v, int n) {
    z->bits |= v << z->nbits;
    z->nbits += n;
    while (z->nbits >= 8) {
        zip_byte(z, (UBYTE)z->bits);
        z->bits >>= 8;
        z->nbits -= 8;
    }
}

/* The codes go out from their highest bit. */
static void zip_code(Zip *z, ULONG v, int n) {
    ULONG w = 0;
    int i;
    for (i = 0; i < n; i++) { w = (w << 1) | (v & 1); v >>= 1; }
    zip_bits(z, w, n);
}

static void zip_symbol(Zip *z, ULONG l) {
    if (l < 144) zip_code(z, 0x30 + l, 8);
    else if (l < 256) zip_code(z, 0x190 + l - 144, 9);
    else if (l < 280) zip_code(z, l - 256, 7);
    else zip_code(z, 0xC0 + l - 280, 8);
}

/* A length (less 3) or a distance (less 1): codes in steps, with some bits after them. */
static void zip_match(Zip *z, ULONG len, ULONG far) {
    ULONG v = len - 3, extra = 0;
    if (len == 258) zip_symbol(z, 285);
    else {
        if (v >= 8) for (extra = 1; (v >> extra) >= 8; extra++) { }
        zip_symbol(z, 257 + extra * 4 + (v >> extra));
        if (extra) zip_bits(z, v & ((1UL << extra) - 1), (int)extra);
    }
    v = far - 1;
    extra = 0;
    if (v >= 4) for (extra = 1; (v >> extra) >= 4; extra++) { }
    zip_code(z, extra * 2 + (v >> extra), 5);
    if (extra) zip_bits(z, v & ((1UL << extra) - 1), (int)extra);
}

static LONG alike(const UBYTE *a, const UBYTE *b, LONG most) {
    LONG n = 0;
    while (n < most && a[n] == b[n]) n++;
    return n;
}

static void zip_run(Zip *z, BOOL all) {
    LONG end = all ? z->fill : z->fill - 258;
    while (z->pos < end) {
        UBYTE *s = z->win + z->pos;
        LONG most = z->fill - z->pos, best = 0, far = 0, n;
        if (most > 258) most = 258;
        if (most >= 3) {
            ULONG h = ((((ULONG)s[0] << 8) ^ ((ULONG)s[1] << 4) ^ s[2]) & (HASHES - 1));
            LONG was = (LONG)z->head[h] - 1;
            z->head[h] = (ULONG)z->pos + 1;
            if (z->pos >= z->row && z->row <= FAR) { best = alike(s, s - z->row, most); far = z->row; }
            if (best < most && was >= 0 && z->pos - was <= FAR) {
                n = alike(s, z->win + was, most);
                if (n > best) { best = n; far = z->pos - was; }
            }
        }
        if (best >= 4 || (best == 3 && far < 4096)) {
            zip_match(z, (ULONG)best, (ULONG)far);
            z->pos += best;
        } else {
            zip_symbol(z, *s);
            z->pos++;
        }
    }
}

static void zip_add(Zip *z, const UBYTE *s, LONG n) {
    LONG i;
    for (i = 0; i < n; i++) {    /* 5552 bytes at most between two divisions */
        z->a += s[i];
        z->b += z->a;
        if ((i & 4095) == 4095 || i == n - 1) { z->a %= 65521UL; z->b %= 65521UL; }
    }
    while (n > 0) {
        LONG k = WIN_MAX - z->fill;
        if (k > n) k = n;
        memcpy(z->win + z->fill, s, k);
        z->fill += k;
        s += k;
        n -= k;
        if (z->fill == WIN_MAX) {
            LONG gone;
            zip_run(z, FALSE);
            gone = z->pos - FAR;
            CopyMem(z->win + gone, z->win, z->fill - gone);     /* 32768 kept: they may overlap */
            z->fill -= gone;
            z->pos -= gone;
            for (i = 0; i < HASHES; i++) z->head[i] = (LONG)z->head[i] > gone ? z->head[i] - gone : 0;
        }
    }
}

/* One row of a HAM screen as R G B. */
static void ham_row(const Picture *pic, const UBYTE *idx, UBYTE *rgb) {
    int low = (int)pic->depth - 2;
    UBYTE c[3];
    LONG x, i;
    for (i = 0; i < 3; i++) c[i] = (UBYTE)(pic->pal[i] >> 24);
    for (x = 0; x < pic->w; x++) {
        UBYTE v = idx[x] & ((1 << low) - 1), how = idx[x] >> low;
        if (!how) for (i = 0; i < 3; i++) c[i] = (UBYTE)(pic->pal[v * 3 + i] >> 24);
        else {
            v = (UBYTE)(v << (8 - low));
            c[how == 1 ? 2 : how == 2 ? 0 : 1] = (UBYTE)(v | (v >> low));
        }
        for (i = 0; i < 3; i++) *rgb++ = c[i];
    }
}

static BOOL save_png(McProc *p, const Picture *pic, const char *path) {
    static const UBYTE mark[8] = { 0x89, 'P', 'N', 'G', 13, 10, 26, 10 };
    BOOL ham = (BOOL)(!pic->colour && (pic->mode & HAM_KEY) && (pic->depth == 6 || pic->depth == 8));
    BOOL rgb = (BOOL)(pic->colour || ham);
    LONG bytes = rgb ? pic->w * 3 : pic->w, y, i;
    Zip *z = AllocVec(sizeof(Zip), MEMF_PUBLIC | MEMF_CLEAR);
    UBYTE *px = AllocVec((ULONG)(pic->w + 32) * 3 + 4, MEMF_PUBLIC | MEMF_CLEAR);
    UBYTE *idx = AllocVec((ULONG)pic->w + 32, MEMF_PUBLIC | MEMF_CLEAR);
    struct BitMap *line = NULL;
    struct RastPort rp, tmp;
    UBYTE head[768];
    Out o;

    memset(&o, 0, sizeof(o));
    o.buf = AllocVec(OUT_MAX, MEMF_PUBLIC);
    InitRastPort(&rp);
    rp.BitMap = pic->bm;
    if (!pic->colour) {
        tmp = rp;
        tmp.Layer = NULL;
        line = AllocBitMap((ULONG)pic->w + 32, 1, (ULONG)pic->depth, 0, NULL);
        tmp.BitMap = line;
    }
    if (z) {
        z->win = AllocVec(WIN_MAX, MEMF_PUBLIC);
        z->head = AllocVec(HASHES * sizeof(ULONG), MEMF_PUBLIC | MEMF_CLEAR);
        z->out = AllocVec(IDAT, MEMF_PUBLIC);
    }
    if (z && z->win && z->head && z->out && px && idx && o.buf && (pic->colour || line))
        o.fh = Open((CONST_STRPTR)path, MODE_NEWFILE);
    if (!o.fh) { o.bad = TRUE; goto out; }

    z->o = &o;
    z->a = 1;
    z->row = bytes + 1;
    for (i = 0; i < 256; i++) {
        ULONG c = (ULONG)i;
        int k;
        for (k = 0; k < 8; k++) c = (c & 1) ? 0xEDB88320UL ^ (c >> 1) : c >> 1;
        z->crc[i] = c;
    }
    put(&o, mark, 8);
    memset(head, 0, 13);
    head[2] = (UBYTE)(pic->w >> 8); head[3] = (UBYTE)pic->w;
    head[6] = (UBYTE)(pic->h >> 8); head[7] = (UBYTE)pic->h;
    head[8] = 8;
    head[9] = rgb ? 2 : 3;
    chunk(z, "IHDR", head, 13);
    if (!rgb) {
        LONG n = pic->colours;
        for (i = 0; i < n * 3; i++) head[i] = (UBYTE)(pic->pal[i] >> 24);
        if (n == 32 && pic->depth == 6) {         /* extra halfbrite */
            for (i = 0; i < 96; i++) head[96 + i] = head[i] >> 1;
            n = 64;
        }
        chunk(z, "PLTE", head, n * 3);
    }
    zip_byte(z, 0x78);
    zip_byte(z, 0x01);
    zip_bits(z, 3, 3);                            /* the last block, fixed codes */
    for (y = 0; y < pic->h && !o.bad && !p->quit; y++) {
        px[0] = 0;                                /* no filter */
        if (pic->colour) read_row(&rp, px + 1, pic->x, pic->y + y, pic->w);
        else {
            ReadPixelLine8(&rp, (ULONG)pic->x, (ULONG)(pic->y + y), (ULONG)pic->w, idx, &tmp);
            if (ham) ham_row(pic, idx, px + 1);
            else memcpy(px + 1, idx, pic->w);
        }
        zip_add(z, px, bytes + 1);
    }
    zip_run(z, TRUE);
    zip_symbol(z, 256);
    if (z->nbits) zip_bits(z, 0, 8 - z->nbits);
    zip_byte(z, (UBYTE)(z->b >> 8)); zip_byte(z, (UBYTE)z->b);
    zip_byte(z, (UBYTE)(z->a >> 8)); zip_byte(z, (UBYTE)z->a);
    if (z->used) chunk(z, "IDAT", z->out, z->used);
    chunk(z, "IEND", NULL, 0);
    flush(&o);
out:
    if (o.fh) {
        if (!Close(o.fh)) o.bad = TRUE;
        if (o.bad || p->quit) DeleteFile((CONST_STRPTR)path);
    }
    if (line) FreeBitMap(line);
    if (o.buf) FreeVec(o.buf);
    if (z) {
        if (z->win) FreeVec(z->win);
        if (z->head) FreeVec(z->head);
        if (z->out) FreeVec(z->out);
        FreeVec(z);
    }
    if (idx) FreeVec(idx);
    if (px) FreeVec(px);
    return (BOOL)(!o.bad && !p->quit);
}

static BOOL save(McProc *p, const Picture *pic, const char *path) {
    LONG row = ((pic->w + 15) >> 4) << 1, planes = pic->colour ? 24 : pic->depth, y, x, i, body, at;
    UBYTE *px = AllocVec((ULONG)(pic->w + 32) * 3, MEMF_PUBLIC | MEMF_CLEAR);
    UBYTE *bits = AllocVec((ULONG)row * 24, MEMF_PUBLIC | MEMF_CLEAR);
    struct RastPort rp, tmp;
    struct BitMap *line = NULL;
    Out o;
    UBYTE head[20];

    memset(&o, 0, sizeof(o));
    o.buf = AllocVec(OUT_MAX, MEMF_PUBLIC);
    InitRastPort(&rp);
    rp.BitMap = pic->bm;
    if (!pic->colour) {
        tmp = rp;
        tmp.Layer = NULL;
        line = AllocBitMap((ULONG)pic->w + 32, 1, (ULONG)pic->depth, 0, NULL);
        tmp.BitMap = line;
    }
    if (px && bits && o.buf && (pic->colour || line)) o.fh = Open((CONST_STRPTR)path, MODE_NEWFILE);
    if (!o.fh) { o.bad = TRUE; goto out; }

    put(&o, "FORM\0\0\0\0ILBMBMHD", 16);
    put_long(&o, 20);
    memset(head, 0, sizeof(head));
    head[0] = (UBYTE)(pic->w >> 8); head[1] = (UBYTE)pic->w;
    head[2] = (UBYTE)(pic->h >> 8); head[3] = (UBYTE)pic->h;
    head[8] = (UBYTE)planes;
    head[10] = 1;                                 /* ByteRun1 */
    head[14] = head[15] = 1;
    head[16] = (UBYTE)(pic->full_w >> 8); head[17] = (UBYTE)pic->full_w;
    head[18] = (UBYTE)(pic->full_h >> 8); head[19] = (UBYTE)pic->full_h;
    put(&o, head, 20);
    if (!pic->colour) {
        put(&o, "CMAP", 4);
        put_long(&o, (ULONG)pic->colours * 3);
        for (i = 0; i < pic->colours * 3; i++) {
            UBYTE v = (UBYTE)(pic->pal[i] >> 24);
            put(&o, &v, 1);
        }
        if (pic->colours & 1) put(&o, "\0", 1);
        put(&o, "CAMG", 4);
        put_long(&o, 4);
        put_long(&o, pic->mode);
    }
    put(&o, "BODY\0\0\0\0", 8);
    body = o.total;
    for (y = 0; y < pic->h && !o.bad && !p->quit; y++) {
        if (pic->colour) {
            read_row(&rp, px, pic->x, pic->y + y, pic->w);
            for (x = 0; x < pic->w; x += 8) {
                for (i = 0; i < 3; i++) turn(px + x * 3 + i, 3, bits + i * 8 * row + (x >> 3), row);
            }
        } else {
            ReadPixelLine8(&rp, (ULONG)pic->x, (ULONG)(pic->y + y), (ULONG)pic->w, px, &tmp);
            for (x = pic->w; x < pic->w + 16; x++) px[x] = 0;
            for (x = 0; x < pic->w; x += 8) turn(px + x, 1, bits + (x >> 3), row);
        }
        for (i = 0; i < planes; i++) put_row(&o, bits + i * row, row);
    }
    at = o.total - body;
    if (at & 1) put(&o, "\0", 1);
    flush(&o);
    if (Seek(o.fh, 4, OFFSET_BEGINNING) < 0) o.bad = TRUE;
    put_long(&o, (ULONG)(o.total - 8)); flush(&o); o.total -= 4;
    if (Seek(o.fh, body - 4, OFFSET_BEGINNING) < 0) o.bad = TRUE;
    put_long(&o, (ULONG)at); flush(&o);
out:
    if (o.fh) {
        if (!Close(o.fh)) o.bad = TRUE;
        if (o.bad || p->quit) DeleteFile((CONST_STRPTR)path);
    }
    if (line) FreeBitMap(line);
    if (o.buf) FreeVec(o.buf);
    if (bits) FreeVec(bits);
    if (px) FreeVec(px);
    return (BOOL)(!o.bad && !p->quit);
}

/* ---- the picture ---------------------------------------------------------- */

/* A window over all, that draws nothing itself: the frame is turned colours, twice the
 * same is none. */
static void frame(struct RastPort *rp, LONG x0, LONG y0, LONG x1, LONG y1) {
    LONG t;
    if (x0 > x1) { t = x0; x0 = x1; x1 = t; }
    if (y0 > y1) { t = y0; y0 = y1; y1 = t; }
    SetDrMd(rp, COMPLEMENT);
    if (x1 - x0 < 2 || y1 - y0 < 2) { RectFill(rp, x0, y0, x1, y1); return; }
    RectFill(rp, x0, y0, x1, y0);
    RectFill(rp, x0, y1, x1, y1);
    RectFill(rp, x0, y0 + 1, x0, y1 - 1);
    RectFill(rp, x1, y0 + 1, x1, y1 - 1);
}

static BOOL choose_part(McProc *p, struct Screen *scr, Picture *pic) {
    struct TagItem t[14];
    struct Window *w;
    LONG x0 = 0, y0 = 0, x1 = 0, y1 = 0;
    BOOL down = FALSE, shown = FALSE, ok = FALSE, end = FALSE;
    int k = 0;

    t[k].ti_Tag = WA_CustomScreen; t[k++].ti_Data = (ULONG)scr;
    t[k].ti_Tag = WA_Left;         t[k++].ti_Data = 0;
    t[k].ti_Tag = WA_Top;          t[k++].ti_Data = 0;
    t[k].ti_Tag = WA_Width;        t[k++].ti_Data = scr->Width;
    t[k].ti_Tag = WA_Height;       t[k++].ti_Data = scr->Height;
    t[k].ti_Tag = WA_Flags;        t[k++].ti_Data = WFLG_BORDERLESS | WFLG_ACTIVATE | WFLG_RMBTRAP | WFLG_REPORTMOUSE |
                                                    WFLG_SIMPLE_REFRESH | WFLG_NOCAREREFRESH;
    t[k].ti_Tag = WA_IDCMP;        t[k++].ti_Data = IDCMP_MOUSEBUTTONS | IDCMP_MOUSEMOVE | IDCMP_RAWKEY;
    t[k].ti_Tag = WA_BackFill;     t[k++].ti_Data = 1;      /* LAYERS_NOBACKFILL */
    t[k].ti_Tag = TAG_DONE;        t[k].ti_Data = 0;
    w = OpenWindowTagList(NULL, t);
    if (!w) return FALSE;
    while (!end && !p->quit) {
        struct IntuiMessage *im;
        Wait((1UL << w->UserPort->mp_SigBit) | SIGBREAKF_CTRL_C);
        while ((im = (struct IntuiMessage *)GetMsg(w->UserPort)) != NULL) {
            ULONG class = im->Class;
            UWORD code = im->Code;
            LONG mx = im->MouseX, my = im->MouseY;
            ReplyMsg(&im->ExecMessage);
            if (end) continue;
            if (mx < 0) mx = 0;
            if (my < 0) my = 0;
            if (mx > scr->Width - 1) mx = scr->Width - 1;
            if (my > scr->Height - 1) my = scr->Height - 1;
            if ((class == IDCMP_RAWKEY && code == 0x45) || (class == IDCMP_MOUSEBUTTONS && code == MENUDOWN)) {
                end = TRUE;
            } else if (class == IDCMP_MOUSEBUTTONS && code == SELECTDOWN) {
                down = TRUE;
                x0 = x1 = mx; y0 = y1 = my;
            } else if (class == IDCMP_MOUSEBUTTONS && code == SELECTUP && down) {
                if (shown) frame(w->RPort, x0, y0, x1, y1);
                shown = FALSE;
                x1 = mx; y1 = my;
                down = FALSE;
                if (x0 > x1) { LONG s = x0; x0 = x1; x1 = s; }
                if (y0 > y1) { LONG s = y0; y0 = y1; y1 = s; }
                if (x1 - x0 >= 3 && y1 - y0 >= 3) ok = end = TRUE;    /* less was only a click */
            } else if (class == IDCMP_MOUSEMOVE && down && (mx != x1 || my != y1)) {
                if (shown) frame(w->RPort, x0, y0, x1, y1);
                x1 = mx; y1 = my;
                frame(w->RPort, x0, y0, x1, y1);
                shown = TRUE;
            }
        }
    }
    if (shown) frame(w->RPort, x0, y0, x1, y1);
    CloseWindow(w);
    if (!ok) return FALSE;
    pic->x = x0; pic->y = y0; pic->w = x1 - x0 + 1; pic->h = y1 - y0 + 1;
    return TRUE;
}

/* A click on this icon has made the Dock active: then the one before, if it is still
 * there, or else the one in front. */
/* Not the Workbench's backdrop, not the Dock's own; its tooltips have no port at all. */
#define OTHER(w) (!((w)->Flags & WFLG_BACKDROP) && \
                  ((w)->UserPort ? (w)->UserPort->mp_SigTask != s->dock : !((w)->Flags & WFLG_BORDERLESS)))

static struct Window *pick_window(const Shot *s, struct Screen *scr) {
    struct Window *w = IntuitionBase->ActiveWindow, *k;
    struct Layer *l;
    if (w && w->WScreen == scr && OTHER(w)) return w;
    for (k = scr->FirstWindow; k; k = k->NextWindow) if (k == s->active && OTHER(k)) return k;
    for (l = scr->LayerInfo.top_layer; l; l = l->back) {
        w = (struct Window *)l->Window;
        if (w && w->WScreen == scr && OTHER(w)) return w;
    }
    return NULL;
}

/* -1: given up by the user, 0: it did not work. */
static int take(Shot *s, Picture *pic) {
    struct Screen *scr;
    struct Window *win;
    ULONG lock = LockIBase(0);
    LONG x0 = 0, y0 = 0, x1, y1;

    scr = IntuitionBase->FirstScreen;
    x1 = scr->Width; y1 = scr->Height;
    win = s->job == WINDOW ? pick_window(s, scr) : NULL;
    if (win) {
        x0 = win->LeftEdge; y0 = win->TopEdge;
        x1 = x0 + win->Width; y1 = y0 + win->Height;
        if (x0 < 0) x0 = 0;
        if (y0 < 0) y0 = 0;
        if (x1 > scr->Width) x1 = scr->Width;
        if (y1 > scr->Height) y1 = scr->Height;
    }
    UnlockIBase(lock);
    pic->full_w = scr->Width; pic->full_h = scr->Height;
    pic->colour = is_true_colour(scr->RastPort.BitMap);
    pic->depth = (LONG)GetBitMapAttr(scr->RastPort.BitMap, BMA_DEPTH);
    if (!pic->colour) {
        if (pic->depth > 8) return 0;
        pic->mode = GetVPModeID(&scr->ViewPort);
        pic->colours = 1L << pic->depth;
        if (pic->mode & HAM_KEY) pic->colours = 1L << (pic->depth - 2);
        else if ((pic->mode & EXTRA_HALFBRITE) && pic->depth == 6) pic->colours = 32;
        GetRGB32(scr->ViewPort.ColorMap, 0, (ULONG)pic->colours, pic->pal);
    }
    pic->x = x0; pic->y = y0; pic->w = x1 - x0; pic->h = y1 - y0;
    if (pic->w <= 0 || pic->h <= 0) return 0;

    /* a copy at once, so that nothing moves in it; the whole screen for a part, chosen after */
    pic->bm = AllocBitMap((ULONG)pic->w, (ULONG)pic->h, (ULONG)GetBitMapAttr(scr->RastPort.BitMap, BMA_DEPTH),
                          0, scr->RastPort.BitMap);
    if (pic->bm) {
        pic->copy = TRUE;
        BltBitMap(scr->RastPort.BitMap, x0, y0, pic->bm, 0, 0, pic->w, pic->h, 0xC0, 0xFF, NULL);
        WaitBlit();
        pic->x = pic->y = 0;
    } else pic->bm = scr->RastPort.BitMap;
    if (s->job == PART && !choose_part(&s->proc, scr, pic)) return -1;
    return 1;
}

/* ---- the process ---------------------------------------------------------- */

static void two(char *to, LONG n, ULONG size) {
    if (n < 10) mp_add(to, "0", size);
    mp_add_num(to, n, size);
}

/* "Shot-20261224-153012.iff"; the date from days since 1978. */
static void file_name(char *to, ULONG size, BOOL png) {
    struct ClockLike { LONG y, m, d; } c;
    static const UBYTE len[12] = { 31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31 };
    struct DateStamp ds;
    LONG days;
    DateStamp(&ds);
    days = ds.ds_Days;
    c.y = 1978; c.m = 0;
    for (;;) {
        LONG n = 365 + ((c.y % 4 == 0 && c.y % 100 != 0) || c.y % 400 == 0);
        if (days < n) break;
        days -= n; c.y++;
    }
    for (;;) {
        LONG n = len[c.m] + (c.m == 1 && ((c.y % 4 == 0 && c.y % 100 != 0) || c.y % 400 == 0));
        if (days < n) break;
        days -= n; c.m++;
    }
    c.d = days + 1;
    to[0] = '\0';
    mp_add(to, "Shot-", size);
    mp_add_num(to, c.y, size); two(to, c.m + 1, size); two(to, c.d, size);
    mp_add(to, "-", size);
    two(to, ds.ds_Minute / 60, size); two(to, ds.ds_Minute % 60, size);
    two(to, ds.ds_Tick / TICKS_PER_SECOND, size);
    mp_add(to, png ? ".png" : ".iff", size);
}

static BOOL drawer_there(const char *path) {
    BPTR l = Lock((CONST_STRPTR)path, ACCESS_READ);
    struct DiskObject *icon;
    if (l) { UnLock(l); return TRUE; }
    l = CreateDir((CONST_STRPTR)path);
    if (!l) return FALSE;
    UnLock(l);
    icon = GetDefDiskObject(WBDRAWER);
    if (icon) {
        PutDiskObject((CONST_STRPTR)path, icon);
        FreeDiskObject(icon);
    }
    return TRUE;
}

static void give_icon(const char *path) {
    struct DiskObject *icon = GetDefDiskObject(WBPROJECT);
    STRPTR old;
    if (!icon) return;
    old = icon->do_DefaultTool;
    icon->do_DefaultTool = (STRPTR)"SYS:Utilities/MultiView";
    PutDiskObject((CONST_STRPTR)path, icon);
    icon->do_DefaultTool = old;
    FreeDiskObject(icon);
}

static void ask_drawer(Shot *s) {
    struct FileRequester *fr;
    struct TagItem t[5];

    AslBase = OpenLibrary((CONST_STRPTR)"asl.library", 38);
    if (!AslBase) return;
    t[0].ti_Tag = ASLFR_TitleText;     t[0].ti_Data = (ULONG)PL("Szuflada na zrzuty ekranu", "Drawer for the pictures");
    t[1].ti_Tag = ASLFR_InitialDrawer; t[1].ti_Data = (ULONG)s->drawer;
    t[2].ti_Tag = ASLFR_DrawersOnly;   t[2].ti_Data = TRUE;
    t[3].ti_Tag = ASLFR_RejectIcons;   t[3].ti_Data = TRUE;
    t[4].ti_Tag = TAG_DONE;            t[4].ti_Data = 0;
    fr = AllocAslRequest(ASL_FileRequest, t);
    if (fr) {
        if (AslRequest(fr, NULL) && fr->fr_Drawer && fr->fr_Drawer[0] &&
            mp_len((const char *)fr->fr_Drawer) < DRAWER_MAX) {
            s->drawer[0] = '\0';
            mp_add(s->drawer, (const char *)fr->fr_Drawer, DRAWER_MAX);
            s->changed = TRUE;
        }
        FreeAslRequest(fr);
    }
    CloseLibrary(AslBase);
    AslBase = NULL;
}

static void run(McProc *p) {
    Shot *s = (Shot *)p->data;
    Picture *pic;
    char path[DRAWER_MAX + 44], name[40];
    LONG i;
    int ok = 0;

    if (s->job == ASK_DRAWER) { ask_drawer(s); return; }
    for (i = s->wait * 10; i > 0 && !p->quit; i--) {
        s->left = (WORD)((i + 9) / 10);
        Delay(5);
    }
    s->left = 0;
    Delay(20);                   /* the menu goes away, windows are drawn again */
    if (p->quit) return;
    pic = AllocVec(sizeof(*pic), MEMF_PUBLIC | MEMF_CLEAR);
    if (pic) {
        ok = take(s, pic);
        s->taken = TRUE;
        if (ok > 0) {
            file_name(name, sizeof(name), (BOOL)s->png);
            path[0] = '\0';
            mp_add(path, s->drawer, sizeof(path));
            ok = drawer_there(path) && AddPart((STRPTR)path, (CONST_STRPTR)name, sizeof(path)) &&
                 (s->png ? save_png(p, pic, path) : save(p, pic, path));
            if (ok) {
                give_icon(path);
                s->last[0] = '\0';
                mp_add(s->last, name, sizeof(s->last));
            }
        }
        if (pic->copy) FreeBitMap(pic->bm);
        FreeVec(pic);
    }
    if (!ok && !p->quit) {
        char text[DRAWER_MAX + 80];
        text[0] = '\0';
        mp_add(text, PL("Nie uda\263o si\352 zapisa\346 obrazka w szufladzie\n", "The picture could not be saved in the drawer\n"), sizeof(text));
        mp_add(text, s->drawer, sizeof(text));
        mp_ask(p, PL("Zrzut ekranu", "Screenshot"), text, "_OK", NULL);
    }
}

/* ---- the Dock's side ------------------------------------------------------ */

/* "<kind><wait><format><drawer>" */
static void keep(const Shot *s) {
    char v[DRAWER_MAX + 5];
    v[0] = (char)('0' + s->kind);
    v[1] = s->wait == 3 ? '3' : s->wait == 10 ? 'x' : '0';
    v[2] = s->png ? 'p' : 'i';
    v[3] = '\0';
    mp_add(v, s->drawer, sizeof(v));
    mp_save(VAR_NAME, v);
}

ULONG mcdock_create(void) {
    Shot *s = AllocVec(sizeof(Shot), MEMF_PUBLIC | MEMF_CLEAR);
    char v[DRAWER_MAX + 5];
    if (!s) return 0;
    mp_add(s->drawer, HOME, DRAWER_MAX);
    s->dock = FindTask(NULL);
    if (mp_load(VAR_NAME, v, sizeof(v)) && v[0] >= '0' && v[0] < '0' + KINDS && v[1] && v[2]) {
        s->kind = (UWORD)(v[0] - '0');
        s->wait = v[1] == '3' ? 3 : v[1] == 'x' ? 10 : 0;
        s->png = v[2] == 'p';
        if (v[3]) { s->drawer[0] = '\0'; mp_add(s->drawer, v + 3, DRAWER_MAX); }
    }
    return (ULONG)s;
}

void mcdock_dispose(ULONG inst) {
    Shot *s = (Shot *)inst;
    mp_stop(&s->proc);
    FreeVec(s);
}

static void shoot(Shot *s, UWORD job) {
    if (s->proc.alive) { mp_end(&s->proc); return; }     /* a second click gives it up */
    s->taken = FALSE;
    s->job = job;
    if (job < KINDS) s->left = (WORD)s->wait;
    mp_start(&s->proc, run, s);
}

ULONG mcdock_live(ULONG inst, struct McDockFrame *f) {
    Shot *s = (Shot *)inst;
    LONG now = s->proc.alive ? 1 + s->left + (s->taken ? 100 : 0) : 0;
    struct Window *w;
    Forbid();
    w = IntuitionBase->ActiveWindow;
    if (w && OTHER(w)) s->active = w;
    Permit();
    if (s->changed) { s->changed = FALSE; keep(s); }
    if (now == s->drawn) return s->proc.alive ? 100 : 500;
    s->drawn = now;
    return MCDOCK_LIVE_REDRAW | 100;
}

void mcdock_draw(ULONG inst, struct McDockCanvas *c) {
    Shot *s = (Shot *)inst;
    BOOL busy = (BOOL)(s->proc.alive && s->job < KINDS && (s->left || s->taken));   /* not in the picture itself */

    md_round_rect(c, 14, 62, 242, 226, 34, 0x50000000);
    md_round_rect(c, 84, 34, 172, 90, 18, 0xFF5E6877);
    md_round_rect(c, 14, 56, 242, 218, 34, 0xFF5E6877);
    md_round_rect(c, 18, 60, 238, 214, 30, 0xFF8C98AA);
    md_round_rect(c, 18, 92, 238, 182, 0, 0xFF4B5462);
    md_circle(c, 128, 136, 62, 0xFFD5DBE5);
    md_circle(c, 128, 136, 52, 0xFF23262E);
    if (busy && s->left) {
        char v[8];
        v[0] = '\0';
        mp_add_num(v, s->left, sizeof(v));
        md_text(c, 128, 136, 70, v, 0xFFFFFFFF);
    } else {
        md_circle(c, 128, 136, 38, busy ? 0xFFF0A030 : 0xFF2F6FB2);
        md_circle(c, 128, 136, 20, busy ? 0xFFFFE0A0 : 0xFF4C9BE8);
        md_circle(c, 112, 120, 10, 0xE0FFFFFF);
    }
    md_circle(c, 210, 76, 9, busy ? 0xFFE5534B : 0xFFF4F6F9);
}

ULONG mcdock_tick(ULONG inst) { return 0; }
ULONG mcdock_drop(ULONG inst, const struct McDockDrop *d) { return 0; }

ULONG mcdock_click(ULONG inst) {
    Shot *s = (Shot *)inst;
    shoot(s, s->kind);
    return MCDOCK_CLICK_REDRAW;
}

ULONG mcdock_open(ULONG inst, char *buf, ULONG size) {
    Shot *s = (Shot *)inst;
    if (!s->open) return 0;
    s->open = FALSE;
    drawer_there(s->drawer);
    buf[0] = '\0';
    mp_add(buf, s->drawer, size);
    return 1;
}

void mcdock_menu(ULONG inst, struct McDockMenu *m) {
    static const char *const en[ENTRIES] = { "The whole screen", "The active window", "A part chosen with the mouse",
        "After 3 seconds", "After 10 seconds", "Save as PNG", "Save to...", "Open the drawer" };
    static const char *const pl[ENTRIES] = { "Ca\263y ekran", "Aktywne okno", "Fragment zaznaczony mysz\261",
        "Po 3 sekundach", "Po 10 sekundach", "Zapisuj jako PNG", "Zapisuj do...", "Otw\363rz szuflad\352" };
    Shot *s = (Shot *)inst;
    int i;
    for (i = 0; i < ENTRIES; i++) mp_add(m->item[i].label, g_polish ? pl[i] : en[i], sizeof(m->item[i].label));
    m->item[E_WAIT3].check = m->item[E_WAIT10].check = m->item[E_PNG].check = TRUE;
    m->item[E_PNG].checked = (BOOL)(s->png != 0);
    m->item[E_WAIT3].checked = (BOOL)(s->wait == 3);
    m->item[E_WAIT10].checked = (BOOL)(s->wait == 10);
    m->count = ENTRIES;
}

void mcdock_pick(ULONG inst, ULONG entry) {
    Shot *s = (Shot *)inst;
    if (entry <= E_PART) {
        s->kind = (UWORD)entry;
        keep(s);
        shoot(s, s->kind);
    } else if (entry == E_WAIT3 || entry == E_WAIT10) {
        UWORD w = entry == E_WAIT3 ? 3 : 10;
        s->wait = s->wait == w ? 0 : w;
        keep(s);
    } else if (entry == E_PNG) {
        s->png = !s->png;
        keep(s);
    } else if (entry == E_DRAWER) shoot(s, ASK_DRAWER);
    else if (entry == E_OPEN) s->open = TRUE;
}

void mcdock_text(ULONG inst, char *buf, ULONG size) {
    static const char *const en[KINDS] = { "the whole screen", "the active window", "a part" };
    static const char *const pl[KINDS] = { "ca\263y ekran", "aktywne okno", "fragment" };
    Shot *s = (Shot *)inst;
    buf[0] = '\0';
    if (s->proc.alive && s->job < KINDS && (s->left || s->taken || s->job == PART)) {
        mp_add(buf, s->job == PART && !s->left ? PL("Zaznacz fragment mysz\261, Esc: rezygnacja", "Mark a part with the mouse, Esc: give up")
                                              : PL("Zrzut ekranu: kliknij, aby zrezygnowa\346", "Screenshot: click to give up"), size);
        return;
    }
    if (s->last[0]) { mp_add(buf, PL("Zapisany: ", "Saved: "), size); mp_add(buf, s->last, size); return; }
    mp_add(buf, PL("Zrzut ekranu: ", "Screenshot: "), size);
    mp_add(buf, g_polish ? pl[s->kind] : en[s->kind], size);
}
