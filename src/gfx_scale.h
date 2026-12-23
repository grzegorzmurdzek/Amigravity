#ifndef MC_GFX_SCALE_H
#define MC_GFX_SCALE_H

#include <exec/types.h>
#include <graphics/gfx.h>
#include <graphics/rastport.h>

extern struct Library *CyberGfxBase;

/* High-quality area-averaging scale on RTG (CyberGraphX/Picasso96 >8-bit),
 * falling back to graphics.library BitMapScale on planar/8-bit bitmaps. */
void gfx_scale_bitmap(struct BitMap *src_bm, UWORD src_w, UWORD src_h,
                      struct BitMap *dst_bm, UWORD dst_w, UWORD dst_h);

/* The same, for a source nobody needs afterwards: where reading the memory of the
 * graphics card turns out to be slow, the card makes the picture by itself. */
void gfx_shrink_scratch(struct BitMap *src_bm, UWORD src_w, UWORD src_h,
                        struct BitMap *dst_bm, UWORD dst_w, UWORD dst_h);

BOOL gfx_is_rtg_truecolor(struct BitMap *bm);

LONG gfx_read_rgb(APTR dst_rgb, UWORD dst_mod, struct RastPort *rp,
                  UWORD sx, UWORD sy, UWORD w, UWORD h);

LONG gfx_write_rgb(APTR src_rgb, UWORD src_mod, struct RastPort *rp,
                   UWORD dx, UWORD dy, UWORD w, UWORD h);

BOOL gfx_fill_rgb_bitmap(struct BitMap *bm, UWORD w, UWORD h,
                         UBYTE r, UBYTE g, UBYTE b);

/* Builds premultiplied RGBA (4 bytes/px: preR, preG, preB, A) of size dst_w x dst_h
 * with aspect-ratio centering from two renderings of the same icon onto pure black
 * (0,0,0) and pure white (255,255,255) bitmaps. */
BOOL gfx_build_rgba_from_bw(struct BitMap *bm_black, struct BitMap *bm_white,
                            UWORD src_w, UWORD src_h,
                            UBYTE *dst_rgba, UWORD dst_w, UWORD dst_h);

/* TRUE: pictures are made smaller from a part of their pixels, much faster. */
extern BOOL gfx_quick_scale;

#endif
