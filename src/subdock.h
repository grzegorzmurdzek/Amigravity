#ifndef MC_SUBDOCK_H
#define MC_SUBDOCK_H

#include <exec/types.h>

#define MC_MAX_SUB_ITEMS 16

#define MC_SUBBG_INHERIT     0
#define MC_SUBBG_TRANSPARENT 1
#define MC_SUBBG_GRAY        2
#define MC_SUBBG_DARK        3
#define MC_SUBBG_CUSTOM      4
#define MC_SUBBG_WALLPAPER   5

/* A group of icons opened from one icon of the Dock. */
typedef struct McSubDock {
    BOOL used;
    UBYTE id;
    char name[32];
    char icon_path[160];
    UBYTE bg_mode; /* MC_SUBBG_* */
    UBYTE bg_r;
    UBYTE bg_g;
    UBYTE bg_b;
    UBYTE bg_opacity;
    char bg_image[160];
    char items[MC_MAX_SUB_ITEMS][160];
    int count;
} McSubDock;

#endif
