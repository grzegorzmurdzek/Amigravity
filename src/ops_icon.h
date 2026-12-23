#ifndef MC_OPS_ICON_H
#define MC_OPS_ICON_H

/* The Ops picture, drawn the same by the Dock and by Ops.mcdock. */

#include <exec/types.h>
#include "ops_icon_data.h"

/* Fills size x size premultiplied R G B A, each pixel averaged from 4 x 4 samples. */
static void ops_icon_render(UBYTE *out, UWORD size, int selected) {
    const UBYTE *src = ops_icon_rgba[selected ? 1 : 0];
    UWORD x, y, i, j;
    UWORD at[4 * 128];      /* where in a line each sample is */

    if (size > 128) return;
    for (x = 0; x < size * 4; x++) {
        at[x] = (UWORD)((((ULONG)x * OPS_ICON_SZ + OPS_ICON_SZ / 2) / ((ULONG)size * 4)) * 4);
    }
    for (y = 0; y < size; y++) {
        const UBYTE *line[4];
        for (j = 0; j < 4; j++) line[j] = src + (ULONG)at[y * 4 + j] * OPS_ICON_SZ;
        for (x = 0; x < size; x++) {
            const UWORD *sx = at + x * 4;
            ULONG r = 0, g = 0, b = 0, a = 0;
            for (j = 0; j < 4; j++) {
                for (i = 0; i < 4; i++) {
                    const UBYTE *p = line[j] + sx[i];
                    r += p[0];
                    g += p[1];
                    b += p[2];
                    a += p[3];
                }
            }
            *out++ = (UBYTE)(r >> 4);
            *out++ = (UBYTE)(g >> 4);
            *out++ = (UBYTE)(b >> 4);
            *out++ = (UBYTE)(a >> 4);
        }
    }
}

#endif
