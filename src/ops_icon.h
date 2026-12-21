#ifndef MC_OPS_ICON_H
#define MC_OPS_ICON_H

/* The Ops picture, drawn the same by the Dock and by Ops.mcdock. */

#include <exec/types.h>
#include "ops_icon_data.h"

/* Fills size x size premultiplied R G B A, each pixel averaged from 4 x 4 samples. */
static void ops_icon_render(UBYTE *out, UWORD size, int selected) {
    const UBYTE *src = ops_icon_rgba[selected ? 1 : 0];
    UWORD x, y, i, j;

    for (y = 0; y < size; y++) {
        for (x = 0; x < size; x++) {
            ULONG r = 0, g = 0, b = 0, a = 0;
            for (j = 0; j < 4; j++) {
                ULONG sy = (((ULONG)y * 4 + j) * OPS_ICON_SZ + OPS_ICON_SZ / 2) / ((ULONG)size * 4);
                for (i = 0; i < 4; i++) {
                    ULONG sx = (((ULONG)x * 4 + i) * OPS_ICON_SZ + OPS_ICON_SZ / 2) / ((ULONG)size * 4);
                    const UBYTE *p = src + (sy * OPS_ICON_SZ + sx) * 4;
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
