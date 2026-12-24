/* Smooth writing for *.mcdock plugins: digits, some signs and letters (sdk/mcdock_type_data.h). */
#include "mcdock_type.h"
#include "mcdock_type_data.h"

static __inline__ ULONG div255(ULONG v) {
    v++;
    return (v + (v >> 8)) >> 8;
}

static int find(UBYTE ch) {
    int i;
    for (i = 0; i < (int)sizeof(mt_chars); i++) if (mt_chars[i] == ch) return i;
    return -1;
}

typedef char same_count[sizeof(mt_chars) == MT_COUNT ? 1 : -1];

UBYTE mt_char(int i) { return mt_chars[i]; }

LONG mt_text_width(const char *text, LONG height) { return mt_width_in(NULL, text, height); }

void mt_text(struct McDockCanvas *c, LONG cx, LONG cy, LONG height, const char *text, ULONG argb) {
    mt_text_in(NULL, c, cx, cy, height, text, argb);
}

#define WIDTH(f, g) ((f) ? (LONG)(f)->width[g] : (LONG)mt_width[g])

LONG mt_width_in(const MtFont *f, const char *text, LONG height) {
    LONG w = 0;
    int g;
    for (; *text; text++) if ((g = find((UBYTE)*text)) >= 0) w += WIDTH(f, g);
    return w * height / (f ? f->cap : MT_CAP);
}

/* One letter; everything in 1/256 of a pixel of the canvas, step: of a pixel of the letter. */
static void letter(const MtFont *f, struct McDockCanvas *c, int g, LONG x, LONG y, LONG step, ULONG argb) {
    LONG size = c->size, w = WIDTH(f, g), h = f ? f->height : MT_H, px, py, i, j;
    LONG px0 = x >> 8, px1 = (x + w * step) >> 8, py0 = y >> 8, py1 = (y + h * step) >> 8;
    const UBYTE *data = f ? f->data + f->off[g] : mt_data + mt_off[g];
    ULONG alpha = argb >> 24;
    LONG inc = 65536 / step;          /* pixels of the letter to one of the canvas, 1/256 */

    if (px0 < 0) px0 = 0;
    if (py0 < 0) py0 = 0;
    if (px1 > size - 1) px1 = size - 1;
    if (py1 > size - 1) py1 = size - 1;
    for (py = py0; py <= py1; py++) {
        LONG sy = ((py << 8) - y) * inc >> 8;
        for (px = px0; px <= px1; px++) {
            LONG sx = ((px << 8) - x) * inc >> 8;
            ULONG sum = 0, a, inv;
            UBYTE *d;
            for (j = 0; j < 4; j++) {
                LONG v = (sy + (inc * (2 * j + 1) >> 3)) >> 8;
                if (v < 0 || v >= h) continue;
                for (i = 0; i < 4; i++) {
                    LONG u = (sx + (inc * (2 * i + 1) >> 3)) >> 8, at;
                    if (u < 0 || u >= w) continue;
                    at = v * w + u;
                    sum += (at & 1) ? (ULONG)(data[at >> 1] & 15) : (ULONG)(data[at >> 1] >> 4);
                }
            }
            if (!sum) continue;
            a = alpha * sum / 240;
            inv = 255 - a;
            d = c->rgba + ((ULONG)py * size + px) * 4;
            d[0] = (UBYTE)div255(((argb >> 16) & 255) * a + d[0] * inv);
            d[1] = (UBYTE)div255(((argb >> 8) & 255) * a + d[1] * inv);
            d[2] = (UBYTE)div255((argb & 255) * a + d[2] * inv);
            d[3] = (UBYTE)(a + div255(d[3] * inv));
        }
    }
}

void mt_text_in(const MtFont *f, struct McDockCanvas *c, LONG cx, LONG cy, LONG height, const char *text, ULONG argb) {
    LONG step = height * c->size / (f ? f->cap : MT_CAP), w = 0, x, y;
    const char *s;
    int g;

    if (step < 16) return;
    for (s = text; *s; s++) if ((g = find((UBYTE)*s)) >= 0) w += WIDTH(f, g);
    x = cx * c->size - w * step / 2;
    /* the baseline on a whole pixel keeps the small sizes sharp */
    y = ((cy * c->size + height * c->size / 2 + 128) & ~255L) - (f ? f->base : MT_BASE) * step;
    for (s = text; *s; s++) {
        if ((g = find((UBYTE)*s)) < 0) continue;
        letter(f, c, g, x, y, step, argb);
        x += WIDTH(f, g) * step;
    }
}
