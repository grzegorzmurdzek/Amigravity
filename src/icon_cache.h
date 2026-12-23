#ifndef MC_ICON_CACHE_H
#define MC_ICON_CACHE_H

#include <exec/types.h>
#include <graphics/gfx.h>
#include <intuition/screens.h>
#include "win_mgr.h"

#define MC_ICON_LARGE_SZ 36
#define MC_ICON_SMALL_SZ 18

typedef struct McCachedIcon {
    struct BitMap *bm_large;
    struct BitMap *bm_small;
    struct BitMap *mask_large; /* 1-bit planar mask on non-RTG; NULL on RTG */
    struct BitMap *mask_small; /* 1-bit planar mask on non-RTG; NULL on RTG */
    UBYTE *rgba_large; /* NULL on non-RTG; else large_sz*large_sz*4 premul RGBA */
    UBYTE *rgba_small; /* NULL on non-RTG; else 18*18*4 premul RGBA */
    UWORD large_sz;
    BOOL has_icon;
    char resolved_path[160];
} McCachedIcon;

void icon_cache_init(void);
void icon_cache_shutdown(void);
void icon_cache_clear(void);
/* Another number once a picture was thrown away: its address may come back for another. */
ULONG icon_cache_age(void);

/* Which of the icon's two pictures the next lookups return. The second (selected)
 * one is used only by icons that really have it. */
void icon_cache_set_selected(BOOL selected);

/* The next lookups are for an icon the user chose: its path may name any picture
 * a datatype reads, not only an icon. */
void icon_cache_set_picture(BOOL allow);

/* A picture of any format with its alpha, one A R G B byte quadruple per pixel;
 * the caller frees it with FreeVec(). NULL if it cannot be read. */
UBYTE *icon_read_picture(const char *path, struct Screen *scr, UWORD *w, UWORD *h);
/* A premultiplied RGBA square over a pen, as a screen bitmap (RTG only). */
struct BitMap *icon_flatten_rgba(const UBYTE *rgba, UWORD sz, struct Screen *scr, ULONG bg_pen);

void icon_cache_get(const McWindowEntry *entry, struct Screen *scr,
                    struct DrawInfo *dri, ULONG bg_pen, McCachedIcon *out);

void icon_cache_get_sized(const McWindowEntry *entry, struct Screen *scr,
                          struct DrawInfo *dri, ULONG bg_pen,
                          UWORD large_sz, McCachedIcon *out);

void icon_cache_get_by_path(const char *path, struct Screen *scr,
                            struct DrawInfo *dri, ULONG bg_pen, McCachedIcon *out);

void icon_cache_get_by_path_sized(const char *path, struct Screen *scr,
                                    struct DrawInfo *dri, ULONG bg_pen,
                                    UWORD large_sz, McCachedIcon *out);

#endif
