/* Loupe.mcdock: a magnifying glass that shows what is under the mouse, live, in the
 * icon itself. A click slides its cover on or off; covered, it sleeps. The menu of the
 * icon sets the scale. Needs API 2. */
#include "mcdock.h"

#include <dos/dos.h>
#include <dos/var.h>
#include <exec/memory.h>
#include <proto/dos.h>
#include <proto/exec.h>

/* v / 255 for v up to 65789, without a division. */
static __inline__ ULONG div255(ULONG v) {
    v++;
    return (v + (v >> 8)) >> 8;
}

struct DosLibrary *DOSBase;

const char mcdock_name[] = "Loupe.mcdock";
const char mcdock_id[] = "Loupe.mcdock 1.0 (23.12.2026)\r\n";

#define VAR_NAME  "Amigravity.loupe"
#define MAX_SRC   36            /* pixels of the screen across the glass, at most */
#define COVERED   256
#define STEP      43            /* of the cover, each picture */

/* The parts that do not change, for one size of the icon. */
typedef struct Parts {
    UWORD size;
    UBYTE *rim, *cover;         /* R G B A */
    UBYTE *mask;                /* how much of each pixel is glass */
} Parts;

typedef struct Loupe {
    BOOL closed;
    UWORD zoom;
    WORD cover;                 /* 0 off .. COVERED on */
    UWORD n;                    /* src is n * n pixels, the mouse in the middle */
    BOOL have;
    UBYTE src[MAX_SRC * MAX_SRC * 3], next[MAX_SRC * MAX_SRC * 3];
    Parts parts[2];             /* the Dock asks for its own size and a small one */
} Loupe;

static BOOL g_polish;

ULONG mcdock_lib_init(void) {
    DOSBase = (struct DosLibrary *)OpenLibrary((CONST_STRPTR)"dos.library", 39);
    g_polish = mcdock_polish();
    return DOSBase != NULL;
}

void mcdock_lib_exit(void) {
    if (DOSBase) CloseLibrary((struct Library *)DOSBase);
    DOSBase = NULL;
}

/* "<zoom><c|o>": the scale, covered or open. */
static void save(const Loupe *l) {
    char v[3];
    v[0] = (char)('0' + l->zoom);
    v[1] = l->closed ? 'c' : 'o';
    v[2] = '\0';
    SetVar((CONST_STRPTR)VAR_NAME, (CONST_STRPTR)v, 2, GVF_GLOBAL_ONLY | GVF_SAVE_VAR);
}

ULONG mcdock_create(void) {
    Loupe *l = AllocVec(sizeof(Loupe), MEMF_PUBLIC | MEMF_CLEAR);
    char v[8];

    if (!l) return 0;
    l->zoom = 4;
    if (GetVar((CONST_STRPTR)VAR_NAME, (STRPTR)v, sizeof(v), GVF_GLOBAL_ONLY) >= 2) {
        if (v[0] == '2' || v[0] == '8') l->zoom = (UWORD)(v[0] - '0');
        l->closed = (BOOL)(v[1] == 'c');
    }
    l->cover = l->closed ? COVERED : 0;
    return (ULONG)l;
}

static void free_parts(Parts *p) {
    if (p->rim) FreeVec(p->rim);
    p->rim = p->cover = p->mask = NULL;
    p->size = 0;
}

void mcdock_dispose(ULONG inst) {
    Loupe *l = (Loupe *)inst;
    free_parts(&l->parts[0]);
    free_parts(&l->parts[1]);
    FreeVec(l);
}

static Parts *parts_for(Loupe *l, UWORD size) {
    Parts *p;
    struct McDockCanvas c;
    ULONG px = (ULONG)size * size, i;
    UBYTE *tmp;

    if (l->parts[0].size == size) return &l->parts[0];
    if (l->parts[1].size == size) return &l->parts[1];
    /* the smaller size keeps the second place */
    p = (size <= 20) ? &l->parts[1] : &l->parts[0];
    free_parts(p);
    p->rim = AllocVec(px * 9, MEMF_PUBLIC | MEMF_CLEAR);
    if (!p->rim) return NULL;
    p->cover = p->rim + px * 4;
    p->mask = p->rim + px * 8;
    p->size = size;
    c.size = size;

    /* the glass alone, for its smooth edge; drawn where the cover goes later */
    tmp = c.rgba = p->cover;
    md_circle(&c, 128, 128, 104, 0xFFFFFFFF);
    for (i = 0; i < px; i++) p->mask[i] = tmp[i * 4 + 3];
    memset(tmp, 0, px * 4);

    c.rgba = p->rim;
    md_circle(&c, 128, 130, 125, 0x60000000);
    md_circle(&c, 128, 127, 124, 0xFF343A46);
    md_circle(&c, 128, 125, 119, 0xFFD5DBE5);
    md_circle(&c, 128, 129, 117, 0xFF98A2B2);
    md_circle(&c, 128, 128, 108, 0xFF23272F);

    c.rgba = p->cover;
    md_circle(&c, 128, 128, 114, 0xFF1E232C);
    md_circle(&c, 128, 126, 103, 0xFF465062);
    md_circle(&c, 128, 130, 99, 0xFF333B4A);
    md_circle(&c, 128, 128, 78, 0xFF5A667C);
    md_circle(&c, 128, 128, 73, 0xFF333B4A);
    /* a small magnifying glass stamped on it */
    md_line(&c, 140, 142, 162, 164, 15, 0xFFE8B64C);
    md_circle(&c, 118, 118, 33, 0xFFE8B64C);
    md_circle(&c, 118, 118, 21, 0xFF333B4A);
    return p;
}

void mcdock_draw(ULONG inst, struct McDockCanvas *c) {
    Loupe *l = (Loupe *)inst;
    Parts *p = parts_for(l, c->size);
    LONG s = c->size, x, y, dx, r2;
    LONG zoom = l->zoom, half = l->n / 2;
    LONG frame0, frame1;
    const UBYTE *mid = l->src + ((ULONG)half * l->n + half) * 3;
    UBYTE mark;

    if (!p) return;
    memcpy(c->rgba, p->rim, (ULONG)s * s * 4);
    /* how far the cover still is to the right */
    dx = (COVERED - l->cover) * (s + 2) / COVERED;
    r2 = (111 * s / 256) * (111 * s / 256);
    /* the pixel under the mouse is framed, in the colour that shows better */
    frame0 = s / 2 - zoom / 2 - 1;
    frame1 = frame0 + zoom + 1;
    mark = (UBYTE)((!l->have || mid[0] * 2 + mid[1] * 5 + mid[2] < 1024) ? 255 : 0);

    for (y = 0; y < s; y++) {
        const UBYTE *m = p->mask + y * s;
        UBYTE *d = c->rgba + y * s * 4;
        LONG sy = half + (y - frame0 - 1 + zoom * 64) / zoom - 64;
        for (x = 0; x < s; x++, d += 4) {
            const UBYTE *q;
            UBYTE plain[3];
            ULONG a = m[x], inv;
            LONG cx = x - dx, ox = cx - s / 2, oy = y - s / 2;

            if (!a) continue;
            if (l->cover == COVERED || (cx >= 0 && ox * ox + oy * oy <= r2)) {
                q = p->cover + (y * s + cx) * 4;
            } else if (!l->have) {
                plain[0] = 40; plain[1] = 48; plain[2] = (UBYTE)(60 + y * 60 / s);
                q = plain;
            } else if (zoom > 2 && x >= frame0 && x <= frame1 && y >= frame0 && y <= frame1 &&
                       (x == frame0 || x == frame1 || y == frame0 || y == frame1)) {
                plain[0] = plain[1] = plain[2] = mark;
                q = plain;
            } else {
                LONG sx = half + (x - frame0 - 1 + zoom * 64) / zoom - 64;
                if (sx < 0 || sy < 0 || sx >= l->n || sy >= l->n) continue;
                q = l->src + ((ULONG)sy * l->n + sx) * 3;
            }
            inv = 255 - a;
            d[0] = (UBYTE)div255(q[0] * a + d[0] * inv);
            d[1] = (UBYTE)div255(q[1] * a + d[1] * inv);
            d[2] = (UBYTE)div255(q[2] * a + d[2] * inv);
            d[3] = 255;
        }
    }
}

/* Reads n * n pixels around the mouse; what lies off the screen stays black. */
static BOOL look(Loupe *l, struct McDockFrame *f, UWORD n) {
    static UBYTE row[MAX_SRC * MAX_SRC * 3];
    LONG w, h, scr_w, scr_h, y;
    LONG x0 = f->mouse_x - n / 2, y0 = f->mouse_y - n / 2, sx, sy;

    /* struct Screen: Width and Height at offsets 12 and 14 */
    scr_w = ((WORD *)f->screen)[6];
    scr_h = ((WORD *)f->screen)[7];
    sx = x0 < 0 ? -x0 : 0;
    sy = y0 < 0 ? -y0 : 0;
    w = n - sx;
    h = n - sy;
    if (x0 + sx + w > scr_w) w = scr_w - x0 - sx;
    if (y0 + sy + h > scr_h) h = scr_h - y0 - sy;
    if (w <= 0 || h <= 0) return FALSE;
    if (!f->read_rgb(f->screen, row, x0 + sx, y0 + sy, w, h)) return FALSE;
    memset(l->next, 0, (ULONG)n * n * 3);
    for (y = 0; y < h; y++) memcpy(l->next + ((sy + y) * n + sx) * 3, row + y * w * 3, w * 3);
    return TRUE;
}

ULONG mcdock_live(ULONG inst, struct McDockFrame *f) {
    Loupe *l = (Loupe *)inst;
    WORD goal = l->closed ? COVERED : 0;
    ULONG redraw = 0, i, bytes;
    BOOL moving = FALSE;
    UWORD n;

    if (l->cover != goal) {
        WORD d = (WORD)(goal - l->cover);
        l->cover = (WORD)(l->cover + (d > STEP ? STEP : d < -STEP ? -STEP : d));
        redraw = MCDOCK_LIVE_REDRAW;
        moving = (BOOL)(l->cover != goal);
    }
    if (l->closed && !moving) return redraw;               /* asleep until a click */
    if (!f->screen || !f->in_front || !f->icon_size) return redraw | (moving ? 40 : 250);

    /* over the glass itself there is nothing to see but the glass */
    if (f->mouse_x >= f->icon_x && f->mouse_x < f->icon_x + (WORD)f->icon_size &&
        f->mouse_y >= f->icon_y && f->mouse_y < f->icon_y + (WORD)f->icon_size) {
        return redraw | (moving ? 40 : 100);
    }
    n = (UWORD)((f->icon_size / l->zoom + 3) | 1);
    if (n > MAX_SRC - 1) n = MAX_SRC - 1;
    if (look(l, f, n)) {
        bytes = (ULONG)n * n * 3;
        i = 0;
        if (l->have && l->n == n) while (i < bytes && l->src[i] == l->next[i]) i++;
        if (i < bytes) {
            memcpy(l->src, l->next, bytes);
            l->n = n;
            l->have = TRUE;
            redraw = MCDOCK_LIVE_REDRAW;
        }
    }
    return redraw | (moving ? 40 : 60);
}

ULONG mcdock_tick(ULONG inst) {
    return 0;
}

ULONG mcdock_click(ULONG inst) {
    Loupe *l = (Loupe *)inst;
    l->closed = !l->closed;
    save(l);
    return MCDOCK_CLICK_NONE;    /* mcdock_live() moves the cover */
}

static void put(char *to, const char *s, ULONG size) {
    while (size > 1 && *s) { *to++ = *s++; size--; }
    *to = '\0';
}

/* Polish letters are in ISO-8859-2, as in the Dock's own catalog. */
void mcdock_menu(ULONG inst, struct McDockMenu *m) {
    Loupe *l = (Loupe *)inst;
    int i;

    put(m->item[0].label, l->closed ? (g_polish ? "Zdejmij pokrowiec" : "Take the cover off")
                                    : (g_polish ? "Za\263\363\277 pokrowiec" : "Put the cover on"),
        sizeof(m->item[0].label));
    for (i = 1; i <= 3; i++) {
        put(m->item[i].label, g_polish ? "Powi\352kszenie 2x" : "Magnify 2x", sizeof(m->item[i].label));
        m->item[i].label[g_polish ? 13 : 8] = (char)('0' + (1 << i));
        m->item[i].check = TRUE;
        m->item[i].checked = (BOOL)(l->zoom == (1 << i));
    }
    m->count = 4;
}

void mcdock_pick(ULONG inst, ULONG entry) {
    Loupe *l = (Loupe *)inst;
    if (entry == 0) {
        l->closed = !l->closed;
    } else if (entry <= 3) {
        l->zoom = (UWORD)(1 << entry);
        l->have = FALSE;
        l->closed = FALSE;       /* to see the difference */
    }
    save(l);
}

void mcdock_text(ULONG inst, char *buf, ULONG size) {
    Loupe *l = (Loupe *)inst;
    if (size < 40) return;
    put(buf, l->closed ? (g_polish ? "Lupka: kliknij, aby zdj\261\346 pokrowiec" : "Loupe: click to take the cover off")
                       : (g_polish ? "Lupka 4x: kliknij, aby zas\263oni\346" : "Loupe 4x: click to cover it"), size);
    if (!l->closed) buf[6] = (char)('0' + l->zoom);
}
