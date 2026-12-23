/* Smoothed shapes for *.mcdock plugins: each pixel is sampled 4 x 4 times. */
#include "mcdock.h"

/* v / 255 for v up to 65789, without a division. */
static __inline__ ULONG div255(ULONG v) {
    v++;
    return (v + (v >> 8)) >> 8;
}

/* Inside this file a unit is 1/16 of the public one: 4096 across the icon. */
typedef struct Shape Shape;
struct Shape {
    BOOL (*hit)(const Shape *s, LONG x, LONG y);
    LONG x0, y0, x1, y1;   /* the shape's own points */
    LONG r;
    const char *text;
    LONG cell, len;
    BOOL solid;            /* no holes or dents: the corners tell about the inside */
};

static void paint(struct McDockCanvas *c, const Shape *s,
                  LONG bx0, LONG by0, LONG bx1, LONG by1, ULONG argb) {
    LONG size = c->size;
    ULONG alpha = argb >> 24;
    LONG px0 = bx0 * size / 4096, px1 = bx1 * size / 4096;
    LONG py0 = by0 * size / 4096, py1 = by1 * size / 4096;
    LONG px, py, i, j;
    LONG xs[4 * 64], ys[4];
    BOOL table = (BOOL)(size <= 64);

    if (px0 < 0) px0 = 0;
    if (py0 < 0) py0 = 0;
    if (px1 > size - 1) px1 = size - 1;
    if (py1 > size - 1) py1 = size - 1;
    if (table) {
        for (px = px0; px <= px1; px++) {
            for (i = 0; i < 4; i++) xs[px * 4 + i] = ((px * 8 + 2 * i + 1) * 512) / size;
        }
    }
    for (py = py0; py <= py1; py++) {
        for (j = 0; j < 4; j++) ys[j] = ((py * 8 + 2 * j + 1) * 512) / size;
        for (px = px0; px <= px1; px++) {
            ULONG n = 0, a, inv;
            UBYTE *d;
            LONG own[4];
            const LONG *x = own;

            if (table) x = xs + px * 4;
            else for (i = 0; i < 4; i++) own[i] = ((px * 8 + 2 * i + 1) * 512) / size;
            if (s->solid && s->hit(s, x[0], ys[0]) && s->hit(s, x[3], ys[0]) &&
                s->hit(s, x[0], ys[3]) && s->hit(s, x[3], ys[3])) {
                n = 16;
            } else {
                for (j = 0; j < 4; j++) {
                    for (i = 0; i < 4; i++) {
                        if (s->hit(s, x[i], ys[j])) n++;
                    }
                }
            }
            if (!n) continue;
            a = alpha * n / 16;
            inv = 255 - a;
            d = c->rgba + ((ULONG)py * size + px) * 4;
            d[0] = (UBYTE)div255(((argb >> 16) & 255) * a + d[0] * inv);
            d[1] = (UBYTE)div255(((argb >> 8) & 255) * a + d[1] * inv);
            d[2] = (UBYTE)div255((argb & 255) * a + d[2] * inv);
            d[3] = (UBYTE)(a + div255(d[3] * inv));
        }
    }
}

static LONG clamp(LONG v, LONG lo, LONG hi) {
    return v < lo ? lo : (v > hi ? hi : v);
}

static BOOL hit_round_rect(const Shape *s, LONG x, LONG y) {
    LONG dx = x - clamp(x, s->x0 + s->r, s->x1 - s->r);
    LONG dy = y - clamp(y, s->y0 + s->r, s->y1 - s->r);
    return (BOOL)(x >= s->x0 && x <= s->x1 && y >= s->y0 && y <= s->y1 &&
                  dx * dx + dy * dy <= s->r * s->r);
}

static BOOL hit_capsule(const Shape *s, LONG x, LONG y) {
    LONG dx = s->x1 - s->x0, dy = s->y1 - s->y0;
    LONG len2 = dx * dx + dy * dy;
    LONG t = 0, ex, ey;

    if (len2 < 1024) {      /* a circle */
        ex = x - s->x0;
        ey = y - s->y0;
        return (BOOL)(ex * ex + ey * ey <= s->r * s->r);
    }

    if (len2 >= 1024) {
        t = clamp(((x - s->x0) * dx + (y - s->y0) * dy) / (len2 >> 10), 0, 1024);
    }
    ex = x - (s->x0 + dx * t / 1024);
    ey = y - (s->y0 + dy * t / 1024);
    return (BOOL)(ex * ex + ey * ey <= s->r * s->r);
}

void md_round_rect(struct McDockCanvas *c, LONG x0, LONG y0, LONG x1, LONG y1,
                   LONG r, ULONG argb) {
    Shape s;
    s.hit = hit_round_rect;
    s.solid = TRUE;
    s.x0 = x0 * 16; s.y0 = y0 * 16; s.x1 = x1 * 16; s.y1 = y1 * 16;
    s.r = r * 16;
    paint(c, &s, s.x0, s.y0, s.x1, s.y1, argb);
}

void md_line(struct McDockCanvas *c, LONG x0, LONG y0, LONG x1, LONG y1,
             LONG width, ULONG argb) {
    Shape s;
    s.hit = hit_capsule;
    s.solid = TRUE;
    s.x0 = x0 * 16; s.y0 = y0 * 16; s.x1 = x1 * 16; s.y1 = y1 * 16;
    s.r = width * 8;
    paint(c, &s,
          (s.x0 < s.x1 ? s.x0 : s.x1) - s.r, (s.y0 < s.y1 ? s.y0 : s.y1) - s.r,
          (s.x0 > s.x1 ? s.x0 : s.x1) + s.r, (s.y0 > s.y1 ? s.y0 : s.y1) + s.r, argb);
}

void md_circle(struct McDockCanvas *c, LONG cx, LONG cy, LONG r, ULONG argb) {
    md_line(c, cx, cy, cx, cy, r * 2, argb);
}

/* 5 x 7 dots per character, one byte per row, bit 4 is the left dot. */
static const char g_chars[] = "0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZ:-.";
static const UBYTE g_font[39][7] = {
    {14,17,19,21,25,17,14}, {4,12,4,4,4,4,14}, {14,17,1,2,4,8,31}, {31,2,4,2,1,17,14},
    {2,6,10,18,31,2,2}, {31,16,30,1,1,17,14}, {6,8,16,30,17,17,14}, {31,1,2,4,8,8,8},
    {14,17,17,14,17,17,14}, {14,17,17,15,1,2,12},
    {14,17,17,31,17,17,17}, {30,17,17,30,17,17,30}, {14,17,16,16,16,17,14},
    {28,18,17,17,17,18,28}, {31,16,16,30,16,16,31}, {31,16,16,30,16,16,16},
    {14,17,16,23,17,17,15}, {17,17,17,31,17,17,17}, {14,4,4,4,4,4,14}, {7,2,2,2,2,18,12},
    {17,18,20,24,20,18,17}, {16,16,16,16,16,16,31}, {17,27,21,21,17,17,17},
    {17,17,25,21,19,17,17}, {14,17,17,17,17,17,14}, {30,17,17,30,16,16,16},
    {14,17,17,17,21,18,13}, {30,17,17,30,20,18,17}, {15,16,16,14,1,1,30},
    {31,4,4,4,4,4,4}, {17,17,17,17,17,17,14}, {17,17,17,17,17,10,4},
    {17,17,17,21,21,21,10}, {17,17,10,4,10,17,17}, {17,17,17,10,4,4,4},
    {31,1,2,4,8,16,31},
    {0,4,4,0,4,4,0}, {0,0,0,31,0,0,0}, {0,0,0,0,0,12,12}
};

static BOOL hit_text(const Shape *s, LONG x, LONG y) {
    LONG col, row, i, k;

    if (x < s->x0 || y < s->y0) return FALSE;
    col = (x - s->x0) / s->cell;
    row = (y - s->y0) / s->cell;
    if (row >= 7 || col >= s->len * 6 - 1 || col % 6 == 5) return FALSE;
    i = col / 6;
    for (k = 0; g_chars[k]; k++) {
        if (g_chars[k] == s->text[i]) {
            return (BOOL)((g_font[k][row] >> (4 - col % 6)) & 1);
        }
    }
    return FALSE;
}

void md_text(struct McDockCanvas *c, LONG cx, LONG cy, LONG height, const char *text,
             ULONG argb) {
    Shape s;
    LONG w;

    s.hit = hit_text;
    s.solid = FALSE;
    s.text = text;
    for (s.len = 0; text[s.len]; s.len++) { }
    if (!s.len) return;
    s.cell = height * 16 / 7;
    if (s.cell < 1) return;
    w = (s.len * 6 - 1) * s.cell;
    s.x0 = cx * 16 - w / 2;
    s.y0 = cy * 16 - 7 * s.cell / 2;
    paint(c, &s, s.x0, s.y0, s.x0 + w, s.y0 + 7 * s.cell, argb);
}
