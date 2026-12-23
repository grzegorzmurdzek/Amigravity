#include "gfx_scale.h"
#include "amiga_rt.h"
#include "perf.h"

#include <proto/exec.h>
#include <proto/graphics.h>
#include <exec/memory.h>
#include <graphics/rastport.h>
#include <graphics/scale.h>

extern struct ExecBase *SysBase;
extern struct GfxBase *GfxBase;

#define CYBRMATTR_DEPTH       0x80000007UL
#define CYBRMATTR_ISCYBERGFX  0x80000008UL
#define RECTFMT_RGB           0UL

static __inline__ ULONG cgx_GetCyberMapAttr(void *base, struct BitMap *bm, ULONG attr) {
    void *_t_base = base;
    struct BitMap *_t_bm = bm;
    ULONG _t_attr = attr;
    register ULONG _r_a0 __asm__("a0") = (ULONG)_t_bm;
    register ULONG _r_d0 __asm__("d0") = _t_attr;
    __asm__ __volatile__(
        "move.l %%a6,-(%%sp)\n\t"
        "move.l %2,%%a6\n\t"
        "jsr -96(%%a6)\n\t"
        "move.l (%%sp)+,%%a6"
        : "+r"(_r_a0), "+r"(_r_d0)
        : "r"(_t_base)
        : "d1", "a1", "cc", "memory");
    return _r_d0;
}

static __inline__ LONG cgx_ReadPixelArray(void *base, APTR destRect, UWORD destX, UWORD destY,
                                          UWORD destMod, struct RastPort *rp,
                                          UWORD srcX, UWORD srcY, UWORD sizeX, UWORD sizeY,
                                          UBYTE destFormat) {
    void *_t_base = base;
    register ULONG _r_a0 __asm__("a0") = (ULONG)destRect;
    register ULONG _r_d0 __asm__("d0") = (ULONG)destX;
    register ULONG _r_d1 __asm__("d1") = (ULONG)destY;
    register ULONG _r_d2 __asm__("d2") = (ULONG)destMod;
    register ULONG _r_a1 __asm__("a1") = (ULONG)rp;
    register ULONG _r_d3 __asm__("d3") = (ULONG)srcX;
    register ULONG _r_d4 __asm__("d4") = (ULONG)srcY;
    register ULONG _r_d5 __asm__("d5") = (ULONG)sizeX;
    register ULONG _r_d6 __asm__("d6") = (ULONG)sizeY;
    register ULONG _r_d7 __asm__("d7") = (ULONG)destFormat;
    __asm__ __volatile__(
        "move.l %%a6,-(%%sp)\n\t"
        "move.l %4,%%a6\n\t"
        "jsr -120(%%a6)\n\t"
        "move.l (%%sp)+,%%a6"
        : "+r"(_r_a0), "+r"(_r_d0), "+r"(_r_d1), "+r"(_r_a1)
        : "r"(_t_base), "r"(_r_d2), "r"(_r_d3), "r"(_r_d4), "r"(_r_d5), "r"(_r_d6), "r"(_r_d7)
        : "cc", "memory");
    return (LONG)_r_d0;
}

static __inline__ LONG cgx_WritePixelArray(void *base, APTR srcRect, UWORD srcX, UWORD srcY,
                                           UWORD srcMod, struct RastPort *rp,
                                           UWORD destX, UWORD destY, UWORD sizeX, UWORD sizeY,
                                           UBYTE srcFormat) {
    void *_t_base = base;
    register ULONG _r_a0 __asm__("a0") = (ULONG)srcRect;
    register ULONG _r_d0 __asm__("d0") = (ULONG)srcX;
    register ULONG _r_d1 __asm__("d1") = (ULONG)srcY;
    register ULONG _r_d2 __asm__("d2") = (ULONG)srcMod;
    register ULONG _r_a1 __asm__("a1") = (ULONG)rp;
    register ULONG _r_d3 __asm__("d3") = (ULONG)destX;
    register ULONG _r_d4 __asm__("d4") = (ULONG)destY;
    register ULONG _r_d5 __asm__("d5") = (ULONG)sizeX;
    register ULONG _r_d6 __asm__("d6") = (ULONG)sizeY;
    register ULONG _r_d7 __asm__("d7") = (ULONG)srcFormat;
    __asm__ __volatile__(
        "move.l %%a6,-(%%sp)\n\t"
        "move.l %4,%%a6\n\t"
        "jsr -126(%%a6)\n\t"
        "move.l (%%sp)+,%%a6"
        : "+r"(_r_a0), "+r"(_r_d0), "+r"(_r_d1), "+r"(_r_a1)
        : "r"(_t_base), "r"(_r_d2), "r"(_r_d3), "r"(_r_d4), "r"(_r_d5), "r"(_r_d6), "r"(_r_d7)
        : "cc", "memory");
    return (LONG)_r_d0;
}

BOOL gfx_quick_scale;

static BOOL scale_rtg_box_filter(struct BitMap *src_bm, UWORD src_w, UWORD src_h,
                                 struct BitMap *dst_bm, UWORD dst_w, UWORD dst_h) {
    struct RastPort src_rp, dst_rp;
    UWORD max_strip_rows;
    ULONG src_mod, dst_mod;
    UBYTE *src_strip = NULL;
    UBYTE *dst_buf = NULL;
    UWORD *sx0_tab = NULL;
    UWORD *sx1_tab = NULL;
    UWORD dx, dy;

    if (!CyberGfxBase) return FALSE;
    if (!cgx_GetCyberMapAttr(CyberGfxBase, src_bm, CYBRMATTR_ISCYBERGFX)) return FALSE;
    if (!cgx_GetCyberMapAttr(CyberGfxBase, dst_bm, CYBRMATTR_ISCYBERGFX)) return FALSE;
    if (cgx_GetCyberMapAttr(CyberGfxBase, src_bm, CYBRMATTR_DEPTH) <= 8) return FALSE;
    if (dst_w == 0 || dst_h == 0 || src_w == 0 || src_h == 0) return FALSE;

    max_strip_rows = (UWORD)((src_h + dst_h - 1) / dst_h + 2);
    src_mod = (ULONG)src_w * 3UL;
    dst_mod = (ULONG)dst_w * 3UL;

    src_strip = (UBYTE *)AllocVec(src_mod * (ULONG)max_strip_rows, MEMF_PUBLIC);
    dst_buf   = (UBYTE *)AllocVec(dst_mod * (ULONG)dst_h, MEMF_PUBLIC);
    sx0_tab   = (UWORD *)AllocVec((ULONG)dst_w * sizeof(UWORD), MEMF_PUBLIC);
    sx1_tab   = (UWORD *)AllocVec((ULONG)dst_w * sizeof(UWORD), MEMF_PUBLIC);

    if (!src_strip || !dst_buf || !sx0_tab || !sx1_tab) {
        if (src_strip) FreeVec(src_strip);
        if (dst_buf)   FreeVec(dst_buf);
        if (sx0_tab)   FreeVec(sx0_tab);
        if (sx1_tab)   FreeVec(sx1_tab);
        return FALSE;
    }

    for (dx = 0; dx < dst_w; dx++) {
        UWORD s0 = (UWORD)(((ULONG)dx * (ULONG)src_w) / (ULONG)dst_w);
        UWORD s1 = (UWORD)(((ULONG)(dx + 1) * (ULONG)src_w) / (ULONG)dst_w);
        if (s1 <= s0) s1 = (UWORD)(s0 + 1);
        if (s1 > src_w) s1 = src_w;
        if (gfx_quick_scale && s1 - s0 > 2) {
            s0 = (UWORD)((s0 + s1) / 2 - 1);
            s1 = (UWORD)(s0 + 2);
        }
        sx0_tab[dx] = s0;
        sx1_tab[dx] = s1;
    }

    InitRastPort(&src_rp);
    src_rp.BitMap = src_bm;
    InitRastPort(&dst_rp);
    dst_rp.BitMap = dst_bm;

    for (dy = 0; dy < dst_h; dy++) {
        UWORD sy0 = (UWORD)(((ULONG)dy * (ULONG)src_h) / (ULONG)dst_h);
        UWORD sy1 = (UWORD)(((ULONG)(dy + 1) * (ULONG)src_h) / (ULONG)dst_h);
        UWORD strip_h;
        UBYTE *drow = dst_buf + (ULONG)dy * dst_mod;

        if (sy1 <= sy0) sy1 = (UWORD)(sy0 + 1);
        if (sy1 > src_h) sy1 = src_h;
        if (gfx_quick_scale) {      /* one line and two pixels of it stand for all */
            sy0 = (UWORD)((sy0 + sy1) / 2);
            sy1 = (UWORD)(sy0 + 1);
        }
        strip_h = (UWORD)(sy1 - sy0);
        if (strip_h > max_strip_rows) strip_h = max_strip_rows;

        cgx_ReadPixelArray(CyberGfxBase, src_strip, 0, 0, (UWORD)src_mod,
                           &src_rp, 0, sy0, src_w, strip_h, RECTFMT_RGB);

        for (dx = 0; dx < dst_w; dx++) {
            UWORD x0 = sx0_tab[dx];
            UWORD x1 = sx1_tab[dx];
            UWORD w = (UWORD)(x1 - x0);
            ULONG cnt = (ULONG)strip_h * (ULONG)w;
            ULONG sum_r = 0, sum_g = 0, sum_b = 0;
            UWORD ry, rx;

            for (ry = 0; ry < strip_h; ry++) {
                const UBYTE *sp = src_strip + (ULONG)ry * src_mod + (ULONG)x0 * 3UL;
                for (rx = 0; rx < w; rx++) {
                    sum_r += sp[0];
                    sum_g += sp[1];
                    sum_b += sp[2];
                    sp += 3;
                }
            }
            drow[0] = (UBYTE)(sum_r / cnt);
            drow[1] = (UBYTE)(sum_g / cnt);
            drow[2] = (UBYTE)(sum_b / cnt);
            drow += 3;
        }
    }

    cgx_WritePixelArray(CyberGfxBase, dst_buf, 0, 0, (UWORD)dst_mod,
                        &dst_rp, 0, 0, dst_w, dst_h, RECTFMT_RGB);

    FreeVec(src_strip);
    FreeVec(dst_buf);
    FreeVec(sx0_tab);
    FreeVec(sx1_tab);
    return TRUE;
}

/* Leaves out columns and lines instead of mixing them, all of it inside the card:
 * first the columns move together within the source, then the lines go over. */
static void shrink_on_card(struct BitMap *src_bm, UWORD src_w, UWORD src_h,
                           struct BitMap *dst_bm, UWORD dst_w, UWORD dst_h) {
    struct RastPort rp;
    UBYTE rgb[4];
    UWORD x, y;

    for (x = 0; x < dst_w; x++) {
        UWORD sx = (UWORD)(((ULONG)x * src_w + src_w / 2) / dst_w);
        if (sx != x) BltBitMap(src_bm, (WORD)sx, 0, src_bm, (WORD)x, 0, 1, (WORD)src_h, 0xC0, 0xFF, NULL);
    }
    for (y = 0; y < dst_h; y++) {
        UWORD sy = (UWORD)(((ULONG)y * src_h + src_h / 2) / dst_h);
        BltBitMap(src_bm, 0, (WORD)sy, dst_bm, 0, (WORD)y, (WORD)dst_w, 1, 0xC0, 0xFF, NULL);
    }
    WaitBlit();
    /* a pixel read back: only now is the card certain to be done */
    InitRastPort(&rp);
    rp.BitMap = dst_bm;
    cgx_ReadPixelArray(CyberGfxBase, rgb, 0, 0, 4, &rp, (UWORD)(dst_w - 1), (UWORD)(dst_h - 1), 1, 1, RECTFMT_RGB);
}

#define TRIALS 3    /* pictures made both ways before one of them is chosen */

void gfx_shrink_scratch(struct BitMap *src_bm, UWORD src_w, UWORD src_h,
                        struct BitMap *dst_bm, UWORD dst_w, UWORD dst_h) {
    static UWORD trials;
    static ULONG read_ms, card_ms;
    static BOOL card;
    ULONG t0;

    if ((!gfx_quick_scale && !(card && trials == TRIALS)) || !src_bm || !dst_bm || dst_w == 0 || dst_h == 0 ||
        dst_w > src_w || dst_h > src_h || (dst_w == src_w && dst_h == src_h) ||
        !gfx_is_rtg_truecolor(src_bm) || !gfx_is_rtg_truecolor(dst_bm)) {
        gfx_scale_bitmap(src_bm, src_w, src_h, dst_bm, dst_w, dst_h);
        return;
    }
    if (trials < TRIALS) {
        t0 = perf_now();
        gfx_scale_bitmap(src_bm, src_w, src_h, dst_bm, dst_w, dst_h);
        read_ms += perf_ms(t0);
        t0 = perf_now();
        shrink_on_card(src_bm, src_w, src_h, dst_bm, dst_w, dst_h);
        card_ms += perf_ms(t0);
        /* only for a clear gain: the picture is coarser */
        card = (BOOL)(card_ms * 2 < read_ms);
        trials++;
        /* as slow as this there is nothing left to find out */
        if (card && read_ms >= 100) trials = TRIALS;
    } else if (card) {
        shrink_on_card(src_bm, src_w, src_h, dst_bm, dst_w, dst_h);
    } else {
        gfx_scale_bitmap(src_bm, src_w, src_h, dst_bm, dst_w, dst_h);
    }
}

BOOL gfx_is_rtg_truecolor(struct BitMap *bm) {
    if (!CyberGfxBase || !bm) return FALSE;
    if (!cgx_GetCyberMapAttr(CyberGfxBase, bm, CYBRMATTR_ISCYBERGFX)) return FALSE;
    return (cgx_GetCyberMapAttr(CyberGfxBase, bm, CYBRMATTR_DEPTH) > 8);
}

LONG gfx_read_rgb(APTR dst_rgb, UWORD dst_mod, struct RastPort *rp,
                  UWORD sx, UWORD sy, UWORD w, UWORD h) {
    if (!CyberGfxBase || !dst_rgb || !rp || w == 0 || h == 0) return 0;
    return cgx_ReadPixelArray(CyberGfxBase, dst_rgb, 0, 0, dst_mod, rp, sx, sy, w, h, RECTFMT_RGB);
}

LONG gfx_write_rgb(APTR src_rgb, UWORD src_mod, struct RastPort *rp,
                   UWORD dx, UWORD dy, UWORD w, UWORD h) {
    if (!CyberGfxBase || !src_rgb || !rp || w == 0 || h == 0) return 0;
    return cgx_WritePixelArray(CyberGfxBase, src_rgb, 0, 0, src_mod, rp, dx, dy, w, h, RECTFMT_RGB);
}

BOOL gfx_fill_rgb_bitmap(struct BitMap *bm, UWORD w, UWORD h,
                         UBYTE r, UBYTE g, UBYTE b) {
    UBYTE *row;
    UWORD x, y;
    ULONG mod;
    struct RastPort rp;

    if (!gfx_is_rtg_truecolor(bm) || w == 0 || h == 0) return FALSE;
    mod = (ULONG)w * 3UL;
    row = (UBYTE *)AllocVec(mod, MEMF_PUBLIC);
    if (!row) return FALSE;

    for (x = 0; x < w; x++) {
        row[x * 3 + 0] = r;
        row[x * 3 + 1] = g;
        row[x * 3 + 2] = b;
    }

    InitRastPort(&rp);
    rp.BitMap = bm;
    for (y = 0; y < h; y++) {
        cgx_WritePixelArray(CyberGfxBase, row, 0, 0, (UWORD)mod, &rp, 0, y, w, 1, RECTFMT_RGB);
    }
    WaitBlit();
    FreeVec(row);
    return TRUE;
}

BOOL gfx_build_rgba_from_bw(struct BitMap *bm_black, struct BitMap *bm_white,
                            UWORD src_w, UWORD src_h,
                            UBYTE *dst_rgba, UWORD dst_w, UWORD dst_h) {
    struct RastPort brp, wrp;
    ULONG src_mod;
    UBYTE *b_buf = NULL;
    UBYTE *w_buf = NULL;
    UWORD fit_w, fit_h, off_x, off_y;
    UWORD dx, dy;

    if (!gfx_is_rtg_truecolor(bm_black) || !gfx_is_rtg_truecolor(bm_white)) return FALSE;
    if (!dst_rgba || src_w == 0 || src_h == 0 || dst_w == 0 || dst_h == 0) return FALSE;

    memset(dst_rgba, 0, (ULONG)dst_w * (ULONG)dst_h * 4UL);

    src_mod = (ULONG)src_w * 3UL;
    b_buf = (UBYTE *)AllocVec(src_mod * (ULONG)src_h, MEMF_PUBLIC);
    w_buf = (UBYTE *)AllocVec(src_mod * (ULONG)src_h, MEMF_PUBLIC);
    if (!b_buf || !w_buf) {
        if (b_buf) FreeVec(b_buf);
        if (w_buf) FreeVec(w_buf);
        return FALSE;
    }

    InitRastPort(&brp); brp.BitMap = bm_black;
    InitRastPort(&wrp); wrp.BitMap = bm_white;
    cgx_ReadPixelArray(CyberGfxBase, b_buf, 0, 0, (UWORD)src_mod, &brp, 0, 0, src_w, src_h, RECTFMT_RGB);
    cgx_ReadPixelArray(CyberGfxBase, w_buf, 0, 0, (UWORD)src_mod, &wrp, 0, 0, src_w, src_h, RECTFMT_RGB);

    if (src_w >= src_h) {
        fit_w = dst_w;
        fit_h = (UWORD)(((ULONG)dst_w * (ULONG)src_h) / (ULONG)src_w);
    } else {
        fit_h = dst_h;
        fit_w = (UWORD)(((ULONG)dst_h * (ULONG)src_w) / (ULONG)src_h);
    }
    if (fit_w < 1) fit_w = 1;
    if (fit_h < 1) fit_h = 1;
    if (fit_w > dst_w) fit_w = dst_w;
    if (fit_h > dst_h) fit_h = dst_h;
    off_x = (UWORD)((dst_w - fit_w) / 2);
    off_y = (UWORD)((dst_h - fit_h) / 2);

    for (dy = 0; dy < fit_h; dy++) {
        UWORD sy0 = (UWORD)(((ULONG)dy * (ULONG)src_h) / (ULONG)fit_h);
        UWORD sy1 = (UWORD)(((ULONG)(dy + 1) * (ULONG)src_h) / (ULONG)fit_h);
        if (sy1 <= sy0) sy1 = (UWORD)(sy0 + 1);
        if (sy1 > src_h) sy1 = src_h;

        for (dx = 0; dx < fit_w; dx++) {
            UWORD sx0 = (UWORD)(((ULONG)dx * (ULONG)src_w) / (ULONG)fit_w);
            UWORD sx1 = (UWORD)(((ULONG)(dx + 1) * (ULONG)src_w) / (ULONG)fit_w);
            ULONG sum_r = 0, sum_g = 0, sum_b = 0, sum_a = 0;
            ULONG cnt;
            UWORD ry, rx;
            UBYTE *outp;
            ULONG pr, pg, pb, a;

            if (sx1 <= sx0) sx1 = (UWORD)(sx0 + 1);
            if (sx1 > src_w) sx1 = src_w;
            cnt = (ULONG)(sy1 - sy0) * (ULONG)(sx1 - sx0);

            for (ry = sy0; ry < sy1; ry++) {
                ULONG row_off = (ULONG)ry * src_mod + (ULONG)sx0 * 3UL;
                const UBYTE *bp = b_buf + row_off;
                const UBYTE *wp = w_buf + row_off;
                for (rx = sx0; rx < sx1; rx++) {
                    LONG dr = (LONG)wp[0] - (LONG)bp[0];
                    LONG dg = (LONG)wp[1] - (LONG)bp[1];
                    LONG db = (LONG)wp[2] - (LONG)bp[2];
                    LONG diff = (dr + dg + db) / 3;
                    LONG pa;
                    if (diff < 0) diff = 0;
                    if (diff > 255) diff = 255;
                    pa = 255 - diff;
                    sum_a += (ULONG)pa;
                    sum_r += (ULONG)bp[0];
                    sum_g += (ULONG)bp[1];
                    sum_b += (ULONG)bp[2];
                    bp += 3;
                    wp += 3;
                }
            }

            a  = sum_a / cnt;
            pr = sum_r / cnt;
            pg = sum_g / cnt;
            pb = sum_b / cnt;
            if (a < 8) {
                a = 0; pr = 0; pg = 0; pb = 0;
            } else if (a > 247) {
                a = 255;
            }
            if (pr > a) pr = a;
            if (pg > a) pg = a;
            if (pb > a) pb = a;

            outp = dst_rgba + ((ULONG)(off_y + dy) * (ULONG)dst_w + (ULONG)(off_x + dx)) * 4UL;
            outp[0] = (UBYTE)pr;
            outp[1] = (UBYTE)pg;
            outp[2] = (UBYTE)pb;
            outp[3] = (UBYTE)a;
        }
    }

    FreeVec(b_buf);
    FreeVec(w_buf);
    return TRUE;
}

/* One line of one bitplane: every pixel of the result is one of the source. */
static void planar_line(const ULONG *src, ULONG *dst, const UWORD *at, const UBYTE *bit, UWORD dst_w) {
    const UBYTE *s = (const UBYTE *)src;
    UWORD left = dst_w;

    while (left) {
        UWORD n = (left > 32) ? 32 : left, k;
        ULONG v = 0;
        for (k = n; k; k--) {
            v += v;
            if (s[*at++] & *bit++) v++;
        }
        *dst++ = v << (32 - n);
        left = (UWORD)(left - n);
    }
}

#define PLANAR_MAX_LONGS 128

/* words of 16 pixels; the lines of a bitplane need not end at a longword */
static void copy_words(ULONG *to, const ULONG *from, UWORD words) {
    UWORD k;
    for (k = words >> 1; k; k--) *to++ = *from++;
    if (words & 1) *(UWORD *)to = *(const UWORD *)from;
}

static ULONG plane_bytes(const struct BitMap *bm, ULONG flags) {
    return (flags & BMF_INTERLEAVED) ? (ULONG)bm->BytesPerRow / bm->Depth : bm->BytesPerRow;
}

/* Smaller, for the Amiga's own bitplanes: BitMapScale() needs up to a second there. */
static BOOL scale_planar(struct BitMap *src_bm, UWORD src_w, UWORD src_h,
                         struct BitMap *dst_bm, UWORD dst_w, UWORD dst_h) {
    ULONG line[PLANAR_MAX_LONGS], res[PLANAR_MAX_LONGS];
    ULONG src_fl = GetBitMapAttr(src_bm, BMA_FLAGS), dst_fl = GetBitMapAttr(dst_bm, BMA_FLAGS);
    UWORD words = (UWORD)(((ULONG)src_w + 15) / 16), dst_words = (UWORD)(((ULONG)dst_w + 15) / 16);
    UWORD longs = (UWORD)((words + 1) / 2);
    UWORD *at;
    UBYTE *bit;
    UWORD x, y;
    int p;

    if (!(src_fl & BMF_STANDARD) || !(dst_fl & BMF_STANDARD)) return FALSE;
    if (src_bm->Depth != dst_bm->Depth || src_bm->Depth > 8 || longs > PLANAR_MAX_LONGS ||
        dst_w > src_w || src_h > src_bm->Rows || dst_h > dst_bm->Rows ||
        (ULONG)words * 2 > plane_bytes(src_bm, src_fl) ||
        (ULONG)dst_words * 2 > plane_bytes(dst_bm, dst_fl)) return FALSE;
    at = (UWORD *)AllocVec((ULONG)dst_w * 3, MEMF_PUBLIC);
    if (!at) return FALSE;
    bit = (UBYTE *)(at + dst_w);
    for (x = 0; x < dst_w; x++) {
        ULONG sx = ((ULONG)x * src_w + src_w / 2) / dst_w;
        at[x] = (UWORD)(sx >> 3);
        bit[x] = (UBYTE)(0x80 >> (sx & 7));
    }
    WaitBlit();
    for (y = 0; y < dst_h; y++) {
        ULONG sy = ((ULONG)y * src_h + src_h / 2) / dst_h;
        for (p = 0; p < src_bm->Depth; p++) {
            const ULONG *s = (const ULONG *)(src_bm->Planes[p] + sy * src_bm->BytesPerRow);
            ULONG *d = (ULONG *)(dst_bm->Planes[p] + (ULONG)y * dst_bm->BytesPerRow);
            ULONG first, other = 0;
            UWORD k;
            /* chip memory is slow: read it once */
            copy_words(line, s, words);
            first = line[0];
            if (words & 1) line[words >> 1] = (line[words >> 1] & 0xFFFF0000UL) | (first & 0xFFFFUL);
            for (k = 1; k < longs; k++) other |= line[k] ^ first;
            if (!other && words > 1 && (first == 0 || first == 0xFFFFFFFFUL)) {
                for (k = 0; k < (UWORD)((dst_words + 1) / 2); k++) res[k] = first;
            } else {
                planar_line(line, res, at, bit, dst_w);
            }
            copy_words(d, res, dst_words);
        }
    }
    FreeVec(at);
    return TRUE;
}

void gfx_scale_bitmap(struct BitMap *src_bm, UWORD src_w, UWORD src_h,
                      struct BitMap *dst_bm, UWORD dst_w, UWORD dst_h) {
    if (!src_bm || !dst_bm || src_w == 0 || src_h == 0 || dst_w == 0 || dst_h == 0) return;

    if (src_w == dst_w && src_h == dst_h) {
        BltBitMap(src_bm, 0, 0, dst_bm, 0, 0, dst_w, dst_h, 0xC0, 0xFF, NULL);
        WaitBlit();
        return;
    }

    if (dst_w <= src_w && dst_h <= src_h &&
        (scale_rtg_box_filter(src_bm, src_w, src_h, dst_bm, dst_w, dst_h) ||
         scale_planar(src_bm, src_w, src_h, dst_bm, dst_w, dst_h))) {
        return;
    }

    {
        struct BitScaleArgs bsa;
        memset(&bsa, 0, sizeof(bsa));
        bsa.bsa_SrcX = 0;
        bsa.bsa_SrcY = 0;
        bsa.bsa_SrcWidth = src_w;
        bsa.bsa_SrcHeight = src_h;
        bsa.bsa_XSrcFactor = src_w;
        bsa.bsa_YSrcFactor = src_h;
        bsa.bsa_DestX = 0;
        bsa.bsa_DestY = 0;
        bsa.bsa_XDestFactor = dst_w;
        bsa.bsa_YDestFactor = dst_h;
        bsa.bsa_SrcBitMap = src_bm;
        bsa.bsa_DestBitMap = dst_bm;
        bsa.bsa_Flags = 0;
        BitMapScale(&bsa);
        WaitBlit();
    }
}
