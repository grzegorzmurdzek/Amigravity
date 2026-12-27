#include "dock.h"
#include "../sdk/mcdock.h"
#include "app_ctl.h"
#include "rmb_trap.h"
#include "cx_control.h"
#include "mc_locale.h"
#include "icon_cache.h"
#include "gfx_scale.h"
#include "prefs_mui.h"
#include "amiga_rt.h"
#include "docks.h"
#include "perf.h"

#include <proto/exec.h>
#include <proto/dos.h>
#include <proto/intuition.h>
#include <proto/graphics.h>
#include <proto/wb.h>
#include <proto/datatypes.h>
#include <exec/memory.h>
#include <dos/dos.h>
#include <dos/dostags.h>
#include <dos/dosextens.h>
#include <datatypes/datatypes.h>
#include <datatypes/datatypesclass.h>
#include <datatypes/pictureclass.h>
#include <intuition/gadgetclass.h>
#include <graphics/gfxmacros.h>
#include <graphics/clip.h>
#include <intuition/intuitionbase.h>
#include <devices/inputevent.h>
#include <utility/tagitem.h>
#include <utility/hooks.h>

extern struct ExecBase *SysBase;
extern struct DosLibrary *DOSBase;
extern struct IntuitionBase *IntuitionBase;
extern struct GfxBase *GfxBase;
extern struct Library *WorkbenchBase;
extern struct Library *DataTypesBase;

typedef struct McBackFillMsg {
    struct Layer     *bf_Layer;
    struct Rectangle  bf_Bounds;
    LONG              bf_OffsetX;
    LONG              bf_OffsetY;
} McBackFillMsg;

extern void mc_backfill_entry(void);

ULONG mc_backfill_c(McBackFillCache *bfc, struct RastPort *rp, const McBackFillMsg *msg) {
    LONG minX, minY, maxX, maxY, srcX, srcY, cw, ch;
    if (!bfc || !bfc->ready || !bfc->bm || !rp || !rp->BitMap || !msg || !msg->bf_Layer) {
        return 0;
    }
    minX = msg->bf_Bounds.MinX;
    minY = msg->bf_Bounds.MinY;
    maxX = msg->bf_Bounds.MaxX;
    maxY = msg->bf_Bounds.MaxY;
    srcX = minX - (LONG)msg->bf_Layer->bounds.MinX;
    srcY = minY - (LONG)msg->bf_Layer->bounds.MinY;
    cw = maxX - minX + 1;
    ch = maxY - minY + 1;

    if (srcX < 0) { minX -= srcX; cw += srcX; srcX = 0; }
    if (srcY < 0) { minY -= srcY; ch += srcY; srcY = 0; }
    if (srcX + cw > (LONG)bfc->w) cw = (LONG)bfc->w - srcX;
    if (srcY + ch > (LONG)bfc->h) ch = (LONG)bfc->h - srcY;
    if (cw <= 0 || ch <= 0) return 0;

    BltBitMap(bfc->bm, srcX, srcY, rp->BitMap, minX, minY, cw, ch, 0xC0, 0xFF, NULL);
    return 0;
}

static void free_backfill_cache(McBackFillCache *bfc) {
    if (!bfc) return;
    bfc->ready = FALSE;
    if (bfc->bm) {
        WaitBlit();
        FreeBitMap(bfc->bm);
        bfc->bm = NULL;
    }
    bfc->w = 0;
    bfc->h = 0;
}

static BOOL ensure_backfill_cache(McBackFillCache *bfc, struct Screen *scr,
                                  struct DrawInfo *dri, WORD w, WORD h) {
    struct BitMap *friend_bm;
    struct TextFont *font;
    UWORD depth;

    if (!bfc || !scr || w <= 0 || h <= 0) return FALSE;
    bfc->hook.h_Entry = (HOOKFUNC)mc_backfill_entry;
    bfc->hook.h_SubEntry = NULL;
    bfc->hook.h_Data = NULL;

    if (bfc->bm && bfc->w == (UWORD)w && bfc->h == (UWORD)h) {
        font = (dri && dri->dri_Font) ? dri->dri_Font : scr->RastPort.Font;
        if (font) SetFont(&bfc->rp, font);
        return TRUE;
    }

    free_backfill_cache(bfc);

    friend_bm = scr->RastPort.BitMap;
    depth = friend_bm ? (UWORD)GetBitMapAttr(friend_bm, BMA_DEPTH) : 0;
    if (depth == 0 || depth > 32) depth = friend_bm ? friend_bm->Depth : 8;

    bfc->bm = AllocBitMap((ULONG)w, (ULONG)h, depth, BMF_MINPLANES | BMF_CLEAR, friend_bm);
    if (!bfc->bm) return FALSE;

    bfc->w = (UWORD)w;
    bfc->h = (UWORD)h;
    InitRastPort(&bfc->rp);
    bfc->rp.BitMap = bfc->bm;
    font = (dri && dri->dri_Font) ? dri->dri_Font : scr->RastPort.Font;
    if (font) SetFont(&bfc->rp, font);
    return TRUE;
}

enum {
    DHIT_NONE = 0,
    DHIT_SEPARATOR,
    DHIT_WIN_ITEM,
    DHIT_FOLD
};

#define FOLD_KNOB 12

static McCachedIcon g_dock_cached[MC_MAX_DOCK_ITEMS];

/* 15x16 horizontal/4-way move cursor sprite data (2 planes, Chip RAM allocated at init) */
static const UWORD g_move_cursor_p0[15] = {
    0x0000, 0x0180, 0x03C0, 0x0180, 0x0990, 0x1998, 0x3FF8, 0x7FFE,
    0x3FF8, 0x1998, 0x0990, 0x0180, 0x03C0, 0x0180, 0x0000
};
static const UWORD g_move_cursor_p1[15] = {
    0x0180, 0x0240, 0x0420, 0x0A50, 0x1248, 0x2664, 0x4004, 0x8001,
    0x4004, 0x2664, 0x1248, 0x0A50, 0x0420, 0x0240, 0x0180
};

static void clear_dhits(McDock *dk) {
    dk->num_dhits = 0;
}

static void add_dhit(McDock *dk, WORD x0, WORD y0, WORD x1, WORD y1, UBYTE kind, WORD index) {
    DockHit *h;
    if (dk->num_dhits >= MAX_DOCK_HITS) return;
    h = &dk->dhits[dk->num_dhits++];
    h->x0 = x0;
    h->y0 = y0;
    h->x1 = x1;
    h->y1 = y1;
    h->kind = kind;
    h->index = index;
}

static const DockHit *find_dhit(const McDock *dk, WORD mx, WORD my) {
    int i;
    for (i = dk->num_dhits - 1; i >= 0; i--) {
        const DockHit *h = &dk->dhits[i];
        if (mx >= h->x0 && mx <= h->x1 && my >= h->y0 && my <= h->y1) return h;
    }
    return NULL;
}

static const char *dock_basename(const char *p) {
    const char *last = p;
    if (!p) return "";
    while (*p) {
        if (*p == '/' || *p == ':') last = p + 1;
        p++;
    }
    return last;
}

static void dock_first_token(const char *s, char *out, ULONG max_len) {
    ULONG i = 0;
    if (!s) { out[0] = '\0'; return; }
    while (*s == ' ') s++;
    while (s[i] && s[i] != ' ' && s[i] != ':' && s[i] != '/' &&
           s[i] != '[' && s[i] != '(' && i + 1 < max_len) {
        out[i] = s[i];
        i++;
    }
    out[i] = '\0';
}

/* A drawer, as opposed to a program or another file. */
static BOOL path_is_drawer(const char *path) {
    struct Process *me = (struct Process *)FindTask(NULL);
    APTR old_wp = me->pr_WindowPtr;
    struct FileInfoBlock *fib;
    BOOL dir = FALSE;
    BPTR lock;

    me->pr_WindowPtr = (APTR)-1L;   /* no "insert volume" requester */
    lock = Lock((CONST_STRPTR)path, ACCESS_READ);
    if (lock) {
        fib = (struct FileInfoBlock *)AllocDosObject(DOS_FIB, NULL);
        if (fib) {
            if (Examine(lock, fib)) dir = (BOOL)(fib->fib_DirEntryType > 0);
            FreeDosObject(DOS_FIB, fib);
        }
        UnLock(lock);
    }
    me->pr_WindowPtr = old_wp;
    return dir;
}

static void extract_path_display_name(const char *path, char *out, ULONG max_len, BOOL *is_vol_or_dir) {
    ULONG len = rt_strlen(path);
    const char *bn;
    if (is_vol_or_dir) *is_vol_or_dir = FALSE;
    if (len > 0 && path[len - 1] == ':') {
        ULONG n = (len - 1 < max_len - 1) ? (len - 1) : (max_len - 1);
        memcpy(out, path, n);
        out[n] = '\0';
        if (is_vol_or_dir) *is_vol_or_dir = TRUE;
        return;
    }
    bn = dock_basename(path);
    rt_strncpy(out, bn[0] ? bn : path, max_len);
    if (is_vol_or_dir) *is_vol_or_dir = path_is_drawer(path);
}

static McSubDock *find_subdock(McDock *dk, UBYTE id) {
    int i;
    for (i = 0; i < MC_MAX_SUBDOCKS; i++) {
        if (dk->subdocks[i].used && dk->subdocks[i].id == id) {
            return &dk->subdocks[i];
        }
    }
    return NULL;
}

static McSubDock *alloc_subdock(McDock *dk, UBYTE req_id, const char *name) {
    int i;
    UBYTE id = req_id;
    if (id == 0) {
        for (id = 1; id <= MC_MAX_SUBDOCKS; id++) {
            if (!find_subdock(dk, id)) break;
        }
        if (id > MC_MAX_SUBDOCKS) return NULL;
    } else {
        McSubDock *existing = find_subdock(dk, id);
        if (existing) return existing;
    }
    for (i = 0; i < MC_MAX_SUBDOCKS; i++) {
        if (!dk->subdocks[i].used) {
            McSubDock *sd = &dk->subdocks[i];
            memset(sd, 0, sizeof(*sd));
            sd->used = TRUE;
            sd->id = id;
            if (name && name[0]) {
                rt_strncpy(sd->name, name, sizeof(sd->name));
            } else {
                char nb[12];
                rt_fmt_u32(nb, id);
                rt_strncpy(sd->name, "Group ", sizeof(sd->name));
                rt_strcat_safe(sd->name, nb, sizeof(sd->name));
            }
            return sd;
        }
    }
    return NULL;
}

static BOOL subdock_add_item(McSubDock *sd, const char *raw_path) {
    char clean[160];
    ULONG len;
    int i;
    if (!sd || !raw_path || !raw_path[0] || sd->count >= MC_MAX_SUB_ITEMS) return FALSE;
    rt_strncpy(clean, raw_path, sizeof(clean));
    len = rt_strlen(clean);
    while (len > 0 && (clean[len - 1] == '\r' || clean[len - 1] == '\n' || clean[len - 1] == ' ')) {
        clean[--len] = '\0';
    }
    if (len > 5 && rt_stricmp(clean + len - 5, ".info") == 0) clean[len - 5] = '\0';
    if (!clean[0]) return FALSE;
    for (i = 0; i < sd->count; i++) {
        if (rt_stricmp(sd->items[i], clean) == 0) return FALSE;
    }
    rt_strncpy(sd->items[sd->count++], clean, sizeof(sd->items[0]));
    return TRUE;
}

static void pinned_ensure_mc_icon(McDock *dk) {
    int i;
    McPinnedApp *p;
    for (i = 0; i < dk->pinned_count; i++) {
        if (dk->pinned[i].is_mc_icon) return;
    }
    if (dk->pinned_count >= MC_MAX_PINNED) return;
    /* Insert the Ops (window overview) icon at slot 0 */
    for (i = dk->pinned_count; i > 0; i--) {
        dk->pinned[i] = dk->pinned[i - 1];
    }
    dk->pinned_count++;
    p = &dk->pinned[0];
    memset(p, 0, sizeof(*p));
    p->is_mc_icon = TRUE;
    rt_strncpy(p->path, "PROGDIR:Amigravity", sizeof(p->path));
    rt_strncpy(p->name, "Ops", sizeof(p->name));
}

/* The settings that follow an item's line in the Dock file. */
static const char *const g_attr_keys[] = {
    "ITEMLABEL:", "ITEMICON:", "ITEMMIDDLE:", "ITEMMENUNAME:", "ITEMMENU:", "ITEMDROP:", "ITEMDROPCMD:",
    "ITEMOPEN:", "ITEMCAPTION:"
};
#define ATTR_COUNT 9
#define ATTR_CAPTION 8   /* a digit, as is number 5, the drop mode */

static char *attr_field(McItemExtra *x, int i, ULONG *len) {
    switch (i) {
        case 0: *len = sizeof(x->label);      return x->label;
        case 1: *len = sizeof(x->icon);       return x->icon;
        case 2: *len = sizeof(x->middle);     return x->middle;
        case 3: *len = sizeof(x->menu_label); return x->menu_label;
        case 4: *len = sizeof(x->menu_cmd);   return x->menu_cmd;
        case 6: *len = sizeof(x->drop_cmd);   return x->drop_cmd;
        case 7: *len = sizeof(x->open);       return x->open;
    }
    *len = 0;
    return NULL;
}

/* TRUE if the line was a setting; it belongs to the item read before it. */
static BOOL pinned_apply_attr(McDock *dk, const char *line) {
    int i;
    if (rt_strnicmp(line, "ITEM", 4) != 0) return FALSE;
    for (i = 0; i < ATTR_COUNT; i++) {
        ULONG kl = rt_strlen(g_attr_keys[i]);
        McItemExtra *x;
        char *field;
        ULONG len;
        if (rt_strnicmp(line, g_attr_keys[i], kl) != 0) continue;
        if (dk->pinned_count <= 0) return TRUE;
        x = &dk->pinned[dk->pinned_count - 1].x;
        field = attr_field(x, i, &len);
        if (field) rt_strncpy(field, line + kl, len);
        else *(i == ATTR_CAPTION ? &x->caption : &x->drop_mode) = (UBYTE)((line[kl] >= '0' && line[kl] <= '2') ? line[kl] - '0' : 0);
        return TRUE;
    }
    return FALSE;
}

static void name_item(McPinnedApp *p) {
    extract_path_display_name(p->path, p->name, sizeof(p->name), &p->is_volume_or_drawer);
    p->is_plugin = dplug_is_plugin(p->path);
    if (p->is_plugin) p->name[rt_strlen(p->name) - 7] = '\0';
}

static void pinned_add_separator(McDock *dk, int at) {
    McPinnedApp *p;
    int i;
    if (dk->pinned_count >= MC_MAX_PINNED || at < 0 || at > dk->pinned_count) return;
    for (i = dk->pinned_count; i > at; i--) dk->pinned[i] = dk->pinned[i - 1];
    dk->pinned_count++;
    p = &dk->pinned[at];
    memset(p, 0, sizeof(*p));
    p->is_separator = TRUE;
}

static void pinned_add_internal(McDock *dk, const char *raw_path) {
    char clean[256];
    ULONG len;
    int i;
    McPinnedApp *p;

    if (!raw_path || !raw_path[0] || dk->pinned_count >= MC_MAX_PINNED) return;
    rt_strncpy(clean, raw_path, sizeof(clean));
    len = rt_strlen(clean);
    while (len > 0 && (clean[len - 1] == '\r' || clean[len - 1] == '\n' || clean[len - 1] == ' ')) {
        clean[--len] = '\0';
    }

    if (pinned_apply_attr(dk, clean)) return;

    if (rt_strnicmp(clean, "FOLDERLIST:", 11) == 0) {
        char *rest = clean + 11;
        pinned_add_internal(dk, rest);
        for (i = 0; i < dk->pinned_count; i++) {
            if (!dk->pinned[i].is_mc_icon && !dk->pinned[i].is_subdock) {
                char *pp = rest;
                ULONG pl = rt_strlen(pp);
                if (pl > 5 && rt_stricmp(pp + pl - 5, ".info") == 0) pp[pl - 5] = '\0';
                if (rt_stricmp(dk->pinned[i].path, pp) == 0) dk->pinned[i].folder_list = TRUE;
            }
        }
        return;
    }

    if (rt_stricmp(clean, "SEPARATOR") == 0) {
        pinned_add_separator(dk, dk->pinned_count);
        return;
    }

    if (rt_stricmp(clean, "MCICON") == 0) {
        for (i = 0; i < dk->pinned_count; i++) {
            if (dk->pinned[i].is_mc_icon) return;
        }
        p = &dk->pinned[dk->pinned_count++];
        memset(p, 0, sizeof(*p));
        p->is_mc_icon = TRUE;
        rt_strncpy(p->path, "PROGDIR:Amigravity", sizeof(p->path));
        rt_strncpy(p->name, "Ops", sizeof(p->name));
        return;
    }

    if (rt_strnicmp(clean, "SUBDOCK:", 8) == 0) {
        const char *rest = clean + 8;
        const char *colon = rest;
        char id_str[8];
        int li = 0;
        ULONG id;
        const char *nm = "";
        McSubDock *sd;

        while (*colon && *colon != ':') {
            if (li < 7) id_str[li++] = *colon;
            colon++;
        }
        id_str[li] = '\0';
        id = (ULONG)rt_atoi(id_str);
        if (*colon == ':') nm = colon + 1;
        if (id >= 1 && id <= MC_MAX_SUBDOCKS) {
            for (i = 0; i < dk->pinned_count; i++) {
                if (dk->pinned[i].is_subdock && dk->pinned[i].subdock_id == (UBYTE)id) return;
            }
            sd = alloc_subdock(dk, (UBYTE)id, nm);
            if (sd) {
                p = &dk->pinned[dk->pinned_count++];
                memset(p, 0, sizeof(*p));
                p->is_subdock = TRUE;
                p->subdock_id = sd->id;
                rt_strncpy(p->name, sd->name, sizeof(p->name));
                rt_strncpy(p->path, "SUBDOCK:", sizeof(p->path));
                rt_strcat_safe(p->path, id_str, sizeof(p->path));
            }
        }
        return;
    }

    if (rt_strnicmp(clean, "SUBITEM:", 8) == 0) {
        const char *rest = clean + 8;
        const char *colon = rest;
        char id_str[8];
        int li = 0;
        ULONG id;
        while (*colon && *colon != ':') {
            if (li < 7) id_str[li++] = *colon;
            colon++;
        }
        id_str[li] = '\0';
        id = (ULONG)rt_atoi(id_str);
        if (*colon == ':' && id >= 1 && id <= MC_MAX_SUBDOCKS) {
            McSubDock *sd = alloc_subdock(dk, (UBYTE)id, NULL);
            if (sd) subdock_add_item(sd, colon + 1);
        }
        return;
    }

    if (rt_strnicmp(clean, "SUBICON:", 8) == 0) {
        const char *rest = clean + 8;
        const char *colon = rest;
        char id_str[8];
        int li = 0;
        ULONG id;
        while (*colon && *colon != ':') {
            if (li < 7) id_str[li++] = *colon;
            colon++;
        }
        id_str[li] = '\0';
        id = (ULONG)rt_atoi(id_str);
        if (*colon == ':' && id >= 1 && id <= MC_MAX_SUBDOCKS) {
            McSubDock *sd = alloc_subdock(dk, (UBYTE)id, NULL);
            if (sd) {
                ULONG ilen;
                rt_strncpy(sd->icon_path, colon + 1, sizeof(sd->icon_path));
                ilen = rt_strlen(sd->icon_path);
                if (ilen > 5 && rt_stricmp(sd->icon_path + ilen - 5, ".info") == 0) {
                    sd->icon_path[ilen - 5] = '\0';
                }
            }
        }
        return;
    }

    if (rt_strnicmp(clean, "SUBBG:", 6) == 0) {
        const char *pstr = clean + 6;
        LONG vals[6];
        int f;
        BOOL ok = TRUE;
        for (f = 0; f < 6; f++) {
            char nb[12];
            int ni = 0;
            while (*pstr && *pstr != ':') {
                if (ni < 11) nb[ni++] = *pstr;
                pstr++;
            }
            nb[ni] = '\0';
            if (ni == 0 || (f < 5 && *pstr != ':')) { ok = FALSE; break; }
            vals[f] = rt_atoi(nb);
            if (*pstr == ':') pstr++;
        }
        if (ok && vals[0] >= 1 && vals[0] <= MC_MAX_SUBDOCKS) {
            McSubDock *sd = alloc_subdock(dk, (UBYTE)vals[0], NULL);
            if (sd) {
                sd->bg_mode = (vals[1] >= 0 && vals[1] <= MC_SUBBG_WALLPAPER) ? (UBYTE)vals[1] : MC_SUBBG_INHERIT;
                sd->bg_r = (UBYTE)((vals[2] < 0) ? 0 : (vals[2] > 255 ? 255 : vals[2]));
                sd->bg_g = (UBYTE)((vals[3] < 0) ? 0 : (vals[3] > 255 ? 255 : vals[3]));
                sd->bg_b = (UBYTE)((vals[4] < 0) ? 0 : (vals[4] > 255 ? 255 : vals[4]));
                sd->bg_opacity = (UBYTE)((vals[5] < 0) ? 0 : (vals[5] > 100 ? 100 : vals[5]));
                rt_strncpy(sd->bg_image, pstr, sizeof(sd->bg_image));
            }
        }
        return;
    }

    if (len > 5 && rt_stricmp(clean + len - 5, ".info") == 0) {
        clean[len - 5] = '\0';
    }
    if (clean[0] == '\0') return;

    for (i = 0; i < dk->pinned_count; i++) {
        if (!dk->pinned[i].is_mc_icon && !dk->pinned[i].is_subdock &&
            rt_stricmp(dk->pinned[i].path, clean) == 0) return;
    }

    p = &dk->pinned[dk->pinned_count++];
    memset(p, 0, sizeof(*p));
    rt_strncpy(p->path, clean, sizeof(p->path));
    name_item(p);
}

static void write_str(BPTR fh, const char *s) {
    ULONG len = rt_strlen(s);
    if (len > 0) Write(fh, (APTR)s, (LONG)len);
}

static void pinned_save_to_file(McDock *dk, const char *fname) {
    BPTR fh;
    int i, j;
    fh = Open((CONST_STRPTR)fname, MODE_NEWFILE);
    if (!fh) return;
    for (i = 0; i < dk->pinned_count; i++) {
        const McPinnedApp *p = &dk->pinned[i];
        if (p->is_separator) {
            write_str(fh, "SEPARATOR\n");
        } else if (p->is_subdock) {
            char nb[12];
            rt_fmt_u32(nb, p->subdock_id);
            write_str(fh, "SUBDOCK:");
            write_str(fh, nb);
            write_str(fh, ":");
            write_str(fh, p->name);
            write_str(fh, "\n");
        } else if (p->is_mc_icon || p->path[0]) {
            McItemExtra x = p->x;
            int a;
            if (p->is_mc_icon) {
                write_str(fh, "MCICON\n");
            } else {
                if (p->folder_list) write_str(fh, "FOLDERLIST:");
                write_str(fh, p->path);
                write_str(fh, "\n");
            }
            for (a = 0; a < ATTR_COUNT; a++) {
                ULONG len;
                const char *field = attr_field(&x, a, &len);
                char mode[2];
                if (!field) {
                    UBYTE v = a == ATTR_CAPTION ? x.caption : x.drop_mode;
                    if (!v) continue;          /* MC_DROP_ADD, MC_CAPTION_COMMON */
                    mode[0] = (char)('0' + v);
                    mode[1] = '\0';
                    field = mode;
                }
                if (!field[0]) continue;
                write_str(fh, g_attr_keys[a]);
                write_str(fh, field);
                write_str(fh, "\n");
            }
        }
    }
    for (i = 0; i < MC_MAX_SUBDOCKS; i++) {
        const McSubDock *sd = &dk->subdocks[i];
        if (sd->used) {
            char nb[12];
            rt_fmt_u32(nb, sd->id);
            if (sd->icon_path[0]) {
                write_str(fh, "SUBICON:");
                write_str(fh, nb);
                write_str(fh, ":");
                write_str(fh, sd->icon_path);
                write_str(fh, "\n");
            }
            if (sd->bg_mode != MC_SUBBG_INHERIT || sd->bg_image[0]) {
                char fb[12];
                write_str(fh, "SUBBG:");
                write_str(fh, nb);       write_str(fh, ":");
                rt_fmt_u32(fb, sd->bg_mode);    write_str(fh, fb); write_str(fh, ":");
                rt_fmt_u32(fb, sd->bg_r);       write_str(fh, fb); write_str(fh, ":");
                rt_fmt_u32(fb, sd->bg_g);       write_str(fh, fb); write_str(fh, ":");
                rt_fmt_u32(fb, sd->bg_b);       write_str(fh, fb); write_str(fh, ":");
                rt_fmt_u32(fb, sd->bg_opacity); write_str(fh, fb); write_str(fh, ":");
                write_str(fh, sd->bg_image);
                write_str(fh, "\n");
            }
            for (j = 0; j < sd->count; j++) {
                write_str(fh, "SUBITEM:");
                write_str(fh, nb);
                write_str(fh, ":");
                write_str(fh, sd->items[j]);
                write_str(fh, "\n");
            }
        }
    }
    Close(fh);
}

/* "ENV:Amigravity.dock" for the main Dock, "...dock1" and so on for the others. */
static void dock_file(const McDock *dk, const char *base, char *out, ULONG len) {
    char n[2];
    rt_strncpy(out, base, len);
    n[0] = (char)(dk->dock_id ? '0' + dk->dock_id : '\0');
    n[1] = '\0';
    rt_strcat_safe(out, n, len);
}

static void pinned_save(McDock *dk) {
    struct Process *me = (struct Process *)FindTask(NULL);
    APTR old_wp = NULL;
    if (me) { old_wp = me->pr_WindowPtr; me->pr_WindowPtr = (APTR)-1L; }
    {
        char name[40];
        dock_file(dk, "ENV:Amigravity.dock", name, sizeof(name));
        pinned_save_to_file(dk, name);
        dock_file(dk, "ENVARC:Amigravity.dock", name, sizeof(name));
        pinned_save_to_file(dk, name);
    }
    if (me) me->pr_WindowPtr = old_wp;
}

static void pinned_load(McDock *dk) {
    struct Process *me = (struct Process *)FindTask(NULL);
    APTR old_wp = NULL;
    BPTR fh;
    char buf[256];
    int pos = 0;
    LONG ch;

    dk->pinned_count = 0;
    memset(dk->subdocks, 0, sizeof(dk->subdocks));
    if (me) { old_wp = me->pr_WindowPtr; me->pr_WindowPtr = (APTR)-1L; }

    {
        char name[40];
        dock_file(dk, "ENV:Amigravity.dock", name, sizeof(name));
        fh = Open((CONST_STRPTR)name, MODE_OLDFILE);
        if (!fh) {
            dock_file(dk, "ENVARC:Amigravity.dock", name, sizeof(name));
            fh = Open((CONST_STRPTR)name, MODE_OLDFILE);
        }
    }
    if (fh) {
        while ((ch = FGetC(fh)) >= 0) {
            if (ch == '\n' || ch == '\r') {
                if (pos > 0) {
                    buf[pos] = '\0';
                    pinned_add_internal(dk, buf);
                    pos = 0;
                }
            } else if (pos + 1 < (int)sizeof(buf)) {
                buf[pos++] = (char)ch;
            }
        }
        if (pos > 0) {
            buf[pos] = '\0';
            pinned_add_internal(dk, buf);
        }
        Close(fh);
    }

    if (me) me->pr_WindowPtr = old_wp;
    if (!dk->dock_id) pinned_ensure_mc_icon(dk);
}

static void pinned_remove(McDock *dk, int idx) {
    int i;
    if (idx < 0 || idx >= dk->pinned_count) return;
    if (dk->pinned[idx].is_subdock) {
        McSubDock *sd = find_subdock(dk, dk->pinned[idx].subdock_id);
        if (sd) {
            if (dk->sub_open && dk->sub_open_id == sd->id) {
                if (dk->sub_app_win && WorkbenchBase) {
                    RemoveAppWindow(dk->sub_app_win);
                    dk->sub_app_win = NULL;
                }
                if (dk->sub_win) {
                    rt_close_window(dk->sub_win);
                    dk->sub_win = NULL;
                }
                dk->sub_open = FALSE;
            }
            memset(sd, 0, sizeof(*sd));
        }
    }
    for (i = idx; i + 1 < dk->pinned_count; i++) {
        dk->pinned[i] = dk->pinned[i + 1];
    }
    dk->pinned_count--;
    pinned_save(dk);
}

static void pinned_swap(McDock *dk, int a, int b) {
    McPinnedApp tmp;
    if (a < 0 || a >= dk->pinned_count || b < 0 || b >= dk->pinned_count || a == b) return;
    tmp = dk->pinned[a];
    dk->pinned[a] = dk->pinned[b];
    dk->pinned[b] = tmp;
    dk->move_dirty = TRUE;
    if (dk->drag_active) {
        if (dk->drag_pinned_idx == a) dk->drag_pinned_idx = b;
        else if (dk->drag_pinned_idx == b) dk->drag_pinned_idx = a;
    }
    if (dk->move_pick_active) {
        if (dk->move_pinned_idx == a) dk->move_pinned_idx = b;
        else if (dk->move_pinned_idx == b) dk->move_pinned_idx = a;
    }
}

/* What a click on a plugin icon opens: the "Po kliknieciu" field, or for our
 * own clocks and calendar a system program while that field is empty. */
static const char *plugin_open(const McPinnedApp *p) {
    const char *file;

    if (p->x.open[0]) return p->x.open;
    file = dock_basename(p->path);
    if (rt_stricmp(file, "Clock.mcdock") == 0 || rt_stricmp(file, "DigitalClock.mcdock") == 0 ||
        rt_stricmp(file, "Zegar.mcdock") == 0 || rt_stricmp(file, "ZegarCyfrowy.mcdock") == 0) {
        return "SYS:Utilities/Clock";
    }
    if (rt_stricmp(file, "Calendar.mcdock") == 0 || rt_stricmp(file, "Kalendarz.mcdock") == 0) return "SYS:Prefs/Time";
    return "";
}

static BOOL window_matches_pinned(const McWindowEntry *e, const McPinnedApp *p) {
    char tok[64];
    const char *name = p->name;

    if (p->is_mc_icon || p->is_subdock || p->is_separator) return FALSE;
    if (p->is_plugin) {
        const char *open = plugin_open(p);
        if (!open[0]) return FALSE;
        name = dock_basename(open);
    }

    if (e->is_wb_drawer) {
        char dname[64];
        ULONG i = 0;
        /* the drawer "Foo" is not the program "Foo" running */
        if (!p->is_volume_or_drawer) return FALSE;
        while (e->title[i] && i + 1 < sizeof(dname)) {
            if ((e->title[i] == ' ' && e->title[i + 1] == ' ') || e->title[i] == '%') break;
            dname[i] = e->title[i];
            i++;
        }
        while (i > 0 && dname[i - 1] == ' ') i--;
        dname[i] = '\0';
        if (rt_stricmp(dname, name) == 0) return TRUE;
        return FALSE;
    }

    if (p->is_volume_or_drawer) return FALSE;

    if (e->cmd_name[0] && rt_stricmp(dock_basename(e->cmd_name), name) == 0) return TRUE;
    if (e->task_name[0]) {
        /* the whole name first: "StarAm Plan" has a space in it */
        if (rt_stricmp(e->task_name, name) == 0) return TRUE;
        dock_first_token(e->task_name, tok, sizeof(tok));
        if (tok[0] && rt_stricmp(tok, name) == 0) return TRUE;
    }
    if (e->win_scr_title[0]) {
        dock_first_token(e->win_scr_title, tok, sizeof(tok));
        if (tok[0] && rt_stricmp(tok, name) == 0) return TRUE;
    }
    dock_first_token(e->title, tok, sizeof(tok));
    if (tok[0] && rt_stricmp(tok, name) == 0) return TRUE;

    return FALSE;
}

/* Some programs name their process unlike their file: HiP runs as "HippoPlayer".
 * Such a process belongs to the pinned file when it was started from the same drawer
 * and has a similar name, unless that drawer holds a file named like the process,
 * as then it is another program. The answer needs the disk, so it is remembered. */
typedef struct OwnerAnswer {
    struct Task *task;
    char name[48];
    char path[160];
    BOOL yes;
} OwnerAnswer;

static BOOL same_start(const char *a, const char *b) {
    return (BOOL)(a[0] && a[1] && a[2] && rt_strnicmp(a, b, 3) == 0);
}

static BPTR task_home(struct Task *task) {
    struct Node *n;
    BPTR home = 0;
    BOOL alive = FALSE;

    Forbid();
    Disable();                 /* interrupts move tasks between the lists */
    for (n = SysBase->TaskWait.lh_Head; n->ln_Succ && !alive; n = n->ln_Succ) alive = (BOOL)(n == &task->tc_Node);
    for (n = SysBase->TaskReady.lh_Head; n->ln_Succ && !alive; n = n->ln_Succ) alive = (BOOL)(n == &task->tc_Node);
    Enable();
    if (alive && task->tc_Node.ln_Type == NT_PROCESS && ((struct Process *)task)->pr_HomeDir) {
        home = DupLock(((struct Process *)task)->pr_HomeDir);
    }
    Permit();
    return home;
}

static BOOL process_of_pinned(const McWindowEntry *e, const McPinnedApp *p) {
    static OwnerAnswer known[16];
    static UBYTE next;
    struct Process *me = (struct Process *)FindTask(NULL);
    OwnerAnswer *a;
    const char *file = dock_basename(p->path);
    char dir[160];
    ULONG len = (ULONG)(file - p->path);
    APTR old_wp;
    BPTR home, own, other, old_cd;
    int i;

    if (!e->has_home || e->cmd_name[0] || e->is_wb_drawer || !e->owner_task) return FALSE;
    if (p->is_mc_icon || p->is_subdock || p->is_separator || p->is_plugin || p->is_volume_or_drawer) return FALSE;
    if (len == 0 || len >= sizeof(dir)) return FALSE;
    memcpy(dir, p->path, len);
    dir[len] = '\0';
    if (dir[len - 1] == '/') dir[len - 1] = '\0';
    if (!same_start(e->task_name, file) && !same_start(e->task_name, dock_basename(dir))) return FALSE;

    for (i = 0; i < 16; i++) {
        a = &known[i];
        if (a->task == e->owner_task && rt_stricmp(a->name, e->task_name) == 0 &&
            rt_stricmp(a->path, p->path) == 0) return a->yes;
    }
    a = &known[next];
    next = (UBYTE)((next + 1) & 15);
    a->task = e->owner_task;
    rt_strncpy(a->name, e->task_name, sizeof(a->name));
    rt_strncpy(a->path, p->path, sizeof(a->path));
    a->yes = FALSE;

    old_wp = me->pr_WindowPtr;
    me->pr_WindowPtr = (APTR)-1;
    home = task_home(e->owner_task);
    if (home) {
        own = Lock((CONST_STRPTR)dir, ACCESS_READ);
        if (own) {
            if (SameLock(home, own) == LOCK_SAME) {
                old_cd = CurrentDir(own);
                other = Lock((CONST_STRPTR)e->task_name, ACCESS_READ);
                CurrentDir(old_cd);
                if (other) UnLock(other);
                else a->yes = TRUE;
            }
            UnLock(own);
        }
        UnLock(home);
    }
    me->pr_WindowPtr = old_wp;
    return a->yes;
}

static void open_icon_wb_info(struct Screen *scr, const char *path) {
    struct Process *me = (struct Process *)FindTask(NULL);
    APTR old_wp = NULL;
    char dir[160];
    const char *name;
    ULONG len;
    BPTR lock;

    if (!WorkbenchBase || !scr || !path || !path[0]) return;
    if (rt_strnicmp(path, "SUBDOCK:", 8) == 0) return;

    rt_strncpy(dir, path, sizeof(dir));
    len = rt_strlen(dir);
    if (len > 5 && rt_stricmp(dir + len - 5, ".info") == 0) {
        dir[len - 5] = '\0';
        len -= 5;
    }
    if (len == 0) return;

    if (dir[len - 1] == ':') {
        name = "Disk";
    } else {
        LONG split = -1;
        LONG i;
        for (i = (LONG)len - 1; i >= 0; i--) {
            if (dir[i] == '/' || dir[i] == ':') {
                split = i;
                break;
            }
        }
        if (split >= 0) {
            if (dir[split] == ':') {
                dir[split + 1] = '\0';
                name = path + split + 1;
            } else {
                dir[split] = '\0';
                name = path + split + 1;
            }
        } else {
            rt_strncpy(dir, "PROGDIR:", sizeof(dir));
            name = path;
        }
    }

    if (me) { old_wp = me->pr_WindowPtr; me->pr_WindowPtr = (APTR)-1L; }
    lock = Lock((CONST_STRPTR)dir, ACCESS_READ);
    if (lock) {
        WBInfo(lock, (CONST_STRPTR)name, scr);
        UnLock(lock);
    }
    if (me) me->pr_WindowPtr = old_wp;
}

static void build_group_key(const McWindowEntry *e, char *key, ULONG klen, char *dname, ULONG dlen) {
    char tok[48];
    if (e->is_wb_drawer) {
        rt_strncpy(key, "WB:Workbench", klen);
        rt_strncpy(dname, "Workbench", dlen);
        return;
    }
    if (rt_stricmp(e->task_name, "dopus_lister") == 0) {
        rt_strncpy(key, "APP:dopus_lister", klen);
        rt_strncpy(dname, "Lister", dlen);
        return;
    }
    if (e->cmd_name[0]) {
        const char *bn = dock_basename(e->cmd_name);
        rt_strncpy(key, "CMD:", klen);
        rt_strcat_safe(key, bn, klen);
        rt_strncpy(dname, bn, dlen);
        return;
    }
    if (e->task_name[0] &&
        rt_stricmp(e->task_name, "AmigaTask") != 0 &&
        rt_strnicmp(e->task_name, "Background", 10) != 0 &&
        rt_strnicmp(e->task_name, "Shell", 5) != 0 &&
        rt_strnicmp(e->task_name, "CON", 3) != 0) {
        dock_first_token(e->task_name, tok, sizeof(tok));
        if (tok[0]) {
            rt_strncpy(key, "APP:", klen);
            rt_strcat_safe(key, tok, klen);
            rt_strncpy(dname, tok, dlen);
            return;
        }
    }
    if (e->win_scr_title[0]) {
        dock_first_token(e->win_scr_title, tok, sizeof(tok));
        if (tok[0]) {
            rt_strncpy(key, "SCR:", klen);
            rt_strcat_safe(key, tok, klen);
            rt_strncpy(dname, tok, dlen);
            return;
        }
    }
    dock_first_token(e->title, tok, sizeof(tok));
    rt_strncpy(key, "TTL:", klen);
    rt_strcat_safe(key, tok[0] ? tok : e->title, klen);
    rt_strncpy(dname, tok[0] ? tok : e->title, dlen);
}

/* room a separator of the user's takes along the Dock */
#define USER_SEP 12
#define NEAR_PX 150

static int count_user_seps(const McDock *dk) {
    int c = 0;
    int i;
    for (i = 0; i < dk->group_count; i++) {
        if (dk->groups[i].is_separator) c++;
    }
    return c;
}

static int count_visible_pinned_groups(const McDock *dk) {
    int c = 0;
    int i;
    for (i = 0; i < dk->group_count; i++) {
        if (dk->groups[i].is_pinned) c++;
    }
    return c;
}

static BOOL cx_norm_eq(const char *a, const char *b) {
    char na[48], nb[48];
    int ia = 0, ib = 0;
    if (!a || !b) return FALSE;
    while (*a && ia + 1 < (int)sizeof(na)) {
        char c = *a++;
        if (c >= 'A' && c <= 'Z') c = (char)(c + ('a' - 'A'));
        if ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9')) na[ia++] = c;
    }
    na[ia] = '\0';
    while (*b && ib + 1 < (int)sizeof(nb)) {
        char c = *b++;
        if (c >= 'A' && c <= 'Z') c = (char)(c + ('a' - 'A'));
        if ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9')) nb[ib++] = c;
    }
    nb[ib] = '\0';
    if (ia < 2 || ib < 2) return FALSE;
    return (rt_strcmp(na, nb) == 0);
}

static ULONG refresh_broker_cache(McDock *dk) {
    struct List blist;
    struct Node *node;
    ULONG sig = 2166136261UL;
    int i;

    dk->broker_count = 0;
    if (!CxBase) return sig;

    blist.lh_Head = (struct Node *)&blist.lh_Tail;
    blist.lh_Tail = NULL;
    blist.lh_TailPred = (struct Node *)&blist.lh_Head;

    mc_CopyBrokerList(&blist);
    for (node = blist.lh_Head; node && node->ln_Succ; node = node->ln_Succ) {
        const McBrokerCopy *bc = (const McBrokerCopy *)node;
        if (dk->broker_count < MC_MAX_BROKERS) {
            McDockBroker *b = &dk->brokers[dk->broker_count++];
            rt_strncpy(b->name, bc->bc_Name, sizeof(b->name));
            rt_strncpy(b->title, bc->bc_Title, sizeof(b->title));
            b->task = bc->bc_Task;
            b->active = (bc->bc_Flags & COF_ACTIVE) ? TRUE : FALSE;
            b->show_hide = (bc->bc_Flags & COF_SHOW_HIDE) ? TRUE : FALSE;

            for (i = 0; b->name[i]; i++) { sig ^= (ULONG)(UBYTE)b->name[i]; sig *= 16777619UL; }
            sig ^= (ULONG)b->task; sig *= 16777619UL;
            sig ^= (ULONG)(b->active ? 1UL : 0UL) | (b->show_hide ? 2UL : 0UL);
            sig *= 16777619UL;
        }
    }
    mc_FreeBrokerList(&blist);
    return sig;
}

static BOOL broker_matches_name(const McDockBroker *b, const char *cand) {
    char tok[48];
    if (!cand || !cand[0]) return FALSE;
    if (cx_norm_eq(b->name, cand)) return TRUE;
    dock_first_token(b->title, tok, sizeof(tok));
    if (tok[0] && cx_norm_eq(tok, cand)) return TRUE;
    return FALSE;
}

static const McDockBroker *find_matching_broker(const McDock *dk, const McDockGroup *g) {
    int i, w;
    if (!g || g->is_mc_icon || g->is_subdock || g->is_separator) return NULL;
    if (g->is_pinned && (dk->pinned[g->pinned_idx].is_volume_or_drawer ||
                         dk->pinned[g->pinned_idx].is_plugin)) return NULL;

    for (w = 0; w < g->count; w++) {
        const McWindowEntry *e = &dk->wins.items[g->win_indices[w]];
        if (e->owner_task) {
            for (i = 0; i < dk->broker_count; i++) {
                if (dk->brokers[i].task == e->owner_task) {
                    return &dk->brokers[i];
                }
            }
        }
    }

    for (i = 0; i < dk->broker_count; i++) {
        const McDockBroker *b = &dk->brokers[i];
        if (g->is_pinned) {
            if (broker_matches_name(b, g->display_name) ||
                broker_matches_name(b, dock_basename(g->pin_path))) {
                return b;
            }
        }
        if (g->rep_idx >= 0) {
            const McWindowEntry *e = &dk->wins.items[g->rep_idx];
            if (!e->is_wb_drawer) {
                if (e->cmd_name[0] && broker_matches_name(b, dock_basename(e->cmd_name))) return b;
                if (e->task_name[0] &&
                    rt_stricmp(e->task_name, "AmigaTask") != 0 &&
                    rt_strnicmp(e->task_name, "Background", 10) != 0 &&
                    rt_strnicmp(e->task_name, "Shell", 5) != 0 &&
                    rt_strnicmp(e->task_name, "CON", 3) != 0) {
                    char tok[48];
                    dock_first_token(e->task_name, tok, sizeof(tok));
                    if (tok[0] && broker_matches_name(b, tok)) return b;
                }
                if (broker_matches_name(b, g->display_name)) return b;
            }
        }
    }
    return NULL;
}

static void assign_group_broker(const McDock *dk, McDockGroup *grp) {
    const McDockBroker *b = find_matching_broker(dk, grp);
    if (b) {
        grp->is_commodity = TRUE;
        grp->cx_running = TRUE;
        grp->cx_active = b->active;
        grp->cx_show_hide = b->show_hide;
        rt_strncpy(grp->cx_name, b->name, sizeof(grp->cx_name));
    } else {
        grp->is_commodity = FALSE;
        grp->cx_running = FALSE;
        grp->cx_active = FALSE;
        grp->cx_show_hide = FALSE;
        grp->cx_name[0] = '\0';
    }
}

/* ---- per program grouping: overrides the "group windows" preference ------ */

static int group_rule_index(const McDock *dk, const char *key) {
    int i;
    for (i = 0; i < dk->rule_count; i++) {
        if (rt_stricmp(dk->rules[i].key, key) == 0) return i;
    }
    return -1;
}

/* -1 no rule, 0 never group, 1 always group */
static BYTE group_rule(const McDock *dk, const char *key) {
    int i = group_rule_index(dk, key);
    return (BYTE)(i < 0 ? -1 : (dk->rules[i].group ? 1 : 0));
}

static void group_rule_set(McDock *dk, const char *key, BYTE rule) {
    int i = group_rule_index(dk, key);
    if (rule < 0) {
        if (i < 0) return;
        for (; i + 1 < dk->rule_count; i++) dk->rules[i] = dk->rules[i + 1];
        dk->rule_count--;
        return;
    }
    if (i < 0) {
        if (dk->rule_count >= MC_MAX_GROUP_RULES) group_rule_set(dk, dk->rules[0].key, -1);
        i = dk->rule_count++;
        rt_strncpy(dk->rules[i].key, key, sizeof(dk->rules[i].key));
    }
    dk->rules[i].group = (rule == 1);
}

/* One "GROUP=program" or "SPLIT=program" per line, in its own file so that
 * presets and the preferences' Cancel leave it alone. */
static BOOL group_rules_read(McDock *dk, const char *path) {
    static char buf[MC_MAX_GROUP_RULES * 72];
    BPTR fh = Open((STRPTR)path, MODE_OLDFILE);
    LONG n, i = 0;
    if (!fh) return FALSE;
    n = Read(fh, buf, sizeof(buf) - 1);
    Close(fh);
    if (n < 0) n = 0;
    buf[n] = '\0';
    while (i < n) {
        char *line = buf + i;
        while (i < n && buf[i] != '\n') i++;
        buf[i++] = '\0';
        if (rt_strnicmp(line, "GROUP=", 6) == 0 && line[6]) group_rule_set(dk, line + 6, 1);
        else if (rt_strnicmp(line, "SPLIT=", 6) == 0 && line[6]) group_rule_set(dk, line + 6, 0);
    }
    return TRUE;
}

static void group_rules_write(const McDock *dk, const char *path) {
    BPTR fh = Open((STRPTR)path, MODE_NEWFILE);
    int i;
    if (!fh) return;
    for (i = 0; i < dk->rule_count; i++) {
        Write(fh, (APTR)(dk->rules[i].group ? "GROUP=" : "SPLIT="), 6);
        Write(fh, (APTR)dk->rules[i].key, rt_strlen(dk->rules[i].key));
        Write(fh, (APTR)"\n", 1);
    }
    Close(fh);
}

static void group_rules_file(McDock *dk, BOOL save) {
    struct Process *me = (struct Process *)FindTask(NULL);
    APTR old_wp = me->pr_WindowPtr;
    me->pr_WindowPtr = (APTR)-1L;
    if (save) {
        group_rules_write(dk, "ENV:Amigravity.groups");
        group_rules_write(dk, "ENVARC:Amigravity.groups");
    } else if (!group_rules_read(dk, "ENV:Amigravity.groups")) {
        group_rules_read(dk, "ENVARC:Amigravity.groups");
    }
    me->pr_WindowPtr = old_wp;
}

static int plugin_pin(const McDock *dk, const char *file);

/* The main Dock has Ops built in, with one switch for it: an Ops.mcdock found there
 * becomes that icon, where it stands and with its settings. The other Docks have no
 * built-in one and keep the plugin. */
static void adopt_ops_plugin(McDock *dk) {
    int at, i;
    BOOL built_in = FALSE;

    if (dk->dock_id || (at = plugin_pin(dk, MC_OPS_PLUGIN)) < 0) return;
    for (i = 0; i < dk->pinned_count; i++) if (dk->pinned[i].is_mc_icon) built_in = TRUE;
    if (!built_in || !dk->cfg->dock_mc_icon) {
        McPinnedApp *p = &dk->pinned[at];
        McItemExtra x = p->x;
        memset(p, 0, sizeof(*p));
        p->is_mc_icon = TRUE;
        p->x = x;
        rt_strncpy(p->path, "PROGDIR:Amigravity", sizeof(p->path));
        rt_strncpy(p->name, "Ops", sizeof(p->name));
        for (i = dk->pinned_count - 1; i >= 0; i--) {
            if (i != at && dk->pinned[i].is_mc_icon) {
                pinned_remove(dk, i);          /* the one that was switched off */
                if (i < at) at--;
            }
        }
        dk->cfg->dock_mc_icon = TRUE;
        config_keep_mc_icon(dk->cfg);
    }
    while ((at = plugin_pin(dk, MC_OPS_PLUGIN)) >= 0) pinned_remove(dk, at);
    pinned_save(dk);
}

static void rebuild_dock_groups(McDock *dk) {
    BOOL claimed[MC_MAX_WINDOWS];
    int i, p, g;
    int transient_start;

    adopt_ops_plugin(dk);
    if (!dk->dock_id) pinned_ensure_mc_icon(dk);
    dk->last_cx_sig = refresh_broker_cache(dk);
    memset(claimed, 0, sizeof(claimed));
    dk->group_count = 0;

    for (p = 0; p < dk->pinned_count && dk->group_count < MC_MAX_DOCK_ITEMS; p++) {
        McDockGroup *grp;
        if (dk->pinned[p].is_mc_icon && !dk->cfg->dock_mc_icon) continue;

        grp = &dk->groups[dk->group_count++];
        memset(grp, 0, sizeof(*grp));
        grp->is_pinned = TRUE;
        grp->pinned_idx = p;
        grp->is_mc_icon = dk->pinned[p].is_mc_icon;
        grp->is_subdock = dk->pinned[p].is_subdock;
        grp->is_separator = dk->pinned[p].is_separator;
        grp->subdock_id = dk->pinned[p].subdock_id;
        grp->rep_idx = -1;
        if (grp->is_subdock) {
            McSubDock *sd = find_subdock(dk, grp->subdock_id);
            rt_strncpy(grp->display_name, (sd && sd->name[0]) ? sd->name : dk->pinned[p].name,
                       sizeof(grp->display_name));
        } else {
            rt_strncpy(grp->display_name,
                       dk->pinned[p].x.label[0] ? dk->pinned[p].x.label : dk->pinned[p].name,
                       sizeof(grp->display_name));
        }
        rt_strncpy(grp->pin_path, dk->pinned[p].path, sizeof(grp->pin_path));
        if (grp->is_separator) {
            /* a name of its own, so the Dock can follow each one as it moves */
            char nb[12];
            int k, nth = 0;
            for (k = 0; k < p; k++) {
                if (dk->pinned[k].is_separator) nth++;
            }
            rt_fmt_u32(nb, (ULONG)nth);
            rt_strncpy(grp->pin_path, "SEPARATOR#", sizeof(grp->pin_path));
            rt_strcat_safe(grp->pin_path, nb, sizeof(grp->pin_path));
        }
        if (grp->is_mc_icon) {
            grp->is_active = dk->ops_open;
            grp->cx_running = dk->ops_open;
        }

        if (!grp->is_mc_icon && !grp->is_subdock && !grp->is_separator &&
            dk->cfg->dock_windows != MC_WINS_NONE) {
            for (i = 0; i < dk->wins.count; i++) {
                if (claimed[i]) continue;
                if (window_matches_pinned(&dk->wins.items[i], &dk->pinned[p]) ||
                    process_of_pinned(&dk->wins.items[i], &dk->pinned[p])) {
                    /* "never group": the pinned icon takes one window, the
                     * others get entries of their own below */
                    if (grp->count > 0) {
                        char wkey[64], wname[48];
                        build_group_key(&dk->wins.items[i], wkey, sizeof(wkey), wname, sizeof(wname));
                        if (group_rule(dk, wkey) == 0) continue;
                    }
                    claimed[i] = TRUE;
                    if (grp->rep_idx < 0) grp->rep_idx = i;
                    if (grp->count < MC_MAX_WINDOWS) {
                        grp->win_indices[grp->count++] = (UBYTE)i;
                    }
                    if (dk->wins.items[i].is_active) {
                        grp->is_active = TRUE;
                        grp->rep_idx = i;
                    }
                }
            }
            assign_group_broker(dk, grp);
        }
    }

    transient_start = dk->group_count;
    if (dk->cfg->dock_windows != MC_WINS_ALL) return;

    for (i = 0; i < dk->wins.count && dk->group_count < MC_MAX_DOCK_ITEMS; i++) {
        const McWindowEntry *e = &dk->wins.items[i];
        char key[64];
        char dname[48];
        int match = -1;
        BYTE rule;

        if (claimed[i]) continue;

        build_group_key(e, key, sizeof(key), dname, sizeof(dname));
        rule = group_rule(dk, key);
        if (rule == 0 || (rule < 0 && !dk->cfg->dock_group)) {
            McDockGroup *grp = &dk->groups[dk->group_count++];
            memset(grp, 0, sizeof(*grp));
            grp->rep_idx = i;
            grp->win_indices[0] = (UBYTE)i;
            grp->count = 1;
            grp->is_active = e->is_active;
            rt_strncpy(grp->display_name, e->title, sizeof(grp->display_name));
            assign_group_broker(dk, grp);
            continue;
        }

        for (g = transient_start; g < dk->group_count; g++) {
            if (rt_stricmp(dk->groups[g].key, key) == 0) {
                match = g;
                break;
            }
        }

        if (match < 0) {
            McDockGroup *grp = &dk->groups[dk->group_count++];
            memset(grp, 0, sizeof(*grp));
            grp->rep_idx = i;
            grp->win_indices[0] = (UBYTE)i;
            grp->count = 1;
            grp->is_active = e->is_active;
            rt_strncpy(grp->key, key, sizeof(grp->key));
            rt_strncpy(grp->display_name, dname, sizeof(grp->display_name));
            assign_group_broker(dk, grp);
        } else {
            McDockGroup *grp = &dk->groups[match];
            if (grp->count < MC_MAX_WINDOWS) {
                grp->win_indices[grp->count++] = (UBYTE)i;
            }
            if (e->is_active) {
                grp->is_active = TRUE;
                grp->rep_idx = i;
            }
            if (!grp->is_commodity) {
                assign_group_broker(dk, grp);
            }
        }
    }
}

static LONG obtain_pen(struct ColorMap *cm, UBYTE r, UBYTE g, UBYTE b, LONG fallback, BOOL *alloc_flag) {
    struct TagItem tags[3];
    LONG p;
    tags[0].ti_Tag = OBP_Precision; tags[0].ti_Data = PRECISION_IMAGE;
    tags[1].ti_Tag = OBP_FailIfBad; tags[1].ti_Data = FALSE;
    tags[2].ti_Tag = TAG_DONE;      tags[2].ti_Data = 0;

    p = ObtainBestPenA(cm,
                       (ULONG)r * 0x01010101UL,
                       (ULONG)g * 0x01010101UL,
                       (ULONG)b * 0x01010101UL,
                       tags);
    if (p >= 0) {
        *alloc_flag = TRUE;
        return p;
    }
    *alloc_flag = FALSE;
    return fallback;
}

static void alloc_dock_palette(McDock *dk) {
    struct ColorMap *cm = dk->scr->ViewPort.ColorMap;
    dk->pen_bg       = 0;
    dk->pen_shadow   = 1;
    dk->pen_shine    = 2;
    dk->pen_text     = 1;
    dk->pen_fill     = 3;
    dk->pen_filltext = 2;

    dk->dri = GetScreenDrawInfo(dk->scr);
    if (dk->dri && dk->dri->dri_NumPens > 0) {
        if (dk->dri->dri_NumPens > BACKGROUNDPEN) dk->pen_bg       = dk->dri->dri_Pens[BACKGROUNDPEN];
        if (dk->dri->dri_NumPens > SHADOWPEN)     dk->pen_shadow   = dk->dri->dri_Pens[SHADOWPEN];
        if (dk->dri->dri_NumPens > SHINEPEN)      dk->pen_shine    = dk->dri->dri_Pens[SHINEPEN];
        if (dk->dri->dri_NumPens > TEXTPEN)       dk->pen_text     = dk->dri->dri_Pens[TEXTPEN];
        if (dk->dri->dri_NumPens > FILLPEN)       dk->pen_fill     = dk->dri->dri_Pens[FILLPEN];
        if (dk->dri->dri_NumPens > FILLTEXTPEN)   dk->pen_filltext = dk->dri->dri_Pens[FILLTEXTPEN];
    }

    dk->pen_active     = obtain_pen(cm, dk->cfg->dot_act_r, dk->cfg->dot_act_g, dk->cfg->dot_act_b,
                                    dk->pen_fill, &dk->active_allocated);
    dk->pen_dot        = obtain_pen(cm, dk->cfg->dot_run_r, dk->cfg->dot_run_g, dk->cfg->dot_run_b,
                                    dk->pen_fill, &dk->dot_allocated);
    dk->pen_unpin      = obtain_pen(cm, 0xCC, 0x44, 0x44, dk->pen_fill, &dk->unpin_allocated);
    dk->pen_launch     = obtain_pen(cm, 0xF0, 0xA0, 0x20, dk->pen_fill, &dk->launch_allocated);
    dk->pen_label      = obtain_pen(cm, dk->cfg->dock_label_r, dk->cfg->dock_label_g, dk->cfg->dock_label_b,
                                    dk->pen_shine, &dk->label_pen_alloc);
    dk->pen_shadow_lbl = obtain_pen(cm, dk->cfg->dock_shadow_r, dk->cfg->dock_shadow_g, dk->cfg->dock_shadow_b,
                                    dk->pen_shadow, &dk->shadow_lbl_alloc);

    dk->pen_pv_bg     = dk->pen_bg;
    dk->pen_pv_text   = dk->pen_text;
    dk->pen_pv_hi     = dk->pen_fill;
    dk->pen_pv_hitext = dk->pen_filltext;
    if (dk->cfg->preview_custom_color) {
        const McConfig *c = dk->cfg;
        ULONG lum = ((ULONG)c->preview_hi_r * 3 + (ULONG)c->preview_hi_g * 6 + (ULONG)c->preview_hi_b) / 10;
        dk->pen_pv_bg   = obtain_pen(cm, c->preview_bg_r, c->preview_bg_g, c->preview_bg_b,
                                     dk->pen_bg, &dk->pv_bg_alloc);
        dk->pen_pv_text = obtain_pen(cm, c->preview_text_r, c->preview_text_g, c->preview_text_b,
                                     dk->pen_text, &dk->pv_text_alloc);
        dk->pen_pv_hi   = obtain_pen(cm, c->preview_hi_r, c->preview_hi_g, c->preview_hi_b,
                                     dk->pen_fill, &dk->pv_hi_alloc);
        dk->pen_pv_hitext = (lum > 128) ? dk->pen_shadow : dk->pen_shine;
    }
}

static void dock_touch(McDock *dk);

static void free_dock_palette(McDock *dk) {
    dock_touch(dk);
    if (dk->scr) {
        struct ColorMap *cm = dk->scr->ViewPort.ColorMap;
        if (dk->active_allocated && dk->pen_active >= 0)     { ReleasePen(cm, (ULONG)dk->pen_active); dk->active_allocated = FALSE; }
        if (dk->dot_allocated && dk->pen_dot >= 0)           { ReleasePen(cm, (ULONG)dk->pen_dot); dk->dot_allocated = FALSE; }
        if (dk->unpin_allocated && dk->pen_unpin >= 0)       { ReleasePen(cm, (ULONG)dk->pen_unpin); dk->unpin_allocated = FALSE; }
        if (dk->launch_allocated && dk->pen_launch >= 0)     { ReleasePen(cm, (ULONG)dk->pen_launch); dk->launch_allocated = FALSE; }
        if (dk->label_pen_alloc && dk->pen_label >= 0)       { ReleasePen(cm, (ULONG)dk->pen_label); dk->label_pen_alloc = FALSE; }
        if (dk->shadow_lbl_alloc && dk->pen_shadow_lbl >= 0) { ReleasePen(cm, (ULONG)dk->pen_shadow_lbl); dk->shadow_lbl_alloc = FALSE; }
        if (dk->pv_bg_alloc)   { ReleasePen(cm, dk->pen_pv_bg);   dk->pv_bg_alloc = FALSE; }
        if (dk->pv_text_alloc) { ReleasePen(cm, dk->pen_pv_text); dk->pv_text_alloc = FALSE; }
        if (dk->pv_hi_alloc)   { ReleasePen(cm, dk->pen_pv_hi);   dk->pv_hi_alloc = FALSE; }
        dplug_free_pens(&dk->plugs, cm);
        dk->ops_icon.pens_ok = FALSE;
    }
    if (dk->dri && dk->scr) {
        FreeScreenDrawInfo(dk->scr, dk->dri);
        dk->dri = NULL;
    }
}

static void free_wall_cache_fields(char *loaded_path, struct Screen **loaded_scr,
                                   UBYTE **src_rgb, UWORD *src_w, UWORD *src_h,
                                   UBYTE *avg_lum, struct BitMap **src_bm, BOOL *load_failed) {
    if (*src_rgb) {
        FreeVec(*src_rgb);
        *src_rgb = NULL;
    }
    if (*src_bm) {
        WaitBlit();
        FreeBitMap(*src_bm);
        *src_bm = NULL;
    }
    *src_w = 0;
    *src_h = 0;
    *avg_lum = 128;
    loaded_path[0] = '\0';
    *loaded_scr = NULL;
    *load_failed = FALSE;
}

static void free_wallpaper_cache(McDock *dk) {
    free_wall_cache_fields(dk->wall_loaded_path, &dk->wall_loaded_scr,
                           &dk->wall_src_rgb, &dk->wall_src_w, &dk->wall_src_h,
                           &dk->wall_avg_lum, &dk->wall_src_bm, &dk->wall_load_failed);
}

static void free_sub_wallpaper_cache(McDock *dk) {
    free_wall_cache_fields(dk->sub_wall_path, &dk->sub_wall_scr,
                           &dk->sub_wall_rgb, &dk->sub_wall_w, &dk->sub_wall_h,
                           &dk->sub_wall_avg_lum, &dk->sub_wall_bm, &dk->sub_wall_failed);
}

static void ensure_wallpaper_fields(struct Screen *scr, BOOL active, const char *img_path,
                                    char *loaded_path, ULONG path_cap, struct Screen **loaded_scr,
                                    UBYTE **src_rgb, UWORD *src_w, UWORD *src_h,
                                    UBYTE *avg_lum, struct BitMap **src_bm, BOOL *load_failed) {
    struct Process *me;
    APTR old_wp = NULL;
    Object *dto = NULL;
    struct BitMapHeader *bmh = NULL;
    struct BitMap *tmp_bm = NULL;
    UWORD bw, bh, tw, th, depth;
    BOOL rtg;

    if (!scr || !active || !img_path || !img_path[0]) {
        if (*src_rgb || *src_bm || loaded_path[0] || *load_failed) {
            free_wall_cache_fields(loaded_path, loaded_scr, src_rgb, src_w, src_h,
                                   avg_lum, src_bm, load_failed);
        }
        return;
    }
    if (*loaded_scr == scr &&
        rt_strcmp(loaded_path, img_path) == 0 &&
        (*src_rgb || *src_bm || *load_failed)) {
        return;
    }

    free_wall_cache_fields(loaded_path, loaded_scr, src_rgb, src_w, src_h,
                           avg_lum, src_bm, load_failed);
    rt_strncpy(loaded_path, img_path, path_cap);
    *loaded_scr = scr;

    if (!DataTypesBase) {
        DataTypesBase = OpenLibrary((CONST_STRPTR)"datatypes.library", 39);
    }
    if (!DataTypesBase) {
        *load_failed = TRUE;
        return;
    }

    me = (struct Process *)FindTask(NULL);
    if (me) {
        old_wp = me->pr_WindowPtr;
        me->pr_WindowPtr = (APTR)-1L;
    }

    rtg = gfx_is_rtg_truecolor(scr->RastPort.BitMap);
    {
        struct TagItem tags[7];
        tags[0].ti_Tag = DTA_SourceType;       tags[0].ti_Data = DTST_FILE;
        tags[1].ti_Tag = DTA_GroupID;          tags[1].ti_Data = GID_PICTURE;
        tags[2].ti_Tag = PDTA_Remap;           tags[2].ti_Data = TRUE;
        tags[3].ti_Tag = PDTA_Screen;          tags[3].ti_Data = (ULONG)scr;
        tags[4].ti_Tag = PDTA_UseFriendBitMap; tags[4].ti_Data = TRUE;
        tags[5].ti_Tag = PDTA_DestMode;        tags[5].ti_Data = rtg ? PMODE_V43 : 0;
        tags[6].ti_Tag = TAG_DONE;             tags[6].ti_Data = 0;
        dto = NewDTObjectA((APTR)img_path, tags);
        if (!dto && rtg) {
            tags[5].ti_Tag = TAG_DONE; tags[5].ti_Data = 0;
            dto = NewDTObjectA((APTR)img_path, tags);
        }
    }

    if (dto) {
        struct gpLayout gpl;
        struct TagItem gtags[4];
        gpl.MethodID = DTM_PROCLAYOUT;
        gpl.gpl_GInfo = NULL;
        gpl.gpl_Initial = 1;
        DoDTMethodA(dto, NULL, NULL, (Msg)&gpl);

        gtags[0].ti_Tag = PDTA_BitMapHeader; gtags[0].ti_Data = (ULONG)&bmh;
        gtags[1].ti_Tag = PDTA_DestBitMap;   gtags[1].ti_Data = (ULONG)&tmp_bm;
        gtags[2].ti_Tag = TAG_DONE;          gtags[2].ti_Data = 0;
        GetDTAttrsA(dto, gtags);
        if (!tmp_bm) {
            gtags[1].ti_Tag = PDTA_BitMap; gtags[1].ti_Data = (ULONG)&tmp_bm;
            GetDTAttrsA(dto, gtags);
        }

        if (bmh && tmp_bm && bmh->bmh_Width > 0 && bmh->bmh_Height > 0) {
            bw = bmh->bmh_Width;
            bh = bmh->bmh_Height;
            tw = (bw > 640) ? 640 : bw;
            th = (bh > 256) ? 256 : bh;
            if (tw < 4) tw = 4;
            if (th < 4) th = 4;

            depth = (UWORD)GetBitMapAttr(scr->RastPort.BitMap, BMA_DEPTH);
            if (depth == 0 || depth > 32) depth = scr->RastPort.BitMap->Depth;

            {
                struct BitMap *scaled = AllocBitMap(tw, th, depth, BMF_MINPLANES | BMF_CLEAR,
                                                    scr->RastPort.BitMap);
                if (scaled) {
                    gfx_scale_bitmap(tmp_bm, bw, bh, scaled, tw, th);
                    if (rtg) {
                        ULONG sz = (ULONG)tw * (ULONG)th * 3UL;
                        UBYTE *rgb = (UBYTE *)AllocVec(sz, MEMF_PUBLIC);
                        if (rgb) {
                            struct RastPort trp;
                            ULONG lum_sum = 0;
                            ULONG px = (ULONG)tw * (ULONG)th;
                            ULONG k;
                            InitRastPort(&trp);
                            trp.BitMap = scaled;
                            gfx_read_rgb(rgb, (UWORD)((ULONG)tw * 3UL), &trp, 0, 0, tw, th);
                            for (k = 0; k < px; k++) {
                                const UBYTE *p = rgb + k * 3UL;
                                lum_sum += ((ULONG)p[0] * 77UL + (ULONG)p[1] * 150UL + (ULONG)p[2] * 29UL) >> 8;
                            }
                            *src_rgb = rgb;
                            *src_w = tw;
                            *src_h = th;
                            *avg_lum = (UBYTE)(lum_sum / px);
                        }
                        WaitBlit();
                        FreeBitMap(scaled);
                    } else {
                        *src_bm = scaled;
                        *src_w = tw;
                        *src_h = th;
                        *avg_lum = 128;
                    }
                }
            }
        }
        DisposeDTObject(dto);
    }

    if (me) me->pr_WindowPtr = old_wp;
    if (!(*src_rgb) && !(*src_bm)) {
        *load_failed = TRUE;
    }
}

static void free_sep_image(McDock *dk) {
    if (dk->sep_argb) FreeVec(dk->sep_argb);
    dk->sep_argb = NULL;
    dk->sep_loaded_path[0] = '\0';
}

/* Reads the user's separator picture once, the same way a wallpaper is read. The colour
 * of its top left pixel counts as see-through. */
static void ensure_sep_image(McDock *dk) {
    const char *path = dk->cfg->dock_sep_image;
    struct Process *me = (struct Process *)FindTask(NULL);
    struct Screen *scr = dk->scr;
    struct BitMapHeader *bmh = NULL;
    struct BitMap *pic = NULL;
    APTR old_wp;
    Object *dto;

    if (dk->cfg->dock_sep_style != MC_SEP_IMAGE || !scr || !path[0]) return;
    if (!gfx_is_rtg_truecolor(scr->RastPort.BitMap)) return;
    if (rt_strcmp(dk->sep_loaded_path, path) == 0) return; /* loaded, or failed before */
    free_sep_image(dk);
    rt_strncpy(dk->sep_loaded_path, path, sizeof(dk->sep_loaded_path));
    if (!DataTypesBase) DataTypesBase = OpenLibrary((CONST_STRPTR)"datatypes.library", 39);
    if (!DataTypesBase) return;

    old_wp = me->pr_WindowPtr;
    me->pr_WindowPtr = (APTR)-1L;
    {
        struct TagItem tags[7];
        tags[0].ti_Tag = DTA_SourceType;       tags[0].ti_Data = DTST_FILE;
        tags[1].ti_Tag = DTA_GroupID;          tags[1].ti_Data = GID_PICTURE;
        tags[2].ti_Tag = PDTA_Remap;           tags[2].ti_Data = TRUE;
        tags[3].ti_Tag = PDTA_Screen;          tags[3].ti_Data = (ULONG)scr;
        tags[4].ti_Tag = PDTA_UseFriendBitMap; tags[4].ti_Data = TRUE;
        tags[5].ti_Tag = PDTA_DestMode;        tags[5].ti_Data = PMODE_V43;
        tags[6].ti_Tag = TAG_DONE;             tags[6].ti_Data = 0;
        dto = NewDTObjectA((APTR)path, tags);
    }
    if (dto) {
        struct gpLayout gpl;
        struct TagItem gtags[3];
        gpl.MethodID = DTM_PROCLAYOUT;
        gpl.gpl_GInfo = NULL;
        gpl.gpl_Initial = 1;
        DoDTMethodA(dto, NULL, NULL, (Msg)&gpl);
        gtags[0].ti_Tag = PDTA_BitMapHeader; gtags[0].ti_Data = (ULONG)&bmh;
        gtags[1].ti_Tag = PDTA_DestBitMap;   gtags[1].ti_Data = (ULONG)&pic;
        gtags[2].ti_Tag = TAG_DONE;          gtags[2].ti_Data = 0;
        GetDTAttrsA(dto, gtags);
        if (!pic) {
            gtags[1].ti_Tag = PDTA_BitMap; gtags[1].ti_Data = (ULONG)&pic;
            GetDTAttrsA(dto, gtags);
        }
        if (bmh && pic && bmh->bmh_Width > 0 && bmh->bmh_Height > 0 &&
            bmh->bmh_Width <= 512 && bmh->bmh_Height <= 512) {
            UWORD w = bmh->bmh_Width, h = bmh->bmh_Height;
            struct BitMap *copy = AllocBitMap(w, h, GetBitMapAttr(scr->RastPort.BitMap, BMA_DEPTH),
                                              BMF_MINPLANES | BMF_CLEAR, scr->RastPort.BitMap);
            UBYTE *argb = (UBYTE *)AllocVec((ULONG)w * h * 4UL, MEMF_PUBLIC);
            UBYTE *rgb = (UBYTE *)AllocVec((ULONG)w * h * 3UL, MEMF_PUBLIC);
            if (copy && argb && rgb) {
                struct RastPort trp;
                ULONG k;
                gfx_scale_bitmap(pic, w, h, copy, w, h);
                InitRastPort(&trp);
                trp.BitMap = copy;
                gfx_read_rgb(rgb, (UWORD)(w * 3), &trp, 0, 0, w, h);
                for (k = 0; k < (ULONG)w * h; k++) {
                    const UBYTE *p = rgb + k * 3;
                    argb[k * 4] = (p[0] == rgb[0] && p[1] == rgb[1] && p[2] == rgb[2]) ? 0 : 255;
                    argb[k * 4 + 1] = p[0];
                    argb[k * 4 + 2] = p[1];
                    argb[k * 4 + 3] = p[2];
                }
                dk->sep_argb = argb;
                dk->sep_w = w;
                dk->sep_h = h;
                argb = NULL;
            }
            if (argb) FreeVec(argb);
            if (rgb) FreeVec(rgb);
            if (copy) { WaitBlit(); FreeBitMap(copy); }
        }
        DisposeDTObject(dto);
    }
    me->pr_WindowPtr = old_wp;
}

static void free_skin(McDock *dk) {
    if (dk->skin_argb) FreeVec(dk->skin_argb);
    dk->skin_argb = NULL;
    if (dk->skin_strip) FreeVec(dk->skin_strip);
    dk->skin_strip = NULL;
    dk->skin_path[0] = '\0';
}

/* The skin is one picture in three equal parts: the left end, the middle that is
 * repeated as often as needed, and the right end. */
static void ensure_skin(McDock *dk) {
    const char *path = dk->cfg->dock_bg_image;
    ULONG k, n, lum = 0, count = 0;

    if (dk->cfg->dock_bg_mode != MC_BG_SKIN || !path[0]) {
        if (dk->skin_path[0]) free_skin(dk);
        return;
    }
    if (!dk->scr || !gfx_is_rtg_truecolor(dk->scr->RastPort.BitMap)) return;
    if (rt_strcmp(dk->skin_path, path) == 0) return;   /* loaded, or failed before */
    free_skin(dk);
    rt_strncpy(dk->skin_path, path, sizeof(dk->skin_path));
    dk->skin_argb = icon_read_picture(path, dk->scr, &dk->skin_w, &dk->skin_h);
    if (!dk->skin_argb) return;
    if (dk->skin_w < 3) {
        FreeVec(dk->skin_argb);
        dk->skin_argb = NULL;
        return;
    }
    n = (ULONG)dk->skin_w * dk->skin_h;
    for (k = 0; k < n; k++) {
        const UBYTE *p = dk->skin_argb + k * 4;
        if (p[0] < 128) continue;
        lum += ((ULONG)p[1] * 77UL + (ULONG)p[2] * 150UL + (ULONG)p[3] * 29UL) >> 8;
        count++;
    }
    dk->skin_lum = (UBYTE)(count ? lum / count : 200);
}

static void ensure_wallpaper_loaded(McDock *dk) {
    ensure_skin(dk);
    ensure_sep_image(dk);
    ensure_wallpaper_fields(dk->scr, (dk->cfg->dock_bg_mode == MC_BG_WALLPAPER),
                            dk->cfg->dock_bg_image,
                            dk->wall_loaded_path, sizeof(dk->wall_loaded_path), &dk->wall_loaded_scr,
                            &dk->wall_src_rgb, &dk->wall_src_w, &dk->wall_src_h,
                            &dk->wall_avg_lum, &dk->wall_src_bm, &dk->wall_load_failed);
}

static void ensure_sub_wallpaper_loaded(McDock *dk, const McSubDock *sd) {
    ensure_wallpaper_fields(dk->scr, (sd && sd->bg_mode == MC_SUBBG_WALLPAPER),
                            sd ? sd->bg_image : "",
                            dk->sub_wall_path, sizeof(dk->sub_wall_path), &dk->sub_wall_scr,
                            &dk->sub_wall_rgb, &dk->sub_wall_w, &dk->sub_wall_h,
                            &dk->sub_wall_avg_lum, &dk->sub_wall_bm, &dk->sub_wall_failed);
}

typedef struct McBgParams {
    UBYTE eff_mode;
    UBYTE frame_style;
    UBYTE tint_r;
    UBYTE tint_g;
    UBYTE tint_b;
    UBYTE opacity;
    const UBYTE *wall_rgb;
    UWORD wall_w;
    UWORD wall_h;
    UBYTE wall_avg_lum;
    struct BitMap *wall_bm;
    const UBYTE *skin_argb;
    UWORD skin_w, skin_h;
    UBYTE skin_lum;
    const UBYTE *bg_raw_rgb;
    WORD bg_w;
    WORD bg_h;
    BOOL bg_valid;
} McBgParams;

static UBYTE effective_bg_mode(const McDock *dk) {
    UBYTE m = dk->cfg->dock_bg_mode;
    BOOL rtg = (dk->scr && gfx_is_rtg_truecolor(dk->scr->RastPort.BitMap));
    if (m == MC_BG_WALLPAPER) {
        if (dk->cfg->dock_bg_image[0] &&
            ((rtg && dk->wall_src_rgb) || (!rtg && dk->wall_src_bm))) {
            return MC_BG_WALLPAPER;
        }
        m = MC_BG_AUTO;
    }
    if (m == MC_BG_SKIN) {
        if (rtg && dk->skin_argb && dk->cfg->dock_pos == MC_DOCK_BOTTOM &&
            dk->cfg->dock_style == MC_DOCK_MACOS) {
            return MC_BG_SKIN;
        }
        m = MC_BG_AUTO;
    }
    if (m == MC_BG_AUTO) {
        return rtg ? MC_BG_TRANSPARENT : MC_BG_GRAY;
    }
    if ((m == MC_BG_TRANSPARENT || m == MC_BG_CUSTOM) && !rtg) {
        return MC_BG_GRAY;
    }
    return m;
}

static BOOL uses_rtg_rgb_compositor(const McDock *dk) {
    if (!dk->scr || !gfx_is_rtg_truecolor(dk->scr->RastPort.BitMap)) return FALSE;
    return TRUE;
}

static void resolve_tint_for_mode(const McDock *dk, UBYTE m, UBYTE cfg_r, UBYTE cfg_g, UBYTE cfg_b,
                                  UBYTE cfg_op, UBYTE *r, UBYTE *g, UBYTE *b, UBYTE *opacity) {
    if (m == MC_BG_GRAY) {
        if (dk->scr && dk->scr->ViewPort.ColorMap) {
            ULONG rgb[3];
            GetRGB32(dk->scr->ViewPort.ColorMap, dk->pen_bg, 1, rgb);
            *r = (UBYTE)(rgb[0] >> 24);
            *g = (UBYTE)(rgb[1] >> 24);
            *b = (UBYTE)(rgb[2] >> 24);
        } else {
            *r = 170; *g = 170; *b = 170;
        }
        *opacity = 100;
    } else if (m == MC_BG_DARK) {
        *r = 34; *g = 38; *b = 46;
        *opacity = 92;
    } else {
        *r = cfg_r;
        *g = cfg_g;
        *b = cfg_b;
        *opacity = cfg_op;
    }
}

static void resolve_dock_bg_params(const McDock *dk, McBgParams *out) {
    memset(out, 0, sizeof(*out));
    out->eff_mode = effective_bg_mode(dk);
    out->frame_style = dk->cfg->dock_frame_style;
    resolve_tint_for_mode(dk, out->eff_mode, dk->cfg->dock_bg_r, dk->cfg->dock_bg_g,
                          dk->cfg->dock_bg_b, dk->cfg->dock_bg_opacity,
                          &out->tint_r, &out->tint_g, &out->tint_b, &out->opacity);
    out->wall_rgb = dk->wall_src_rgb;
    out->wall_w = dk->wall_src_w;
    out->wall_h = dk->wall_src_h;
    out->wall_avg_lum = dk->wall_avg_lum;
    out->wall_bm = dk->wall_src_bm;
    out->skin_argb = dk->skin_argb;
    out->skin_w = dk->skin_w;
    out->skin_h = dk->skin_h;
    out->skin_lum = dk->skin_lum;
    out->bg_raw_rgb = dk->bg_raw_rgb;
    out->bg_w = dk->bg_w;
    out->bg_h = dk->bg_h;
    out->bg_valid = dk->bg_valid;
}

static void resolve_subdock_bg_params(McDock *dk, const McSubDock *sd, McBgParams *out) {
    BOOL rtg = uses_rtg_rgb_compositor(dk);
    if (!sd || sd->bg_mode == MC_SUBBG_INHERIT) {
        resolve_dock_bg_params(dk, out);
        /* a skin is the shape of the Dock, not of its popups */
        if (out->eff_mode == MC_BG_SKIN) out->eff_mode = MC_BG_TRANSPARENT;
    } else {
        UBYTE m = MC_BG_TRANSPARENT;
        memset(out, 0, sizeof(*out));
        if (sd->bg_mode == MC_SUBBG_WALLPAPER) {
            ensure_sub_wallpaper_loaded(dk, sd);
            if (sd->bg_image[0] && ((rtg && dk->sub_wall_rgb) || (!rtg && dk->sub_wall_bm))) {
                m = MC_BG_WALLPAPER;
            } else {
                m = rtg ? MC_BG_TRANSPARENT : MC_BG_GRAY;
            }
        } else if (sd->bg_mode == MC_SUBBG_TRANSPARENT) {
            m = rtg ? MC_BG_TRANSPARENT : MC_BG_GRAY;
        } else if (sd->bg_mode == MC_SUBBG_GRAY) {
            m = MC_BG_GRAY;
        } else if (sd->bg_mode == MC_SUBBG_DARK) {
            m = MC_BG_DARK;
        } else if (sd->bg_mode == MC_SUBBG_CUSTOM) {
            m = rtg ? MC_BG_CUSTOM : MC_BG_GRAY;
        }
        out->eff_mode = m;
        out->frame_style = dk->cfg->dock_frame_style;
        resolve_tint_for_mode(dk, m, sd->bg_r, sd->bg_g, sd->bg_b, sd->bg_opacity,
                              &out->tint_r, &out->tint_g, &out->tint_b, &out->opacity);
        out->wall_rgb = dk->sub_wall_rgb;
        out->wall_w = dk->sub_wall_w;
        out->wall_h = dk->sub_wall_h;
        out->wall_avg_lum = dk->sub_wall_avg_lum;
        out->wall_bm = dk->sub_wall_bm;
    }
    out->bg_raw_rgb = dk->sub_bg_raw_rgb;
    out->bg_w = dk->sub_bg_w;
    out->bg_h = dk->sub_bg_h;
    out->bg_valid = dk->sub_bg_valid;
}

static BOOL text_should_be_light_p(const McDock *dk, const McBgParams *p) {
    ULONG lum;
    if (!uses_rtg_rgb_compositor(dk)) return FALSE;
    if (p->eff_mode == MC_BG_GRAY) {
        lum = ((ULONG)p->tint_r * 77UL + (ULONG)p->tint_g * 150UL + (ULONG)p->tint_b * 29UL) >> 8;
        return (lum < 120UL);
    }
    if (p->eff_mode == MC_BG_WALLPAPER) {
        ULONG tlum = ((ULONG)p->tint_r * 77UL + (ULONG)p->tint_g * 150UL + (ULONG)p->tint_b * 29UL) >> 8;
        ULONG eff = ((ULONG)p->wall_avg_lum * (100UL - (ULONG)p->opacity) + tlum * (ULONG)p->opacity) / 100UL;
        return (eff < 140UL);
    }
    if (p->eff_mode == MC_BG_SKIN) return (BOOL)(p->skin_lum < 140);
    if (p->opacity < 25) return TRUE;
    lum = ((ULONG)p->tint_r * 77UL + (ULONG)p->tint_g * 150UL + (ULONG)p->tint_b * 29UL) >> 8;
    return (lum < 135UL);
}

static void capture_bg_rect_into(McDock *dk, WORD x, WORD y, WORD w, WORD h,
                                 UBYTE **raw_rgb, ULONG *raw_cap,
                                 WORD *out_x, WORD *out_y, WORD *out_w, WORD *out_h, BOOL *valid) {
    struct RastPort srp;
    ULONG needed;
    *valid = FALSE;
    if (!dk->scr || w <= 0 || h <= 0) return;
    if (x < 0 || y < 0 || x + w > dk->scr->Width || y + h > dk->scr->Height) return;
    if (!gfx_is_rtg_truecolor(dk->scr->RastPort.BitMap)) return;

    needed = (ULONG)w * (ULONG)h * 3UL;
    if (needed > *raw_cap) {
        if (*raw_rgb) FreeVec(*raw_rgb);
        *raw_rgb = (UBYTE *)AllocVec(needed, MEMF_PUBLIC);
        *raw_cap = *raw_rgb ? needed : 0;
    }
    if (!*raw_rgb) return;

    InitRastPort(&srp);
    srp.BitMap = dk->scr->RastPort.BitMap;
    gfx_read_rgb(*raw_rgb, (UWORD)((ULONG)w * 3UL), &srp,
                 (UWORD)x, (UWORD)y, (UWORD)w, (UWORD)h);
    *out_x = x; *out_y = y; *out_w = w; *out_h = h;
    *valid = TRUE;
}

static void dock_touch(McDock *dk);

static void capture_bg_rect(McDock *dk, WORD x, WORD y, WORD w, WORD h) {
    dock_touch(dk);
    capture_bg_rect_into(dk, x, y, w, h, &dk->bg_raw_rgb, &dk->bg_raw_cap,
                         &dk->bg_x, &dk->bg_y, &dk->bg_w, &dk->bg_h, &dk->bg_valid);
}

static void ensure_work_rgb(McDock *dk, WORD w, WORD h) {
    ULONG needed = (ULONG)w * (ULONG)h * 3UL;
    if (needed > dk->work_rgb_cap) {
        if (dk->work_rgb) FreeVec(dk->work_rgb);
        dk->work_rgb = (UBYTE *)AllocVec(needed, MEMF_PUBLIC);
        dk->work_rgb_cap = dk->work_rgb ? needed : 0;
    }
}

/* The tint over every value a colour can have: two table look-ups less than a
 * multiplication and a division for each pixel. */
static UBYTE g_tint[3][256];

static void make_tint(const McBgParams *bp, ULONG a) {
    ULONG inv_a = 255UL - a, v;

    for (v = 0; v < 256; v++) {
        g_tint[0][v] = (UBYTE)rt_div255((ULONG)bp->tint_r * a + v * inv_a);
        g_tint[1][v] = (UBYTE)rt_div255((ULONG)bp->tint_g * a + v * inv_a);
        g_tint[2][v] = (UBYTE)rt_div255((ULONG)bp->tint_b * a + v * inv_a);
    }
}

static void render_wallpaper_cover_into_work_p(McDock *dk, const McBgParams *bp, WORD W, WORD H) {
    UWORD sw = bp->wall_w;
    UWORD sh = bp->wall_h;
    ULONG a = ((ULONG)bp->opacity * 255UL) / 100UL;
    ULONG src_x0 = 0, src_y0 = 0, crop_w = sw, crop_h = sh;
    WORD x, y;

    if (!bp->wall_rgb || sw == 0 || sh == 0) return;

    /* Aspect-preserving center-crop ("cover") */
    if ((ULONG)sw * (ULONG)H > (ULONG)W * (ULONG)sh) {
        crop_w = ((ULONG)W * (ULONG)sh) / (ULONG)H;
        if (crop_w < 1) crop_w = 1;
        if (crop_w > sw) crop_w = sw;
        src_x0 = (sw - crop_w) / 2;
    } else {
        crop_h = ((ULONG)H * (ULONG)sw) / (ULONG)W;
        if (crop_h < 1) crop_h = 1;
        if (crop_h > sh) crop_h = sh;
        src_y0 = (sh - crop_h) / 2;
    }

    make_tint(bp, a);
    for (y = 0; y < H; y++) {
        ULONG step = crop_w / (ULONG)W, rest = crop_w % (ULONG)W, err = 0;
        UWORD sy = (UWORD)(src_y0 + ((ULONG)y * crop_h) / (ULONG)H);
        const UBYTE *srow = bp->wall_rgb + (ULONG)sy * (ULONG)sw * 3UL;
        UBYTE *drow = dk->work_rgb + (ULONG)y * (ULONG)W * 3UL;
        const UBYTE *sp = srow + src_x0 * 3UL;
        step *= 3UL;
        for (x = 0; x < W; x++) {
            if (a == 0) {
                drow[0] = sp[0]; drow[1] = sp[1]; drow[2] = sp[2];
            } else {
                drow[0] = g_tint[0][sp[0]];
                drow[1] = g_tint[1][sp[1]];
                drow[2] = g_tint[2][sp[2]];
            }
            drow += 3;
            sp += step;     /* x * crop_w / W, without dividing for each pixel */
            err += rest;
            if (err >= (ULONG)W) { err -= (ULONG)W; sp += 3; }
        }
    }
}

static ULONG isqrt_u32(ULONG n) {
    ULONG x = n;
    ULONG c = 0;
    ULONG d = 1UL << 30;
    while (d > n) d >>= 2;
    while (d != 0) {
        if (x >= c + d) {
            x -= c + d;
            c = (c >> 1) + d;
        } else {
            c >>= 1;
        }
        d >>= 2;
    }
    return c;
}

static void blend_px_rgb(UBYTE *dp, UBYTE r, UBYTE g, UBYTE b, ULONG alpha) {
    ULONG inv = 255UL - alpha;
    dp[0] = (UBYTE)rt_div255((ULONG)r * alpha + (ULONG)dp[0] * inv);
    dp[1] = (UBYTE)rt_div255((ULONG)g * alpha + (ULONG)dp[1] * inv);
    dp[2] = (UBYTE)rt_div255((ULONG)b * alpha + (ULONG)dp[2] * inv);
}

static void apply_frame_and_corners_p(McDock *dk, const McBgParams *bp, WORD W, WORD H) {
    UBYTE style = bp->frame_style;
    BOOL have_bg = (bp->bg_valid && bp->bg_raw_rgb && bp->bg_w == W && bp->bg_h == H);
    WORD R = 0;
    WORD x, y, in_x0, in_x1;
    LONG r_fp;

    if (style == MC_FRAME_MACOS) R = 12;
    else if (style == MC_FRAME_ROUND_3D) R = 7;
    else if (style == MC_FRAME_NONE) R = 10;

    if (R > 0) {
        WORD max_r = ((W < H ? W : H) - 4) / 2;
        if (R > max_r) R = (max_r > 2) ? max_r : 0;
    }

    r_fp = (LONG)R * 16L - 8L;

    if (R == 0) {
        /* Sharp rectangular Amiga frame styles */
        if (style == MC_FRAME_NONE) return;
        for (x = 0; x < W; x++) {
            UBYTE *top = dk->work_rgb + (ULONG)x * 3UL;
            UBYTE *bot = dk->work_rgb + ((ULONG)(H - 1) * (ULONG)W + (ULONG)x) * 3UL;
            if (style == MC_FRAME_MUI_DBL) {
                blend_px_rgb(top, 16, 20, 28, 200);
                blend_px_rgb(bot, 16, 20, 28, 200);
            } else {
                blend_px_rgb(top, 255, 255, 255, 190);
                blend_px_rgb(bot, 16, 20, 28, 200);
            }
        }
        for (y = 0; y < H; y++) {
            UBYTE *lft = dk->work_rgb + (ULONG)y * (ULONG)W * 3UL;
            UBYTE *rgt = dk->work_rgb + ((ULONG)y * (ULONG)W + (ULONG)(W - 1)) * 3UL;
            if (style == MC_FRAME_MUI_DBL) {
                blend_px_rgb(lft, 16, 20, 28, 200);
                blend_px_rgb(rgt, 16, 20, 28, 200);
            } else {
                blend_px_rgb(lft, 255, 255, 255, 190);
                blend_px_rgb(rgt, 16, 20, 28, 200);
            }
        }
        if (style == MC_FRAME_MUI_DBL && W > 8 && H > 8) {
            for (x = 1; x < W - 1; x++) {
                blend_px_rgb(dk->work_rgb + ((ULONG)W + (ULONG)x) * 3UL, 255, 255, 255, 180);
                blend_px_rgb(dk->work_rgb + ((ULONG)(H - 2) * (ULONG)W + (ULONG)x) * 3UL, 24, 28, 36, 180);
            }
            for (y = 1; y < H - 1; y++) {
                blend_px_rgb(dk->work_rgb + ((ULONG)y * (ULONG)W + 1UL) * 3UL, 255, 255, 255, 180);
                blend_px_rgb(dk->work_rgb + ((ULONG)y * (ULONG)W + (ULONG)(W - 2)) * 3UL, 24, 28, 36, 180);
            }
            for (x = 3; x < W - 3; x++) {
                blend_px_rgb(dk->work_rgb + (3UL * (ULONG)W + (ULONG)x) * 3UL, 24, 28, 36, 140);
                blend_px_rgb(dk->work_rgb + ((ULONG)(H - 4) * (ULONG)W + (ULONG)x) * 3UL, 255, 255, 255, 130);
            }
            for (y = 3; y < H - 3; y++) {
                blend_px_rgb(dk->work_rgb + ((ULONG)y * (ULONG)W + 3UL) * 3UL, 24, 28, 36, 140);
                blend_px_rgb(dk->work_rgb + ((ULONG)y * (ULONG)W + (ULONG)(W - 4)) * 3UL, 255, 255, 255, 130);
            }
        }
        return;
    }

    /* nothing changes between these two columns, except in the rows of the rim */
    in_x0 = (WORD)(R > 2 ? R : 2);
    in_x1 = (WORD)(W - in_x0);

    /* Rounded corners + border rim with sub-pixel anti-aliasing */
    for (y = 0; y < H; y++) {
        BOOL in_top = (y < R);
        BOOL in_bot = (y >= H - R);
        BOOL in_y_band = (in_top || in_bot);
        LONG ry = in_top ? ((LONG)y * 16L + 8L - (LONG)R * 16L)
                         : ((LONG)y * 16L + 8L - (LONG)(H - R) * 16L);
        UBYTE *drow = dk->work_rgb + (ULONG)y * (ULONG)W * 3UL;
        const UBYTE *brow = have_bg ? (bp->bg_raw_rgb + (ULONG)y * (ULONG)W * 3UL) : NULL;

        for (x = 0; x < W; x++) {
            BOOL in_lft, in_rgt;
            UBYTE *dp;

            if (x == in_x0 && x < in_x1 && y >= 2 && y < H - 2) x = in_x1;
            in_lft = (x < R);
            in_rgt = (x >= W - R);
            dp = drow + (ULONG)x * 3UL;

            if (in_y_band && (in_lft || in_rgt)) {
                LONG rx = in_lft ? ((LONG)x * 16L + 8L - (LONG)R * 16L)
                                 : ((LONG)x * 16L + 8L - (LONG)(W - R) * 16L);
                ULONG d2 = (ULONG)(rx * rx + ry * ry);
                LONG dist_fp = (LONG)isqrt_u32(d2);
                LONG edge_fp = r_fp - dist_fp;

                if (edge_fp <= -8L) {
                    if (brow) {
                        const UBYTE *bp_px = brow + (ULONG)x * 3UL;
                        dp[0] = bp_px[0]; dp[1] = bp_px[1]; dp[2] = bp_px[2];
                    } else {
                        dp[0] = 0; dp[1] = 0; dp[2] = 0;
                    }
                    continue;
                }

                if (style == MC_FRAME_MACOS) {
                    if (edge_fp < 16L) {
                        blend_px_rgb(dp, 18, 22, 30, 105);
                    } else if (edge_fp < 32L) {
                        blend_px_rgb(dp, 255, 255, 255, in_top ? 115 : 65);
                    }
                } else if (style == MC_FRAME_ROUND_3D) {
                    BOOL tl = (rx <= 0 && ry <= 0) || (in_top && rx + ry <= 0);
                    if (edge_fp < 16L) {
                        blend_px_rgb(dp, 16, 20, 28, 195);
                    } else if (edge_fp < 34L) {
                        if (tl) blend_px_rgb(dp, 255, 255, 255, 175);
                        else    blend_px_rgb(dp, 20, 24, 32, 160);
                    }
                }

                if (edge_fp < 8L) {
                    ULONG cov = (ULONG)((edge_fp + 8L) * 255L) / 16UL;
                    if (brow) {
                        const UBYTE *bp_px = brow + (ULONG)x * 3UL;
                        ULONG inv = 255UL - cov;
                        dp[0] = (UBYTE)rt_div255((ULONG)dp[0] * cov + (ULONG)bp_px[0] * inv);
                        dp[1] = (UBYTE)rt_div255((ULONG)dp[1] * cov + (ULONG)bp_px[1] * inv);
                        dp[2] = (UBYTE)rt_div255((ULONG)dp[2] * cov + (ULONG)bp_px[2] * inv);
                    }
                }
            } else if (style != MC_FRAME_NONE) {
                WORD dt = y;
                WORD db = (WORD)(H - 1 - y);
                WORD dl = x;
                WORD dr = (WORD)(W - 1 - x);
                WORD dm = dt;
                if (db < dm) dm = db;
                if (dl < dm) dm = dl;
                if (dr < dm) dm = dr;

                if (style == MC_FRAME_MACOS) {
                    if (dm == 0) {
                        blend_px_rgb(dp, 18, 22, 30, 105);
                    } else if (dm == 1) {
                        blend_px_rgb(dp, 255, 255, 255, (dt == 1) ? 115 : 65);
                    }
                } else if (style == MC_FRAME_ROUND_3D) {
                    if (dm == 0) {
                        blend_px_rgb(dp, 16, 20, 28, 195);
                    } else if (dm == 1) {
                        if (dt == 1 || dl == 1) blend_px_rgb(dp, 255, 255, 255, 175);
                        else                    blend_px_rgb(dp, 20, 24, 32, 160);
                    }
                }
            }
        }
    }
}

/* What the pixels sx0..sx1 of the skin add to a pixel in row y of a Dock H high:
 * the colours, already multiplied, and how much of what is behind stays. */
static void skin_px(const McBgParams *bp, ULONG sx0, ULONG sx1, ULONG y, ULONG H, UWORD *out) {
    ULONG sw = bp->skin_w, sh = bp->skin_h;
    ULONG sy0 = y * sh / H, sy1 = (y + 1) * sh / H;
    ULONG r = 0, g = 0, b = 0, a = 0, n, sx, sy;

    if (sx1 <= sx0) sx1 = sx0 + 1;
    if (sy1 <= sy0) sy1 = sy0 + 1;
    n = (sx1 - sx0) * (sy1 - sy0);
    for (sy = sy0; sy < sy1; sy++) {
        const UBYTE *s = bp->skin_argb + (sy * sw + sx0) * 4UL;
        for (sx = sx0; sx < sx1; sx++, s += 4) {
            ULONG sa = s[0];
            a += sa;
            r += s[1] * sa;
            g += s[2] * sa;
            b += s[3] * sa;
        }
    }
    out[0] = (UWORD)(r / n);
    out[1] = (UWORD)(g / n);
    out[2] = (UWORD)(b / n);
    out[3] = (UWORD)(255UL - a / n);
}

/* Column c of the skin at the height of the Dock: its left end, the middle, the right end. */
static void skin_col(const McBgParams *bp, ULONG c, ULONG cap_d, ULONG mid_d, ULONG y, ULONG H, UWORD *out) {
    ULONG sw = bp->skin_w, cap = sw / 3, mid = sw - 2 * cap;
    ULONG base = 0, at = c, from = cap, to = cap_d;

    if (c >= cap_d + mid_d) { base = sw - cap; at = c - cap_d - mid_d; }
    else if (c >= cap_d) { base = cap; at = c - cap_d; from = mid; to = mid_d; }
    skin_px(bp, base + at * from / to, base + (at + 1) * from / to, y, H, out);
}

/* The skin over what is behind the Dock: its ends at the ends, its middle tiled in
 * between, all scaled to the height of the Dock. The scaled skin is kept, for the Dock
 * is drawn many times at the same height. */
static void render_skin_into_work(McDock *dk, const McBgParams *bp, WORD W, WORD H) {
    ULONG sw = bp->skin_w, sh = bp->skin_h;
    ULONG cap = sw / 3, mid = sw - 2 * cap;
    LONG cap_d = (LONG)(cap * (ULONG)H / sh), mid_d = (LONG)(mid * (ULONG)H / sh);
    LONG cols, c;
    WORD x, y;

    if (cap_d < 1) cap_d = 1;
    if (mid_d < 1) mid_d = 1;
    if (2 * cap_d > W) cap_d = W / 2;
    if (cap_d < 1) return;
    cols = 2 * cap_d + mid_d;

    if (dk->skin_strip && (dk->strip_h != H || dk->strip_cap != cap_d || dk->strip_mid != mid_d)) {
        FreeVec(dk->skin_strip);
        dk->skin_strip = NULL;
    }
    if (!dk->skin_strip) {
        dk->skin_strip = (UWORD *)AllocVec((ULONG)cols * (ULONG)H * 8UL, MEMF_PUBLIC);
        if (dk->skin_strip) {
            UWORD *out = dk->skin_strip;
            for (y = 0; y < H; y++) {
                for (c = 0; c < cols; c++, out += 4) skin_col(bp, (ULONG)c, (ULONG)cap_d, (ULONG)mid_d, (ULONG)y, (ULONG)H, out);
            }
            dk->strip_h = H;
            dk->strip_cap = cap_d;
            dk->strip_mid = mid_d;
        }
    }

    for (y = 0; y < H; y++) {
        UBYTE *dp = dk->work_rgb + (ULONG)y * (ULONG)W * 3UL;
        const UWORD *row = dk->skin_strip ? dk->skin_strip + (ULONG)y * (ULONG)cols * 4UL : NULL;
        c = 0;
        for (x = 0; x < W; x++, dp += 3) {
            UWORD px[4];
            const UWORD *s = px;
            if (x == W - cap_d) c = cap_d + mid_d;
            else if (x > cap_d && x < W - cap_d && c == cap_d + mid_d) c = cap_d;
            if (row) s = row + c * 4;
            else skin_col(bp, (ULONG)c, (ULONG)cap_d, (ULONG)mid_d, (ULONG)y, (ULONG)H, px);
            c++;
            if (s[3] == 255 && !(s[0] | s[1] | s[2])) continue;
            dp[0] = (UBYTE)rt_div255(s[0] + (ULONG)dp[0] * s[3]);
            dp[1] = (UBYTE)rt_div255(s[1] + (ULONG)dp[1] * s[3]);
            dp[2] = (UBYTE)rt_div255(s[2] + (ULONG)dp[2] * s[3]);
        }
    }
}

static void build_bg_into_work_p(McDock *dk, const McBgParams *bp, WORD W, WORD H) {
    ULONG a;
    ULONG pixels = (ULONG)W * (ULONG)H;
    ULONG i;
    UBYTE op = bp->opacity;
    BOOL have_bg = (bp->bg_valid && bp->bg_raw_rgb && bp->bg_w == W && bp->bg_h == H);

    ensure_work_rgb(dk, W, H);
    if (!dk->work_rgb) return;

    if (bp->eff_mode == MC_BG_SKIN && bp->skin_argb) {
        /* no tint, corners or frame: the picture is the shape */
        if (have_bg) CopyMem((APTR)bp->bg_raw_rgb, dk->work_rgb, pixels * 3UL);
        else memset(dk->work_rgb, 200, pixels * 3UL);
        render_skin_into_work(dk, bp, W, H);
        return;
    }
    if (bp->eff_mode == MC_BG_WALLPAPER && bp->wall_rgb) {
        render_wallpaper_cover_into_work_p(dk, bp, W, H);
    } else {
        if (!have_bg) op = 100;
        a = ((ULONG)op * 255UL) / 100UL;

        if (have_bg && a < 255) {
            const UBYTE *src = bp->bg_raw_rgb;
            UBYTE *dst = dk->work_rgb;
            make_tint(bp, a);
            for (i = 0; i < pixels; i++) {
                dst[0] = g_tint[0][src[0]];
                dst[1] = g_tint[1][src[1]];
                dst[2] = g_tint[2][src[2]];
                src += 3;
                dst += 3;
            }
        } else {
            UBYTE *dst = dk->work_rgb;
            for (i = 0; i < pixels; i++) {
                dst[0] = bp->tint_r; dst[1] = bp->tint_g; dst[2] = bp->tint_b;
                dst += 3;
            }
        }
    }

    apply_frame_and_corners_p(dk, bp, W, H);
}

static void blend_rgba_onto_work(UBYTE *work, WORD W, WORD H, WORD dx, WORD dy,
                                 const UBYTE *rgba, UWORD sw, UWORD sh) {
    LONG x0 = (dx < 0) ? -dx : 0, y0 = (dy < 0) ? -dy : 0;
    LONG x1 = (dx + (LONG)sw > W) ? W - dx : sw, y1 = (dy + (LONG)sh > H) ? H - dy : sh;
    LONG x, y;
    if (!work || !rgba || x1 <= x0 || y1 <= y0) return;
    for (y = y0; y < y1; y++) {
        const UBYTE *sp = rgba + ((ULONG)y * (ULONG)sw + (ULONG)x0) * 4UL;
        UBYTE *dp = work + ((ULONG)(dy + y) * (ULONG)W + (ULONG)(dx + x0)) * 3UL;
        for (x = x1 - x0; x > 0; x--, sp += 4, dp += 3) {
            ULONG a = sp[3], inv, r, g, b;
            if (a == 0) continue;
            if (a == 255) {
                dp[0] = sp[0]; dp[1] = sp[1]; dp[2] = sp[2];
                continue;
            }
            inv = 255UL - a;
            r = (ULONG)sp[0] + rt_div255((ULONG)dp[0] * inv);
            g = (ULONG)sp[1] + rt_div255((ULONG)dp[1] * inv);
            b = (ULONG)sp[2] + rt_div255((ULONG)dp[2] * inv);
            dp[0] = (UBYTE)((r > 255UL) ? 255UL : r);
            dp[1] = (UBYTE)((g > 255UL) ? 255UL : g);
            dp[2] = (UBYTE)((b > 255UL) ? 255UL : b);
        }
    }
}

/* The plugin whose own picture this group shows, or NULL. */
static McDockPlug *group_plug(McDock *dk, const McDockGroup *g) {
    if (!g->is_pinned || !dk->pinned[g->pinned_idx].is_plugin || dk->pinned[g->pinned_idx].x.icon[0]) return NULL;
    return dplug_get(&dk->plugs, dk->pinned[g->pinned_idx].path);
}

/* An icon of the Dock. For a plugin with a moving picture it first keeps what is
 * behind it: draw_live_icon() then needs nothing else. */
static void blend_group_icon(McDock *dk, const McDockGroup *g, WORD W, WORD H, WORD x, WORD y,
                             const UBYTE *rgba, UWORD sz) {
    McDockPlug *p = group_plug(dk, g);

    if (p && p->api >= 2) {
        ULONG need = (ULONG)sz * sz * 3UL;
        if (p->under_cap < need) {
            if (p->under) FreeVec(p->under);
            p->under = (UBYTE *)AllocVec(need * 2UL, MEMF_PUBLIC);
            p->under_cap = p->under ? need : 0;
        }
        p->live_x = x;
        p->live_y = y;
        p->live_sz = sz;
        p->live_ok = (BOOL)(p->under && x >= 0 && y >= 0 && x + (WORD)sz <= W && y + (WORD)sz <= H);
        if (p->live_ok) {
            UWORD r;
            for (r = 0; r < sz; r++) {
                memcpy(p->under + (ULONG)r * sz * 3UL,
                       dk->work_rgb + ((ULONG)(y + r) * (ULONG)W + (ULONG)x) * 3UL, (ULONG)sz * 3UL);
            }
        }
        p->dirty = FALSE;
    }
    blend_rgba_onto_work(dk->work_rgb, W, H, x, y, rgba, sz, sz);
}

/* One colour laid over every value a pixel can have. */
static UBYTE g_shade[3][256];

static void make_shade(UBYTE r, UBYTE g, UBYTE b, ULONG alpha) {
    ULONG inv = 255UL - alpha, v;
    for (v = 0; v < 256; v++) {
        g_shade[0][v] = (UBYTE)rt_div255((ULONG)r * alpha + v * inv);
        g_shade[1][v] = (UBYTE)rt_div255((ULONG)g * alpha + v * inv);
        g_shade[2][v] = (UBYTE)rt_div255((ULONG)b * alpha + v * inv);
    }
}

static void shade_rect_in_work(UBYTE *work, WORD W, WORD H,
                               WORD x0, WORD y0, WORD x1, WORD y1,
                               UBYTE tr, UBYTE tg, UBYTE tb, UBYTE alpha) {
    WORD x, y;
    if (!work) return;
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 >= W) x1 = (WORD)(W - 1);
    if (y1 >= H) y1 = (WORD)(H - 1);
    if (x1 < x0 || y1 < y0) return;
    make_shade(tr, tg, tb, alpha);
    for (y = y0; y <= y1; y++) {
        UBYTE *dp = work + ((ULONG)y * (ULONG)W + (ULONG)x0) * 3UL;
        for (x = x0; x <= x1; x++) {
            dp[0] = g_shade[0][dp[0]];
            dp[1] = g_shade[1][dp[1]];
            dp[2] = g_shade[2][dp[2]];
            dp += 3;
        }
    }
}

/* How many of the 16 sample points of pixel i,j lie inside a corner of radius r whose
 * centre is c pixels from both edges. */
static ULONG corner_cover(WORD i, WORD j, WORD c, WORD r) {
    ULONG n = 0;
    LONG rr = (LONG)(8 * r) * (8 * r);
    WORD s, t;
    for (s = 0; s < 4; s++) {
        LONG dx = 8L * c - (8L * i + 1 + 2 * s);
        for (t = 0; t < 4; t++) {
            LONG dy = 8L * c - (8L * j + 1 + 2 * t);
            if (dx * dx + dy * dy <= rr) n++;
        }
    }
    return n;
}

/* A translucent tile with smooth round corners; the outermost pixel takes `rim`. */
static void shade_round_in_work(UBYTE *work, WORD W, WORD H, WORD x0, WORD y0, WORD x1, WORD y1,
                                UBYTE tone_r, UBYTE tone_g, UBYTE tone_b, ULONG fill, ULONG rim) {
    WORD x, y, R = 8, w = (WORD)(x1 - x0 + 1), h = (WORD)(y1 - y0 + 1);
    if (!work) return;
    if (R > w / 2) R = (WORD)(w / 2);
    if (R > h / 2) R = (WORD)(h / 2);
    make_shade(tone_r, tone_g, tone_b, fill);
    for (y = (y0 < 0) ? 0 : y0; y <= y1 && y < H; y++) {
        WORD j = (WORD)(y - y0);
        if (y1 - y < j) j = (WORD)(y1 - y);
        for (x = (x0 < 0) ? 0 : x0; x <= x1 && x < W; x++) {
            WORD i = (WORD)(x - x0);
            ULONG outer = 16, inner, a;
            if (x1 - x < i) i = (WORD)(x1 - x);
            if (i > 0 && j > 0 && (i >= R || j >= R)) {   /* inside: by far the most pixels */
                UBYTE *dp = work + ((ULONG)y * (ULONG)W + (ULONG)x) * 3UL;
                dp[0] = g_shade[0][dp[0]];
                dp[1] = g_shade[1][dp[1]];
                dp[2] = g_shade[2][dp[2]];
                continue;
            }
            if (i < R && j < R) {
                outer = corner_cover(i, j, R, R);
                inner = (i && j) ? corner_cover(i, j, R, (WORD)(R - 1)) : 0;
            } else {
                inner = (i == 0 || j == 0) ? 0 : 16;
            }
            a = (fill * inner + rim * (outer - inner)) / 16;
            if (a) blend_px_rgb(work + ((ULONG)y * (ULONG)W + (ULONG)x) * 3UL, tone_r, tone_g, tone_b, a);
        }
    }
}

/* Marks an icon's tile in the RGB background: picked up, starting or active. */
static void shade_tile(McDock *dk, WORD W, WORD H, WORD x0, WORD y0, WORD x1, WORD y1,
                       BOOL moving, BOOL launching, BOOL active) {
    UBYTE style = dk->cfg->dock_highlight;
    if (style == MC_HILITE_SQUARE) {
        if (moving) shade_rect_in_work(dk->work_rgb, W, H, x0, y0, x1, y1, 255, 200, 60, 95);
        else if (active) shade_rect_in_work(dk->work_rgb, W, H, x0, y0, x1, y1, 255, 255, 255, 48);
        return;
    }
    if (moving) {
        shade_round_in_work(dk->work_rgb, W, H, x0, y0, x1, y1, 255, 200, 60, 95, 200);
    } else if (launching) {
        /* one steady press while the program starts */
        shade_round_in_work(dk->work_rgb, W, H, x0, y0, x1, y1, 0, 0, 0, 60, 90);
    } else if (active && style == MC_HILITE_ROUND) {
        /* darken a light panel, lighten a dark one */
        WORD sx = (WORD)((x0 + x1) / 2), sy = (WORD)(y0 + 1);
        BOOL light = FALSE;
        if (sx >= 0 && sx < W && sy >= 0 && sy < H) {
            const UBYTE *p = dk->work_rgb + ((ULONG)sy * (ULONG)W + (ULONG)sx) * 3UL;
            light = ((ULONG)p[0] * 77 + (ULONG)p[1] * 151 + (ULONG)p[2] * 28) / 256 > 140;
        }
        if (light) shade_round_in_work(dk->work_rgb, W, H, x0, y0, x1, y1, 0, 0, 0, 34, 80);
        else shade_round_in_work(dk->work_rgb, W, H, x0, y0, x1, y1, 255, 255, 255, 52, 110);
    }
}

static void d_fill_rect(struct RastPort *rp, WORD x0, WORD y0, WORD x1, WORD y1, ULONG pen) {
    if (x1 < x0 || y1 < y0) return;
    SetAPen(rp, pen);
    RectFill(rp, x0, y0, x1, y1);
}

static void d_bevel(struct RastPort *rp, WORD x0, WORD y0, WORD x1, WORD y1,
                    ULONG shine, ULONG shadow, BOOL recessed) {
    ULONG tl = recessed ? shadow : shine;
    ULONG br = recessed ? shine : shadow;
    if (x1 <= x0 + 1 || y1 <= y0 + 1) return;
    SetAPen(rp, tl);
    Move(rp, x0, y1); Draw(rp, x0, y0); Draw(rp, x1, y0);
    SetAPen(rp, br);
    Move(rp, x1, (WORD)(y0 + 1)); Draw(rp, x1, y1); Draw(rp, (WORD)(x0 + 1), y1);
}

/* The tile's frame, drawn with pens: the square style, or without an RGB compositor. */
static void frame_tile(McDock *dk, struct RastPort *rp, BOOL use_rgb, WORD x0, WORD y0, WORD x1, WORD y1,
                       BOOL moving, BOOL launching, BOOL active) {
    UBYTE style = dk->cfg->dock_highlight;
    if (style == MC_HILITE_SQUARE) {
        if (moving) d_bevel(rp, x0, y0, x1, y1, dk->pen_launch, dk->pen_launch, FALSE);
        else if (launching || active) d_bevel(rp, x0, y0, x1, y1, dk->pen_shine, dk->pen_shadow, TRUE);
        return;
    }
    if (use_rgb) return; /* shade_tile() has done it */
    if (!moving && !launching && !(active && style == MC_HILITE_ROUND)) return;
    if (x1 - x0 < 8 || y1 - y0 < 8) return;
    SetAPen(rp, moving ? dk->pen_launch : dk->pen_shadow);
    Move(rp, x0, (WORD)(y1 - 3)); Draw(rp, x0, (WORD)(y0 + 3)); Draw(rp, (WORD)(x0 + 3), y0);
    Draw(rp, (WORD)(x1 - 3), y0);
    SetAPen(rp, moving ? dk->pen_launch : dk->pen_shine);
    Draw(rp, x1, (WORD)(y0 + 3)); Draw(rp, x1, (WORD)(y1 - 3)); Draw(rp, (WORD)(x1 - 3), y1);
    Draw(rp, (WORD)(x0 + 3), y1); Draw(rp, x0, (WORD)(y1 - 3));
}

/* Copies str into buf, cut with ".." to fit max_w pixels. Returns its length, 0 for nothing to draw. */
static ULONG fit_text(struct RastPort *rp, const char *str, WORD max_w, char *buf, ULONG buf_sz) {
    ULONG len;
    if (!str || max_w <= 6) return 0;
    rt_strncpy(buf, str, buf_sz);
    len = rt_strlen(buf);
    if (len == 0 || TextLength(rp, (CONST_STRPTR)buf, len) <= max_w) return len;
    while (len > 1) {
        len--;
        if (len + 2 < buf_sz) {
            buf[len] = '.';
            buf[len + 1] = '.';
            buf[len + 2] = '\0';
            if (TextLength(rp, (CONST_STRPTR)buf, len + 2) <= max_w) return len + 2;
        }
    }
    return 0;
}

static void d_text_clipped(struct RastPort *rp, WORD x, WORD y, const char *str, WORD max_w, ULONG pen) {
    char buf[96];
    ULONG len = fit_text(rp, str, max_w, buf, sizeof(buf));
    if (len == 0) return;
    SetAPen(rp, pen);
    SetDrMd(rp, JAM1);
    Move(rp, x, y);
    Text(rp, (CONST_STRPTR)buf, len);
}

static void d_text_dock_label(const McDock *dk, struct RastPort *rp, WORD x, WORD y,
                              const char *str, WORD max_w, ULONG auto_pen) {
    ULONG fg = dk->cfg->dock_label_custom_color ? (ULONG)dk->pen_label : auto_pen;
    if (dk->cfg->dock_label_shadow) {
        d_text_clipped(rp, (WORD)(x + 1), (WORD)(y + 1), str, max_w, (ULONG)dk->pen_shadow_lbl);
    }
    d_text_clipped(rp, x, y, str, max_w, fg);
}

/* A label under an icon: centred in the max_w pixels that start at x. */
static void d_text_icon_label(const McDock *dk, struct RastPort *rp, WORD x, WORD y,
                              const char *str, WORD max_w, ULONG auto_pen) {
    char buf[96];
    ULONG len = fit_text(rp, str, max_w, buf, sizeof(buf));
    WORD w;
    if (len == 0) return;
    w = (WORD)TextLength(rp, (CONST_STRPTR)buf, len);
    if (w < max_w) x = (WORD)(x + (max_w - w) / 2);
    d_text_dock_label(dk, rp, x, y, buf, max_w, auto_pen);
}

static void draw_mc_mini_icon(McDock *dk, struct RastPort *rp, WORD x, WORD y, WORD sz) {
    WORD p = (sz >= 32) ? 3 : 2;
    WORD x1 = (WORD)(x + sz - 1);
    WORD y1 = (WORD)(y + sz - 1);
    WORD mw = (WORD)(sz / 2 - p);
    WORD mh = (WORD)(sz / 2 - p);
    d_fill_rect(rp, x, y, x1, y1, dk->pen_bg);
    d_bevel(rp, x, y, x1, y1, dk->pen_shine, dk->pen_shadow, FALSE);
    d_fill_rect(rp, (WORD)(x + p), (WORD)(y + p), (WORD)(x + p + mw - 1), (WORD)(y + p + 3), dk->pen_fill);
    d_bevel(rp, (WORD)(x + p), (WORD)(y + p), (WORD)(x + p + mw - 1), (WORD)(y + p + mh), dk->pen_shine, dk->pen_shadow, FALSE);
    d_fill_rect(rp, (WORD)(x + sz - p - mw), (WORD)(y + p + 2), (WORD)(x + sz - p - 1), (WORD)(y + p + 5), dk->pen_active);
    d_bevel(rp, (WORD)(x + sz - p - mw), (WORD)(y + p + 2), (WORD)(x + sz - p - 1), (WORD)(y + sz - p - 1), dk->pen_shine, dk->pen_shadow, FALSE);
}

static void draw_fallback_win_icon(McDock *dk, struct RastPort *rp, WORD x, WORD y, WORD sz) {
    WORD x1 = (WORD)(x + sz - 1);
    WORD y1 = (WORD)(y + sz - 3);
    WORD bar_h = (sz >= 28) ? 6 : 4;
    d_fill_rect(rp, x, (WORD)(y + 2), x1, y1, dk->pen_shine);
    d_fill_rect(rp, (WORD)(x + 1), (WORD)(y + 3), (WORD)(x1 - 1), (WORD)(y + 2 + bar_h), dk->pen_fill);
    d_bevel(rp, x, (WORD)(y + 2), x1, y1, dk->pen_shine, dk->pen_shadow, FALSE);
}

/* Divider between the pinned programs and the running ones. `a` is the fixed
 * coordinate (x of a vertical line, y of a horizontal one), b0..b1 its extent. */
/* The picture fitted into the separator's slot, proportions kept, never enlarged; turned
 * on its side in a Dock at the left or right edge. */
static void draw_sep_image(McDock *dk, struct RastPort *rp, BOOL vertical, WORD a, WORD b0, WORD b1) {
    static UBYTE rgb[12 * 256 * 3];
    LONG sw = vertical ? dk->sep_w : dk->sep_h;      /* across the line */
    LONG sh = vertical ? dk->sep_h : dk->sep_w;      /* along the line */
    LONG len = b1 - b0 + 1, thick = sw, along = sh, x, y, rw, rh, t, u;

    if (len > 256) len = 256;
    if (thick > 12) { along = along * 12 / thick; thick = 12; }
    if (along > len) { thick = thick * len / along; along = len; }
    if (thick < 1) thick = 1;
    if (along < 1) return;
    rw = vertical ? thick : along;
    rh = vertical ? along : thick;
    x = vertical ? a + 1 - thick / 2 : b0 + (len - along) / 2;
    y = vertical ? b0 + (len - along) / 2 : a + 1 - thick / 2;
    if (x < 0 || y < 0) return;

    gfx_read_rgb(rgb, (UWORD)(rw * 3), rp, (UWORD)x, (UWORD)y, (UWORD)rw, (UWORD)rh);
    for (u = 0; u < along; u++) {
        LONG u0 = u * sh / along, u1 = (u + 1) * sh / along;
        for (t = 0; t < thick; t++) {
            LONG t0 = t * sw / thick, t1 = (t + 1) * sw / thick, i, j, n = 0;
            ULONG sa = 0, sr = 0, sg = 0, sb = 0;
            UBYTE *d = rgb + (vertical ? u * rw + t : t * rw + u) * 3;
            for (j = u0; j < u1; j++) {
                for (i = t0; i < t1; i++) {
                    const UBYTE *p = dk->sep_argb + (vertical ? j * dk->sep_w + i : i * dk->sep_w + j) * 4;
                    sa += p[0];
                    sr += rt_div255((ULONG)p[1] * p[0]);
                    sg += rt_div255((ULONG)p[2] * p[0]);
                    sb += rt_div255((ULONG)p[3] * p[0]);
                    n++;
                }
            }
            if (!n) continue;
            sa /= n;
            d[0] = (UBYTE)(sr / n + rt_div255((ULONG)d[0] * (255 - sa)));
            d[1] = (UBYTE)(sg / n + rt_div255((ULONG)d[1] * (255 - sa)));
            d[2] = (UBYTE)(sb / n + rt_div255((ULONG)d[2] * (255 - sa)));
        }
    }
    gfx_write_rgb(rgb, (UWORD)(rw * 3), rp, (UWORD)x, (UWORD)y, (UWORD)rw, (UWORD)rh);
}

static BOOL g_light_ink;    /* the Dock being drawn is dark: light writing */

/* Mixes a colour into a rectangle of rgb, w pixels to a row. */
static void mix_rect(UBYTE *rgb, LONG w, LONG x, LONG y, LONG rw, LONG rh, UBYTE c, ULONG alpha) {
    LONG i, j;
    for (j = y; j < y + rh; j++) {
        UBYTE *d = rgb + (j * w + x) * 3;
        for (i = rw * 3; i > 0; i--, d++) *d = (UBYTE)rt_div255((ULONG)c * alpha + (ULONG)*d * (255UL - alpha));
    }
}

/* Two rows of three dots, each with an edge of the other brightness. */
static void draw_sep_grip(McDock *dk, struct RastPort *rp, BOOL vertical, WORD a, WORD b0, WORD b1) {
    static UBYTE rgb[7 * 13 * 3];
    LONG w = vertical ? 7 : 13, h = vertical ? 13 : 7, i, k;
    LONG x = vertical ? a - 3 : (b0 + b1) / 2 - 6, y = vertical ? (b0 + b1) / 2 - 6 : a - 3;
    BOOL mix = uses_rtg_rgb_compositor(dk);

    if (x < 0 || y < 0 || b1 - b0 < 12) return;
    if (mix) gfx_read_rgb(rgb, (UWORD)(w * 3), rp, (UWORD)x, (UWORD)y, (UWORD)w, (UWORD)h);
    for (i = 0; i < 3; i++) {
        for (k = 0; k < 2; k++) {
            LONG dx = vertical ? k * 4 : i * 5, dy = vertical ? i * 5 : k * 4;
            if (mix) {
                mix_rect(rgb, w, dx + 1, dy + 1, 2, 2, g_light_ink ? 0 : 255, g_light_ink ? 170 : 220);
                mix_rect(rgb, w, dx, dy, 2, 2, g_light_ink ? 235 : 90, 225);
            } else {
                d_fill_rect(rp, (WORD)(x + dx + 1), (WORD)(y + dy + 1), (WORD)(x + dx + 2), (WORD)(y + dy + 2),
                            g_light_ink ? dk->pen_shadow : dk->pen_shine);
                d_fill_rect(rp, (WORD)(x + dx), (WORD)(y + dy), (WORD)(x + dx + 1), (WORD)(y + dy + 1),
                            g_light_ink ? dk->pen_shine : dk->pen_shadow);
            }
        }
    }
    if (mix) gfx_write_rgb(rgb, (UWORD)(w * 3), rp, (UWORD)x, (UWORD)y, (UWORD)w, (UWORD)h);
}

/* One pixel wide, two thirds of the height, the Dock seen through it. */
static void draw_sep_faint(McDock *dk, struct RastPort *rp, BOOL vertical, WORD a, WORD b0, WORD b1) {
    static UBYTE rgb[256 * 3];
    LONG len = (b1 - b0 + 1) * 2 / 3, at, w, h, x, y;

    if (len > 256) len = 256;
    if (len < 2) return;
    at = b0 + (b1 - b0 + 1 - len) / 2;
    if (!uses_rtg_rgb_compositor(dk)) {
        SetAPen(rp, g_light_ink ? dk->pen_shine : dk->pen_shadow);
        if (vertical) { Move(rp, a, (WORD)at); Draw(rp, a, (WORD)(at + len - 1)); }
        else          { Move(rp, (WORD)at, a); Draw(rp, (WORD)(at + len - 1), a); }
        return;
    }
    x = vertical ? a : at; y = vertical ? at : a;
    w = vertical ? 1 : len; h = vertical ? len : 1;
    gfx_read_rgb(rgb, (UWORD)(w * 3), rp, (UWORD)x, (UWORD)y, (UWORD)w, (UWORD)h);
    mix_rect(rgb, w, 0, 0, w, h, g_light_ink ? 255 : 0, g_light_ink ? 80 : 60);
    gfx_write_rgb(rgb, (UWORD)(w * 3), rp, (UWORD)x, (UWORD)y, (UWORD)w, (UWORD)h);
}

/* Is there no other separator before this one? */
static BOOL sep_is_first(const McDock *dk, BOOL vertical, WORD a) {
    int i;
    for (i = 0; i < dk->num_dhits; i++) {
        const DockHit *h = &dk->dhits[i];
        if ((h->kind == DHIT_SEPARATOR ||
             (h->kind == DHIT_WIN_ITEM && h->index < dk->group_count && dk->groups[h->index].is_separator)) &&
            (vertical ? h->x1 : h->y1) < a) return FALSE;
    }
    return TRUE;
}

static void draw_separator(McDock *dk, struct RastPort *rp, BOOL vertical, WORD a, WORD b0, WORD b1) {
    UBYTE style = dk->cfg->dock_sep_style;
    if (style == MC_SEP_GRIPLINE) style = sep_is_first(dk, vertical, a) ? MC_SEP_GRIP : MC_SEP_FAINT;
    if (style == MC_SEP_GRIP)  { draw_sep_grip(dk, rp, vertical, a, b0, b1); return; }
    if (style == MC_SEP_FAINT) { draw_sep_faint(dk, rp, vertical, a, b0, b1); return; }
    if (style == MC_SEP_NONE) return;
    if (style == MC_SEP_IMAGE && dk->sep_argb && uses_rtg_rgb_compositor(dk)) {
        draw_sep_image(dk, rp, vertical, a, b0, b1);
    } else if (style == MC_SEP_AMIDOCK) {
        /* two engraved grooves side by side */
        WORD k;
        for (k = -2; k <= 2; k++) {
            if (k == 0) continue;
            SetAPen(rp, (k == -2 || k == 1) ? dk->pen_shadow : dk->pen_shine);
            if (vertical) { Move(rp, (WORD)(a + k), b0); Draw(rp, (WORD)(a + k), b1); }
            else          { Move(rp, b0, (WORD)(a + k)); Draw(rp, b1, (WORD)(a + k)); }
        }
    } else if (style == MC_SEP_TOOLMAN) {
        /* a narrow raised gadget */
        if (vertical) {
            d_fill_rect(rp, (WORD)(a - 2), b0, (WORD)(a + 3), b1, (ULONG)dk->pen_bg);
            d_bevel(rp, (WORD)(a - 2), b0, (WORD)(a + 3), b1, dk->pen_shine, dk->pen_shadow, FALSE);
        } else {
            d_fill_rect(rp, b0, (WORD)(a - 2), b1, (WORD)(a + 3), (ULONG)dk->pen_bg);
            d_bevel(rp, b0, (WORD)(a - 2), b1, (WORD)(a + 3), dk->pen_shine, dk->pen_shadow, FALSE);
        }
    } else if (style == MC_SEP_LINE) {
        SetAPen(rp, (ULONG)dk->pen_label);
        if (vertical) { Move(rp, a, b0); Draw(rp, a, b1); }
        else          { Move(rp, b0, a); Draw(rp, b1, a); }
    } else if (style == MC_SEP_DOTS) {
        WORD b;
        for (b = b0; b + 1 <= b1; b = (WORD)(b + 5)) {
            if (vertical) d_fill_rect(rp, a, b, (WORD)(a + 1), (WORD)(b + 1), (ULONG)dk->pen_label);
            else          d_fill_rect(rp, b, a, (WORD)(b + 1), (WORD)(a + 1), (ULONG)dk->pen_label);
        }
    } else if (vertical) {
        SetAPen(rp, dk->pen_shadow); Move(rp, a, b0); Draw(rp, a, b1);
        SetAPen(rp, dk->pen_shine);  Move(rp, (WORD)(a + 1), b0); Draw(rp, (WORD)(a + 1), b1);
    } else {
        SetAPen(rp, dk->pen_shadow); Move(rp, b0, a); Draw(rp, b1, a);
        SetAPen(rp, dk->pen_shine);  Move(rp, b0, (WORD)(a + 1)); Draw(rp, b1, (WORD)(a + 1));
    }
}

/* Running marks belong to programs kept in the Dock. A plain window item
 * (e.g. a Workbench drawer) only gets one while its window is active. */
static int indicator_count(const McDockGroup *g) {
    if (!g->is_pinned && !g->is_active) return 0;
    if (g->count > 0) return g->count;
    if (g->is_pinned && app_ctl_hidden_port(g->pin_path)) return 1; /* iconified, still running */
    return g->cx_running ? 1 : 0;
}

static void draw_running_dots(McDock *dk, struct RastPort *rp, WORD center_x, WORD y,
                              int win_count, BOOL is_active, BOOL is_launching, UBYTE launch_phase) {
    int dots;
    int d;
    WORD dot_w, gap, total_w, sx;
    ULONG pen;

    if (is_launching) {
        (void)launch_phase;
        d_fill_rect(rp, (WORD)(center_x - 8), y, (WORD)(center_x + 7), (WORD)(y + 3), (ULONG)dk->pen_launch);
        return;
    }

    if (win_count <= 0) return;
    {
        UBYTE style = dk->cfg->dock_dot_style;
        static const UBYTE round_l[4] = { 1, 0, 0, 1 };      /* left inset per row of a 4x4 disc */
        dots = (win_count > 3) ? 3 : win_count;
        pen = is_active ? (ULONG)dk->pen_active : (ULONG)dk->pen_dot;
        if (style == MC_DOT_NONE) return;

        if (style == MC_DOT_ROUND) {
            dot_w = 4;
            gap = 3;
            total_w = (WORD)(dots * dot_w + (dots - 1) * gap);
            sx = (WORD)(center_x - total_w / 2);
            for (d = 0; d < dots; d++) {
                WORD x0 = (WORD)(sx + d * (dot_w + gap));
                int r;
                for (r = 0; r < 4; r++) {
                    d_fill_rect(rp, (WORD)(x0 + round_l[r]), (WORD)(y + r),
                                (WORD)(x0 + dot_w - 1 - round_l[r]), (WORD)(y + r), pen);
                }
            }
            return;
        }

        if (style == MC_DOT_BAR) {
            dot_w = (dots == 1) ? 12 : 7;
            gap = 3;
            total_w = (WORD)(dots * dot_w + (dots - 1) * gap);
            sx = (WORD)(center_x - total_w / 2);
            for (d = 0; d < dots; d++) {
                WORD x0 = (WORD)(sx + d * (dot_w + gap));
                d_fill_rect(rp, x0, (WORD)(y + 1), (WORD)(x0 + dot_w - 1), (WORD)(y + 2), pen);
            }
            return;
        }

        dot_w = (dots == 1) ? 8 : 5;
        gap = 3;
        total_w = (WORD)(dots * dot_w + (dots - 1) * gap);
        sx = (WORD)(center_x - total_w / 2);
        for (d = 0; d < dots; d++) {
            WORD x0 = (WORD)(sx + d * (dot_w + gap));
            d_fill_rect(rp, x0, y, (WORD)(x0 + dot_w - 1), (WORD)(y + 3), pen);
        }
    }
}

/* AmigaOS-style spinning Busy stopwatch clock badge in top-right of icon */
static void draw_amiga_launch_clock(McDock *dk, struct RastPort *rp, WORD ix_r, WORD iy, UBYTE phase) {
    static const WORD hx[8] = {  0,  3,  4,  3,  0, -3, -4, -3 };
    static const WORD hy[8] = { -4, -3,  0,  3,  4,  3,  0, -3 };
    WORD cx = (WORD)(ix_r - 6);
    WORD cy = (WORD)(iy + 6);
    UBYTE idx = (UBYTE)(phase & 7);

    if (!dk->cfg->dock_launch_clock) return;

    {
        /* round dial: outer ring, then the face (half-widths per row, centre row first) */
        static const UBYTE ring[7] = { 6, 6, 5, 5, 4, 3, 2 };
        static const UBYTE face[6] = { 5, 5, 4, 4, 3, 2 };
        int r;
        for (r = -6; r <= 6; r++) {
            int a = (r < 0) ? -r : r;
            d_fill_rect(rp, (WORD)(cx - ring[a]), (WORD)(cy + r), (WORD)(cx + ring[a]), (WORD)(cy + r),
                        (ULONG)dk->pen_shadow);
        }
        for (r = -5; r <= 5; r++) {
            int a = (r < 0) ? -r : r;
            d_fill_rect(rp, (WORD)(cx - face[a]), (WORD)(cy + r), (WORD)(cx + face[a]), (WORD)(cy + r),
                        (ULONG)dk->pen_shine);
        }
    }
    SetAPen(rp, dk->pen_shadow);
    Move(rp, cx, cy);
    Draw(rp, (WORD)(cx + hx[idx]), (WORD)(cy + hy[idx]));
}

static void draw_subdock_badge(McDock *dk, struct RastPort *rp, WORD ix_r, WORD iy) {
    WORD bx = (WORD)(ix_r - 9);
    WORD by = (WORD)(iy + 1);
    d_fill_rect(rp, bx, by, (WORD)(bx + 8), (WORD)(by + 7), dk->pen_fill);
    d_bevel(rp, bx, by, (WORD)(bx + 8), (WORD)(by + 7), dk->pen_shine, dk->pen_shadow, FALSE);
    SetAPen(rp, dk->pen_filltext);
    Move(rp, (WORD)(bx + 2), (WORD)(by + 5));
    Draw(rp, (WORD)(bx + 4), (WORD)(by + 2));
    Draw(rp, (WORD)(bx + 6), (WORD)(by + 5));
}

static void render_non_rtg_panel_bg(McDock *dk, const McBgParams *bp, struct RastPort *rp, WORD W, WORD H) {
    if (bp->eff_mode == MC_BG_WALLPAPER && bp->wall_bm) {
        struct BitMap *scaled_bm = AllocBitMap((UWORD)W, (UWORD)H,
                                               (UWORD)GetBitMapAttr(dk->scr->RastPort.BitMap, BMA_DEPTH),
                                               BMF_MINPLANES | BMF_CLEAR, dk->scr->RastPort.BitMap);
        if (scaled_bm) {
            gfx_scale_bitmap(bp->wall_bm, bp->wall_w, bp->wall_h, scaled_bm, (UWORD)W, (UWORD)H);
            BltBitMapRastPort(scaled_bm, 0, 0, rp, 0, 0, W, H, 0xC0);
            WaitBlit();
            FreeBitMap(scaled_bm);
        } else {
            d_fill_rect(rp, 0, 0, (WORD)(W - 1), (WORD)(H - 1), dk->pen_bg);
        }
    } else {
        d_fill_rect(rp, 0, 0, (WORD)(W - 1), (WORD)(H - 1), dk->pen_bg);
    }
    if (bp->frame_style == MC_FRAME_MUI_DBL) {
        d_bevel(rp, 0, 0, (WORD)(W - 1), (WORD)(H - 1), dk->pen_shadow, dk->pen_shadow, FALSE);
        d_bevel(rp, 1, 1, (WORD)(W - 2), (WORD)(H - 2), dk->pen_shine, dk->pen_shadow, FALSE);
        d_bevel(rp, 3, 3, (WORD)(W - 4), (WORD)(H - 4), dk->pen_shadow, dk->pen_shine, TRUE);
    } else if (bp->frame_style != MC_FRAME_NONE) {
        d_bevel(rp, 0, 0, (WORD)(W - 1), (WORD)(H - 1), dk->pen_shine, dk->pen_shadow, FALSE);
    }
}

static void blit_icon_bitmap(const McDock *dk, struct RastPort *rp,
                             const McCachedIcon *ic, BOOL small_sz,
                             WORD x, WORD y, UWORD sz) {
    struct BitMap *bm = small_sz ? ic->bm_small : ic->bm_large;
    struct BitMap *msk = small_sz ? ic->mask_small : ic->mask_large;
    if (!bm) return;
    if (dk->cfg->dock_transparent_icons && msk && msk->Planes[0]) {
        BltMaskBitMapRastPort(bm, 0, 0, rp, x, y, sz, sz, 0xE2, msk->Planes[0]);
    } else {
        BltBitMapRastPort(bm, 0, 0, rp, x, y, sz, sz, 0xC0);
    }
}

/* An icon that is not blended; notes where a plugin's moving picture goes. */
static void blit_group_icon(McDock *dk, const McDockGroup *g, struct RastPort *rp,
                            const McCachedIcon *ic, BOOL small_sz, WORD x, WORD y, UWORD sz) {
    McDockPlug *p = group_plug(dk, g);
    if (p && p->api >= 2) {
        p->live_x = x;
        p->live_y = y;
        p->live_sz = sz;
        p->live_flat = TRUE;
        p->dirty = FALSE;
    }
    blit_icon_bitmap(dk, rp, ic, small_sz, x, y, sz);
}

static void fetch_group_icon(McDock *dk, McDockGroup *g, UWORD icon_sz, McCachedIcon *out) {
    BOOL selected = (BOOL)((dk->cfg->dock_run_icon == MC_RUNICON_RUNNING && (g->count > 0 || (g->is_mc_icon && g->cx_running))) ||
                           (dk->cfg->dock_run_icon == MC_RUNICON_ACTIVE && g->is_active));

    icon_cache_set_selected(selected);
    if (g->is_separator) {
        memset(out, 0, sizeof(*out));
    } else if (g->is_mc_icon) {
        dk->ops_icon.builtin_ops = TRUE;
        dk->ops_icon.owner = &dk->plugs;
        dk->ops_icon.selected = selected;
        dplug_icon(&dk->ops_icon, icon_sz, (BOOL)!dk->cfg->dock_transparent_icons, dk->scr, dk->pen_bg, out);
    } else if (g->is_subdock) {
        McSubDock *sd = find_subdock(dk, g->subdock_id);
        const char *ipath = (sd && sd->icon_path[0]) ? sd->icon_path : "ENV:Sys/def_drawer";
        icon_cache_set_picture((BOOL)(sd && sd->icon_path[0]));
        icon_cache_get_by_path_sized(ipath, dk->scr, dk->dri, dk->pen_bg, icon_sz, out);
        icon_cache_set_picture(FALSE);
    } else if (g->is_pinned && dk->pinned[g->pinned_idx].is_plugin && !dk->pinned[g->pinned_idx].x.icon[0]) {
        McDockPlug *pl = dplug_get(&dk->plugs, dk->pinned[g->pinned_idx].path);
        if (pl) {
            dplug_icon(pl, icon_sz, (BOOL)!dk->cfg->dock_transparent_icons, dk->scr, dk->pen_bg, out);
        } else {
            memset(out, 0, sizeof(*out));
        }
    } else if (g->is_pinned) {
        const char *own = dk->pinned[g->pinned_idx].x.icon;
        icon_cache_set_picture((BOOL)(own[0] != '\0'));
        icon_cache_get_by_path_sized(own[0] ? own : g->pin_path, dk->scr, dk->dri, dk->pen_bg, icon_sz, out);
        icon_cache_set_picture(FALSE);
    } else if (g->rep_idx >= 0) {
        icon_cache_get_sized(&dk->wins.items[g->rep_idx], dk->scr, dk->dri, dk->pen_bg, icon_sz, out);
    } else {
        memset(out, 0, sizeof(*out));
    }
    icon_cache_set_selected(FALSE);
}

static void format_group_label(const McDock *dk, const McDockGroup *g, char *out, ULONG max_len) {
    if (g->count > 1) {
        char nb[12];
        rt_fmt_s32(nb, g->count);
        rt_strncpy(out, "[", max_len);
        rt_strcat_safe(out, nb, max_len);
        rt_strcat_safe(out, "] ", max_len);
        rt_strcat_safe(out, g->display_name, max_len);
    } else if (g->count == 1 && g->rep_idx >= 0 && !g->is_pinned) {
        rt_strncpy(out, dk->wins.items[g->rep_idx].title, max_len);
    } else {
        rt_strncpy(out, g->display_name, max_len);
    }
}

static WORD dock_pad_px(const McDock *dk) {
    WORD p = (WORD)dk->cfg->dock_padding;
    if (p < 0) p = 0;
    if (p > 24) p = 24;
    return p;
}

/* How much wider an icon's tile is on each side than with the default padding of 2. */
static WORD tile_extra(const McDock *dk) {
    return (WORD)((WORD)dk->cfg->dock_tile_pad - 2);
}

/* Space above and below an icon without a label: the running mark keeps a gap
 * from the icon and from the frame, as in the macOS Dock. */
static WORD icon_margin(const McDock *dk, WORD isz) {
    WORD e = tile_extra(dk);
    return (WORD)(5 + isz / 6 + (e > 0 ? e : 0));
}

/* Names under the icons: whether there is room for them at all, and whether this one
 * is shown. An icon without its name sits in the middle. */
static BOOL base_label_room(const McDock *dk) {
    int i;
    if (dk->cfg->dock_show_labels) return TRUE;
    for (i = 0; i < dk->pinned_count; i++) if (dk->pinned[i].x.caption == MC_CAPTION_SHOW) return TRUE;
    return FALSE;
}

static BOOL label_room(const McDock *dk) {
    if (dk->labels_auto_hidden) return FALSE;
    return base_label_room(dk);
}

static BOOL shows_label(const McDock *dk, const McDockGroup *g) {
    UBYTE c;
    if (dk->labels_auto_hidden) return FALSE;
    c = (g->is_pinned && g->pinned_idx >= 0 && g->pinned_idx < dk->pinned_count)
        ? dk->pinned[g->pinned_idx].x.caption : MC_CAPTION_COMMON;
    return (BOOL)(c == MC_CAPTION_COMMON ? dk->cfg->dock_show_labels : c == MC_CAPTION_SHOW);
}

/* Where the running mark starts under an icon. */
static WORD mark_top(const McDock *dk, WORD iy, WORD isz, BOOL label) {
    if (label) return (WORD)(iy + isz + 2);
    return (WORD)(iy + isz + (icon_margin(dk, isz) - 5) / 2);
}

/* Without labels the icon sits in the middle of its tile and the running mark goes
 * into the margin below it; with labels the mark and the text are below. */
static WORD row_icon_y(const McDock *dk, WORD H, WORD isz, BOOL label) {
    WORD y = label ? (WORD)(5 + dock_pad_px(dk) + tile_extra(dk))
                                       : (WORD)((H - isz) / 2);
    if (dk->cfg->dock_bg_mode == MC_BG_SKIN && dk->skin_argb) {
        y = (WORD)(y - dk->cfg->dock_skin_lift);
        if (y > H - isz) y = (WORD)(H - isz);
        if (y < 0) y = 0;
    }
    return y;
}

static WORD column_icon_y(const McDock *dk, WORD ty0, WORD tile_h, WORD isz, BOOL label) {
    if (!label) return (WORD)(ty0 + (tile_h - 2 - isz) / 2);
    return (WORD)(ty0 + 3 + tile_extra(dk));
}

/* The folding knob, like the one on Ambient's panels. */
static BOOL has_knob(const McDock *dk) {
    return (BOOL)(dk->cfg->dock_fold && dk->cfg->dock_style == MC_DOCK_MACOS);
}

#define FOLD_FILE_ENV "ENV:Amigravity.folded"
#define FOLD_FILE_ARC "ENVARC:Amigravity.folded"

/* One character for every folded Dock: a digit with the knob at the right or
 * bottom end, a letter with it at the other. */
static void fold_read(char *ids, LONG len) {
    BPTR fh = Open((CONST_STRPTR)FOLD_FILE_ENV, MODE_OLDFILE);
    LONG got = 0;
    if (!fh) fh = Open((CONST_STRPTR)FOLD_FILE_ARC, MODE_OLDFILE);
    if (fh) {
        got = Read(fh, ids, len - 1);
        Close(fh);
    }
    ids[got > 0 ? got : 0] = '\0';
}

/* 0 unfolded, 1 folded, 2 folded with the knob first. */
static int fold_listed(int id) {
    char ids[16];
    const char *p;
    fold_read(ids, sizeof(ids));
    for (p = ids; *p; p++) {
        if (*p == (char)('0' + id)) return 1;
        if (*p == (char)('A' + id)) return 2;
    }
    return 0;
}

static void fold_store(int id, BOOL folded, BOOL knob_first) {
    static const char *const files[2] = { FOLD_FILE_ENV, FOLD_FILE_ARC };
    struct Process *me = (struct Process *)FindTask(NULL);
    APTR old = me->pr_WindowPtr;
    char ids[16], out[16];
    const char *p;
    LONG n = 0;
    int i;

    fold_read(ids, sizeof(ids));
    for (p = ids; *p && n < (LONG)sizeof(out) - 2; p++) {
        if (((*p >= '0' && *p <= '9') || (*p >= 'A' && *p <= 'J')) &&
            *p != (char)('0' + id) && *p != (char)('A' + id)) out[n++] = *p;
    }
    if (folded) out[n++] = (char)((knob_first ? 'A' : '0') + id);
    me->pr_WindowPtr = (APTR)-1L;
    for (i = 0; i < 2; i++) {
        BPTR fh = Open((CONST_STRPTR)files[i], MODE_NEWFILE);
        if (!fh) continue;
        if (n > 0) Write(fh, out, n);
        Close(fh);
    }
    me->pr_WindowPtr = old;
}

void dock_forget_folded(int id) {
    fold_store(id, FALSE, FALSE);
}

/* Width of a tile in the row at the bottom: the icon, its frame on both sides and
 * the spacing the user chose. */
static WORD row_tile_w(const McDock *dk, WORD isz) {
    WORD w = (WORD)(isz + 2 * (WORD)dk->cfg->dock_tile_pad + (WORD)dk->cfg->dock_spacing);
    WORD min_w;
    if (label_room(dk)) {
        w = (WORD)(w + 8);
        min_w = 38;              /* room for a few letters */
    } else {
        min_w = (WORD)(isz + 2);
    }
    return (w < min_w) ? min_w : w;
}

/* The same for the column at a side, where the spacing is above and below. The
 * running mark under the icon always keeps its room. */
static WORD column_tile_h(const McDock *dk, WORD isz, WORD tx_h) {
    WORD space = (WORD)((WORD)dk->cfg->dock_spacing - 8);
    WORD h, min_h;
    if (label_room(dk)) {
        h = (WORD)(isz + tx_h + 12 + 2 * (WORD)dk->cfg->dock_tile_pad + space);
        min_h = (WORD)(isz + tx_h + 8);
    } else {
        h = (WORD)(isz + 2 * icon_margin(dk, isz) - 2 + space);
        min_h = (WORD)(isz + 6);
    }
    return (h < min_h) ? min_h : h;
}

/* Baseline of a label: as much of the tile's frame is left below the text as there is
 * above the icon. */
static WORD label_base_y(const McDock *dk, const struct RastPort *rp, WORD ty1) {
    return (WORD)(ty1 + 1 - (WORD)dk->cfg->dock_tile_pad - (rp->TxHeight - rp->TxBaseline));
}

static WORD skin_margin(McDock *dk) {
    ensure_skin(dk);
    return (effective_bg_mode(dk) == MC_BG_SKIN) ? (WORD)(dk->cfg->dock_icon_size / 4) : 0;
}

static void compute_dock_geometry(McDock *dk, struct Screen *scr, int n_items,
                                  WORD *out_x, WORD *out_y, WORD *out_w, WORD *out_h) {
    WORD sw = scr->Width;
    WORD sh = scr->Height;
    WORD bar_top = (WORD)(scr->BarHeight + 1);
    WORD tx_h = (dk->dri && dk->dri->dri_Font) ? dk->dri->dri_Font->tf_YSize : 11;
    UWORD isz = dk->cfg->dock_icon_size;
    WORD pad = dock_pad_px(dk);
    int vis_n = (n_items > 0) ? n_items : 1;
    int pin_vis = count_visible_pinned_groups(dk);
    int seps = count_user_seps(dk);
    int icons_n;
    WORD sep_w;
    /* no open windows to set apart from the pinned items */
    BOOL has_sep = (pin_vis > 0 && dk->cfg->dock_windows != MC_WINS_NONE);
    WORD dw, dh, dx, dy;

    if (isz < 20 || isz > 64) isz = 36;
    if (seps > vis_n) seps = 0;
    icons_n = vis_n - seps;
    sep_w = (WORD)(seps * USER_SEP);

    if (dk->cfg->dock_pos == MC_DOCK_BOTTOM) {
        if (dk->cfg->dock_style == MC_DOCK_MACOS) {
            WORD tile_w = row_tile_w(dk, (WORD)isz);
            dh = (WORD)(isz + (label_room(dk) ? (tx_h + 14 + 2 * (WORD)dk->cfg->dock_tile_pad)
                                                          : 2 * icon_margin(dk, (WORD)isz)) + 2 * pad);
            dw = (WORD)(icons_n * tile_w + sep_w + (has_sep ? 12 : 0) + 14 + 2 * pad);
            if (n_items == 0 && dw < 220) dw = 220;
            if (has_knob(dk)) dw = (WORD)(dw + FOLD_KNOB);
            dw = (WORD)(dw + 2 * skin_margin(dk));
            if (dw > sw - 12) dw = (WORD)(sw - 12);
            if (dw < 80) dw = 80;
            if (dk->cfg->dock_align == MC_ALIGN_START) dx = 6;
            else if (dk->cfg->dock_align == MC_ALIGN_END) dx = (WORD)(sw - dw - 6);
            else dx = (WORD)((sw - dw) / 2);
            dy = (WORD)(sh - dh);
        } else {
            WORD btn_h = (WORD)(tx_h + 8);
            WORD ideal_w;
            if (btn_h < 22) btn_h = 22;
            dh = (WORD)(btn_h + 8 + 2 * pad);
            ideal_w = (WORD)(icons_n * 165 + sep_w + (has_sep ? 12 : 0) + 12 + 2 * pad);
            if (n_items == 0 && ideal_w < 240) ideal_w = 240;
            dw = (ideal_w < sw - 12) ? ideal_w : (WORD)(sw - 12);
            if (dw < 140) dw = (sw >= 140) ? 140 : sw;
            if (dk->cfg->dock_align == MC_ALIGN_START) dx = 6;
            else if (dk->cfg->dock_align == MC_ALIGN_END) dx = (WORD)(sw - dw - 6);
            else dx = (WORD)((sw - dw) / 2);
            dy = (WORD)(sh - dh);
        }
    } else {
        WORD avail_h = (WORD)(sh - bar_top - 8);
        if (dk->cfg->dock_style == MC_DOCK_MACOS) {
            WORD tile_h = column_tile_h(dk, (WORD)isz, tx_h);
            dw = (WORD)(isz + (label_room(dk) ? 32 : 16) + 2 * tile_extra(dk) + 2 * pad);
            if (dw < 48) dw = 48;
            dh = (WORD)(icons_n * tile_h + sep_w + (has_sep ? 12 : 0) + 12 + 2 * pad);
            if (n_items == 0 && dh < 90) dh = 90;
            if (has_knob(dk)) dh = (WORD)(dh + FOLD_KNOB);
            if (dh > avail_h) dh = avail_h;
            if (dh < 64) dh = (avail_h >= 64) ? 64 : avail_h;
            dx = (dk->cfg->dock_pos == MC_DOCK_LEFT) ? 0 : (WORD)(sw - dw);
            if (dk->cfg->dock_align == MC_ALIGN_START) dy = (WORD)(bar_top + 4);
            else if (dk->cfg->dock_align == MC_ALIGN_END) dy = (WORD)(sh - dh - 4);
            else dy = (WORD)(bar_top + (avail_h - dh) / 2);
        } else {
            WORD row_h = (WORD)(tx_h + 8);
            if (row_h < 22) row_h = 22;
            dw = (WORD)(196 + 2 * pad);
            dh = (WORD)(icons_n * (row_h + 4) + sep_w + (has_sep ? 10 : 0) + 10 + 2 * pad);
            if (n_items == 0 && dh < 70) dh = 70;
            if (dh > avail_h) dh = avail_h;
            if (dh < 60) dh = (avail_h >= 60) ? 60 : avail_h;
            dx = (dk->cfg->dock_pos == MC_DOCK_LEFT) ? 0 : (WORD)(sw - dw);
            if (dk->cfg->dock_align == MC_ALIGN_START) dy = (WORD)(bar_top + 4);
            else if (dk->cfg->dock_align == MC_ALIGN_END) dy = (WORD)(sh - dh - 4);
            else dy = (WORD)(bar_top + (avail_h - dh) / 2);
        }
    }
    if (dk->dock_id) {
        /* put anywhere, but kept on the screen */
        dx = dk->free_x;
        dy = dk->free_y;
        if (dx > sw - dw) dx = (WORD)(sw - dw);
        if (dx < 0) dx = 0;
        if (dy > sh - dh) dy = (WORD)(sh - dh);
        if (dy < bar_top) dy = bar_top;
    }
    dk->fold_dx = 0;
    dk->fold_dy = 0;
    if (has_knob(dk)) {
        BOOL row = (BOOL)(dk->cfg->dock_pos == MC_DOCK_BOTTOM);
        if (!dk->folded) {
            dk->knob_first = row ? (BOOL)(dx + dw / 2 < sw / 2 - 8)
                                 : (BOOL)(dy + dh / 2 < sh / 2 - 8);
        } else {
            /* The main Dock follows its alignment also while folded. An extra one
             * keeps the knob where the user left it. */
            if (!dk->is_open && !dk->dock_id) {
                dk->knob_first = row ? (BOOL)(dx + dw / 2 < sw / 2 - 8)
                                     : (BOOL)(dy + dh / 2 < sh / 2 - 8);
            }
            if (row) {
                WORD w = (WORD)(FOLD_KNOB + 2 * pad + 8);
                dk->fold_gap = (WORD)(dw - w);
                if (!dk->knob_first) dk->fold_dx = dk->fold_gap;
                dw = w;
            } else {
                WORD h = (WORD)(FOLD_KNOB + 2 * pad + 8);
                dk->fold_gap = (WORD)(dh - h);
                if (!dk->knob_first) dk->fold_dy = dk->fold_gap;
                dh = h;
            }
            dx = (WORD)(dx + dk->fold_dx);
            dy = (WORD)(dy + dk->fold_dy);
        }
    }
    *out_x = dx;
    *out_y = dy;
    *out_w = dw;
    *out_h = dh;
}

static BOOL dock_overlaps_wb_window_unlocked(const McDock *dk, WORD dx0, WORD dy0, WORD dx1, WORD dy1) {
    struct Window *w;
    struct Task *self = FindTask(NULL);

    if (!dk->scr) return FALSE;
    for (w = dk->scr->FirstWindow; w != NULL; w = w->NextWindow) {
        if (w == dk->win || w == dk->sub_win || w == dk->tt_win ||
            w == dk->popup.win || w == dk->fl_win || w == dk->edge_win) continue;
        if (w->Flags & WFLG_BACKDROP) continue;
        /* Ignore Amigravity's own windows (Prefs, Ops, other Docks). */
        if (w->UserPort && (w->UserPort->mp_Flags & PF_ACTION) == PA_SIGNAL &&
            w->UserPort->mp_SigTask == self) continue;
        if (w->LeftEdge < dx1 && (WORD)(w->LeftEdge + w->Width) > dx0 &&
            w->TopEdge < dy1 && (WORD)(w->TopEdge + w->Height) > dy0) {
            return TRUE;
        }
    }
    return FALSE;
}

/* Uses the full (with-labels) Dock rect so shrinking never causes a bounce loop. */
static BOOL dock_wants_auto_hide_labels(McDock *dk, struct Screen *scr, int n_items) {
    WORD dx, dy, dw, dh;
    WORD save_dx, save_dy, save_gap;
    BOOL save_first, save_hid, overlaps;
    ULONG lock;

    if (!scr || !dk->cfg->dock_hide_labels_overlap ||
        dk->cfg->dock_style != MC_DOCK_MACOS ||
        !base_label_room(dk)) {
        return FALSE;
    }

    save_dx = dk->fold_dx;
    save_dy = dk->fold_dy;
    save_gap = dk->fold_gap;
    save_first = dk->knob_first;
    save_hid = dk->labels_auto_hidden;

    dk->labels_auto_hidden = FALSE;
    compute_dock_geometry(dk, scr, n_items, &dx, &dy, &dw, &dh);

    dk->fold_dx = save_dx;
    dk->fold_dy = save_dy;
    dk->fold_gap = save_gap;
    dk->knob_first = save_first;
    dk->labels_auto_hidden = save_hid;

    lock = LockIBase(0);
    overlaps = dock_overlaps_wb_window_unlocked(dk, dx, dy, (WORD)(dx + dw), (WORD)(dy + dh));
    UnlockIBase(lock);
    return overlaps;
}

/* Popups of a horizontal Dock open above it, or below when there is no room. */
static WORD above_or_below(const McDock *dk, WORD h, WORD gap) {
    WORD y = (WORD)(dk->win->TopEdge - h - gap);
    if (y < dk->scr->BarHeight + 2) y = (WORD)(dk->win->TopEdge + dk->win->Height + gap);
    return y;
}

static void apply_move_cursor(McDock *dk) {
    if (!dk->win) return;
    if (!dk->move_ptr_chip) {
        ULONG sz = (15UL + 2UL) * 4UL;
        dk->move_ptr_chip = (UWORD *)AllocMem(sz, MEMF_CHIP | MEMF_CLEAR);
        if (dk->move_ptr_chip) {
            int i;
            for (i = 0; i < 15; i++) {
                dk->move_ptr_chip[2 + i * 2] = g_move_cursor_p0[i];
                dk->move_ptr_chip[3 + i * 2] = g_move_cursor_p1[i];
            }
        }
    }
    if (dk->move_ptr_chip) {
        SetPointer(dk->win, dk->move_ptr_chip, 15, 16, -7, -7);
    }
    ModifyIDCMP(dk->win, dk->win->IDCMPFlags | IDCMP_MOUSEMOVE);
    dk->win->Flags |= WFLG_REPORTMOUSE;
}

static void clear_move_cursor(McDock *dk) {
    if (!dk->win) return;
    ClearPointer(dk->win);
    dk->win->Flags &= ~WFLG_REPORTMOUSE;
    ModifyIDCMP(dk->win, IDCMP_MOUSEBUTTONS | IDCMP_REFRESHWINDOW | IDCMP_NEWSIZE | IDCMP_RAWKEY | IDCMP_INACTIVEWINDOW);
}

static void close_tooltip(McDock *dk) {
    if (dk->tt_win) {
        rt_close_window(dk->tt_win);
        dk->tt_win = NULL;
    }
    if (dk->tt_scale_bm) {
        WaitBlit();
        FreeBitMap(dk->tt_scale_bm);
        dk->tt_scale_bm = NULL;
    }
    dk->tt_scale_w = 0;
    dk->tt_scale_h = 0;
    dk->tt_dock_idx = -1;
    dk->tt_is_preview = FALSE;
    dk->tt_leave_ticks = 0;
    dk->tt_card_count = 0;
    dk->tt_hover_card = -1;
}

/* A small triangle pointing the way the next click moves the icons. */
static void draw_knob(McDock *dk, struct RastPort *rp, WORD W, WORD H, ULONG pen) {
    BOOL row = (BOOL)(dk->cfg->dock_pos == MC_DOCK_BOTTOM);
    BOOL back = (BOOL)(dk->knob_first != dk->folded);   /* left or up */
    WORD pad = dock_pad_px(dk);
    WORD x0 = 0, y0 = 0, x1 = (WORD)(W - 1), y1 = (WORD)(H - 1);
    WORD cx, cy, k;

    if (!dk->folded) {
        if (row) {
            x0 = dk->knob_first ? (WORD)(3 + pad) : (WORD)(W - 4 - pad - FOLD_KNOB);
            x1 = (WORD)(x0 + FOLD_KNOB);
        } else {
            y0 = dk->knob_first ? (WORD)(3 + pad) : (WORD)(H - 4 - pad - FOLD_KNOB);
            y1 = (WORD)(y0 + FOLD_KNOB);
        }
    }
    cx = (WORD)((x0 + x1) / 2);
    cy = (WORD)((y0 + y1) / 2);
    /* dark or light by what really is behind it: glass shows the wallpaper */
    if (uses_rtg_rgb_compositor(dk) && dk->work_rgb) {
        const UBYTE *bg = (dk->base_ok && rp == &dk->bf.rp ? dk->base_rgb : dk->work_rgb) + ((ULONG)cy * (ULONG)W + (ULONG)cx) * 3UL;
        LONG lum = ((LONG)bg[0] * 3 + (LONG)bg[1] * 6 + (LONG)bg[2]) / 10;
        pen = (ULONG)(lum > 120 ? dk->pen_text : dk->pen_shine);
    }
    for (k = 0; k < 4; k++) {
        WORD at = back ? (WORD)(k - 2) : (WORD)(1 - k);   /* from the tip */
        if (row) d_fill_rect(rp, (WORD)(cx + at), (WORD)(cy - k), (WORD)(cx + at), (WORD)(cy + k), pen);
        else     d_fill_rect(rp, (WORD)(cx - k), (WORD)(cy + at), (WORD)(cx + k), (WORD)(cy + at), pen);
    }
    add_dhit(dk, x0, y0, x1, y1, DHIT_FOLD, 0);
}

/* ---- Drawing only the icons that changed ----
 *
 * The empty panel is kept, and for each item a number made of all that decides how it
 * looks. While the panel and the places of the items stay, only the items with another
 * number are drawn again, each in its own column of the Dock. */

static ULONG hash_more(ULONG h, const void *data, ULONG bytes) {
    const UBYTE *p = (const UBYTE *)data;
    for (; bytes >= 4; bytes -= 4, p += 4) {
        ULONG v;
        __builtin_memcpy(&v, p, 4);
        h = (h ^ v) * 16777619UL;
        h ^= h >> 15;
    }
    for (; bytes > 0; bytes--) h = (h ^ *p++) * 16777619UL;
    return h;
}

/* The next drawing starts from nothing: what is behind the Dock or a colour changed. */
static void dock_touch(McDock *dk) {
    dk->base_ok = FALSE;
    dk->drawn_ok = FALSE;
}

static void free_dock_base(McDock *dk) {
    dock_touch(dk);
    if (dk->base_rgb) FreeVec(dk->base_rgb);
    dk->base_rgb = NULL;
    dk->base_cap = 0;
    if (dk->base_bm) {
        WaitBlit();
        FreeBitMap(dk->base_bm);
        dk->base_bm = NULL;
    }
}

/* Leaves the empty panel in work_rgb, or in rp on a planar screen. keep: also for later,
 * but on a planar screen that waits for planar_base(). */
static void draw_panel(McDock *dk, const McBgParams *bp, struct RastPort *rp, WORD W, WORD H,
                       BOOL use_rgb, BOOL keep, ULONG key) {
    ULONG bytes = (ULONG)W * (ULONG)H * 3UL;

    if (!use_rgb) {
        render_non_rtg_panel_bg(dk, bp, rp, W, H);
        return;
    }
    if (keep && dk->base_ok && dk->base_key == key) {
        ensure_work_rgb(dk, W, H);
        if (dk->work_rgb) CopyMem(dk->base_rgb, dk->work_rgb, bytes);
        return;
    }
    build_bg_into_work_p(dk, bp, W, H);
    if (!keep) return;

    dk->base_ok = FALSE;
    if (!dk->work_rgb) return;
    if (dk->base_cap < bytes) {
        if (dk->base_rgb) FreeVec(dk->base_rgb);
        dk->base_rgb = (UBYTE *)AllocVec(bytes, MEMF_PUBLIC);
        dk->base_cap = dk->base_rgb ? bytes : 0;
    }
    if (!dk->base_rgb) return;
    CopyMem(dk->work_rgb, dk->base_rgb, bytes);
    dk->base_key = key;
    dk->base_ok = TRUE;
}

/* The empty panel in a bitmap of its own. Only made once one icon alone has to be drawn:
 * it takes Chip memory, and time that the first drawing of the Dock should not need. */
static BOOL planar_base(McDock *dk, const McBgParams *bp, struct RastPort *rp, WORD W, WORD H, ULONG key) {
    struct RastPort brp;

    if (dk->base_ok && dk->base_key == key) return TRUE;
    dk->base_ok = FALSE;
    if (dk->base_bm && (dk->base_w != W || dk->base_h != H)) {
        WaitBlit();
        FreeBitMap(dk->base_bm);
        dk->base_bm = NULL;
    }
    if (!dk->base_bm) {
        dk->base_bm = AllocBitMap((ULONG)W, (ULONG)H, GetBitMapAttr(rp->BitMap, BMA_DEPTH),
                                  BMF_MINPLANES, rp->BitMap);
        if (!dk->base_bm) return FALSE;
        dk->base_w = W;
        dk->base_h = H;
    }
    InitRastPort(&brp);
    brp.BitMap = dk->base_bm;
    render_non_rtg_panel_bg(dk, bp, &brp, W, H);
    dk->base_key = key;
    dk->base_ok = TRUE;
    return TRUE;
}

/* The empty panel back into the columns x0..x1. */
static void restore_panel(McDock *dk, struct RastPort *rp, WORD x0, WORD x1, WORD W, WORD H, BOOL use_rgb) {
    WORD y;
    if (!use_rgb) {
        BltBitMapRastPort(dk->base_bm, x0, 0, rp, x0, 0, (WORD)(x1 - x0 + 1), H, 0xC0);
        return;
    }
    for (y = 0; y < H; y++) {
        ULONG at = ((ULONG)y * (ULONG)W + (ULONG)x0) * 3UL;
        CopyMem(dk->base_rgb + at, dk->work_rgb + at, (ULONG)(x1 - x0 + 1) * 3UL);
    }
}

/* All that decides how one item looks. */
static ULONG item_look(McDock *dk, McDockGroup *g, const McCachedIcon *ic, const char *label, BOOL moving) {
    McDockPlug *p = g->is_mc_icon ? &dk->ops_icon : group_plug(dk, g);
    ULONG v[8];

    v[0] = ((ULONG)(g->is_separator != 0) << 7) | ((ULONG)(g->is_active != 0) << 6) | ((ULONG)(moving != 0) << 5) |
           ((ULONG)(g->is_subdock != 0) << 4) | ((ULONG)(g->is_mc_icon != 0) << 3) | ((ULONG)(g->is_pinned != 0) << 2);
    if (g->is_pinned && dk->launching_active && g->pinned_idx == dk->launching_pinned_idx) {
        v[0] |= 0x100UL | ((ULONG)dk->launch_phase << 16);
    }
    v[1] = (ULONG)indicator_count(g);
    v[2] = (ULONG)ic->rgba_large;
    v[3] = (ULONG)ic->bm_large;
    v[4] = (ULONG)ic->mask_large;
    v[5] = p ? p->pictures : 0;
    v[6] = (ULONG)p;
    v[7] = 0;
    return hash_more(hash_more(2166136261UL, v, sizeof(v)), label, rt_strlen(label));
}

static const char *item_label(const McDock *dk, const McDockGroup *g) {
    if (g->is_separator || !shows_label(dk, g)) return "";
    return (g->is_pinned || g->count > 1) ? g->display_name : dk->wins.items[g->rep_idx].title;
}

/* TRUE: only some of the items had to be drawn. */
static BOOL draw_dock_into_rp(McDock *dk, struct RastPort *rp, WORD W, WORD H) {
    static ULONG look[MC_MAX_DOCK_ITEMS];
    static BOOL fresh[MC_MAX_DOCK_ITEMS];    /* which items to draw */
    BOOL mine = (BOOL)(rp == &dk->bf.rp);    /* the picture that is kept */
    BOOL some = FALSE;
    ULONG key;
    int i, n;
    int pin_vis;
    UWORD isz;
    WORD pad = dock_pad_px(dk);
    BOOL use_rgb;
    BOOL light_txt;
    ULONG txt_pen;

    McBgParams bgp;

    if (!dk || !dk->scr || !rp || W <= 0 || H <= 0) return FALSE;
    dk->dirty_x0 = 0;
    dk->dirty_x1 = (WORD)(W - 1);
    n = dk->group_count;
    if (n > MC_MAX_DOCK_ITEMS) n = MC_MAX_DOCK_ITEMS;
    pin_vis = count_visible_pinned_groups(dk);
    isz = dk->cfg->dock_icon_size;
    if (isz < 20 || isz > 64) isz = 36;

    ensure_wallpaper_loaded(dk);
    resolve_dock_bg_params(dk, &bgp);
    use_rgb = uses_rtg_rgb_compositor(dk);
    light_txt = text_should_be_light_p(dk, &bgp);
    txt_pen = light_txt ? (ULONG)dk->pen_shine : (ULONG)dk->pen_text;
    g_light_ink = light_txt;
    dplug_set_ink(&dk->plugs, dk->cfg->dock_label_custom_color
                  ? 0xFF000000UL | ((ULONG)dk->cfg->dock_label_r << 16) | ((ULONG)dk->cfg->dock_label_g << 8) |
                    dk->cfg->dock_label_b
                  : light_txt ? 0xFFFFFFFFUL : 0xFF101418UL);

    clear_dhits(dk);
    memset(g_dock_cached, 0, sizeof(McCachedIcon) * (ULONG)(n > 0 ? n : 1));
#define cached g_dock_cached

    key = hash_more(2166136261UL, dk->cfg, sizeof(*dk->cfg));
    key = hash_more(key, &dk->labels_auto_hidden, sizeof(dk->labels_auto_hidden));
    key = hash_more(key, &bgp, sizeof(bgp));
    key = hash_more(key, &dk->pen_bg, (ULONG)((UBYTE *)&dk->active_allocated - (UBYTE *)&dk->pen_bg));
    key = hash_more(key, &W, sizeof(W));
    key = hash_more(key, &H, sizeof(H));
    if (dk->cfg->dock_pos != MC_DOCK_BOTTOM || dk->cfg->dock_style != MC_DOCK_MACOS ||
        (has_knob(dk) && dk->folded)) {
        for (i = 0; i < dk->plugs.count; i++) {   /* until it is drawn again */
            dk->plugs.slot[i].live_ok = FALSE;
            dk->plugs.slot[i].live_flat = FALSE;
            dk->plugs.slot[i].live_sz = 0;
        }
        if (mine) dk->drawn_ok = FALSE;
        draw_panel(dk, &bgp, rp, W, H, use_rgb, mine, key);
    }

    if (has_knob(dk) && dk->folded) {
        if (use_rgb && dk->work_rgb) {
            gfx_write_rgb(dk->work_rgb, (UWORD)((ULONG)W * 3UL), rp, 0, 0, (UWORD)W, (UWORD)H);
        }
        draw_knob(dk, rp, W, H, txt_pen);
        return FALSE;
    }

    if (dk->cfg->dock_pos == MC_DOCK_BOTTOM) {
        if (dk->cfg->dock_style == MC_DOCK_MACOS) {
            WORD knob = has_knob(dk) ? FOLD_KNOB : 0;
            WORD lead = dk->knob_first ? knob : 0;
            WORD margin = skin_margin(dk);
            WORD x = (WORD)(7 + pad + lead + margin);
            WORD avail_w = (WORD)(W - 2 * (7 + pad + margin) - knob);
            WORD tile_w = row_tile_w(dk, (WORD)isz);
            BOOL show_sep = (pin_vis > 0 && dk->cfg->dock_windows != MC_WINS_NONE);
            int seps = count_user_seps(dk);
            int icons = n - seps;
            WORD usable = (WORD)(avail_w - (show_sep ? 12 : 0) - seps * USER_SEP);
            int fit = (icons > 0) ? (usable / tile_w) : 0;
            int max_items, shown = 0;
            WORD sep_x = -1;

            if (fit > icons) fit = icons;
            if (icons > 0 && fit < icons) {
                tile_w = (WORD)(usable / icons);
                if (tile_w < (WORD)(isz + 2)) tile_w = (WORD)(isz + 2);
                fit = usable / tile_w;
                if (fit > icons) fit = icons;
            }
            /* how many items that is, separators included */
            for (max_items = 0; max_items < n; max_items++) {
                if (!dk->groups[max_items].is_separator) {
                    if (shown == fit) break;
                    shown++;
                }
            }
            /* a short extra Dock keeps its minimum width: icons in the middle */
            if (dk->dock_id && max_items > 0) x = (WORD)(lead + (W - knob - (shown * tile_w + (max_items - shown) * USER_SEP - 3)) / 2);

            /* What is new since the last time? */
            {
                ULONG v[8], full_key;
                BOOL any = FALSE;

                for (i = 0; i < max_items; i++) {
                    McDockGroup *g = &dk->groups[i];
                    BOOL is_moving = (g->is_pinned &&
                                      ((dk->drag_active && (g->pinned_idx == dk->drag_pinned_idx || g->pinned_idx == dk->trash_pidx)) ||
                                       (dk->move_pick_active && g->pinned_idx == dk->move_pinned_idx)));
                    if (!g->is_separator) fetch_group_icon(dk, g, isz, &cached[i]);
                    look[i] = item_look(dk, g, &cached[i], item_label(dk, g), is_moving);
                }
                v[0] = icon_cache_age();
                v[1] = ((ULONG)n << 16) | (ULONG)max_items;
                v[2] = ((ULONG)(UWORD)x << 16) | (ULONG)(UWORD)tile_w;
                v[3] = ((ULONG)pin_vis << 16) | (ULONG)show_sep;
                v[4] = txt_pen;
                v[5] = (ULONG)rp->Font;
                v[6] = (ULONG)rp->BitMap;
                v[7] = (ULONG)dk->sep_argb;
                full_key = hash_more(key, v, sizeof(v));

                some = mine && dk->drawn_ok && dk->drawn_key == full_key && max_items > 0 &&
                       (!use_rgb || (dk->base_ok && dk->base_key == key && dk->work_rgb));
                for (i = 0; i < max_items; i++) {
                    fresh[i] = (BOOL)(!some || look[i] != dk->drawn_look[i]);
                    if (fresh[i]) any = TRUE;
                    if (some && fresh[i] && dk->groups[i].is_separator) some = FALSE;
                }
                if (some && any && !use_rgb && !planar_base(dk, &bgp, rp, W, H, key)) some = FALSE;
                if (!some) {
                    for (i = 0; i < max_items; i++) fresh[i] = TRUE;
                    for (i = 0; i < dk->plugs.count; i++) {   /* until it is drawn again */
                        dk->plugs.slot[i].live_ok = FALSE;
                        dk->plugs.slot[i].live_flat = FALSE;
                        dk->plugs.slot[i].live_sz = 0;
                    }
                    draw_panel(dk, &bgp, rp, W, H, use_rgb, mine, key);
                } else {
                    dk->dirty_x0 = W;
                    dk->dirty_x1 = -1;
                    if (use_rgb) ensure_work_rgb(dk, W, H);
                }
                if (mine) {
                    for (i = 0; i < max_items; i++) dk->drawn_look[i] = look[i];
                    dk->drawn_key = full_key;
                    dk->drawn_ok = TRUE;
                }
            }

            /* Pass 1: compute geometry & composite RGBA into work_rgb (if RTG RGB mode) */
            if (n > 0) {
                WORD cur_x = x;
                for (i = 0; i < max_items; i++) {
                    McDockGroup *g = &dk->groups[i];
                    WORD tx0, tx1, ty0, ty1, ix, iy;
                    BOOL is_moving = (g->is_pinned &&
                                      ((dk->drag_active && (g->pinned_idx == dk->drag_pinned_idx || g->pinned_idx == dk->trash_pidx)) ||
                                       (dk->move_pick_active && g->pinned_idx == dk->move_pinned_idx)));

                    if (show_sep && i == pin_vis) {
                        sep_x = cur_x;
                        add_dhit(dk, cur_x, (WORD)(2 + pad), (WORD)(cur_x + 11), (WORD)(H - 3 - pad), DHIT_SEPARATOR, 0);
                        cur_x = (WORD)(cur_x + 12);
                    }

                    if (g->is_separator) {
                        add_dhit(dk, cur_x, (WORD)(2 + pad), (WORD)(cur_x + USER_SEP - 1), (WORD)(H - 3 - pad),
                                 DHIT_WIN_ITEM, (WORD)i);
                        if (use_rgb && dk->work_rgb && is_moving) {
                            shade_rect_in_work(dk->work_rgb, W, H, cur_x, (WORD)(2 + pad), (WORD)(cur_x + USER_SEP - 1),
                                               (WORD)(H - 3 - pad), 255, 200, 60, 95);
                        }
                        cur_x = (WORD)(cur_x + USER_SEP);
                        continue;
                    }

                    tx0 = cur_x;
                    tx1 = (WORD)(tx0 + tile_w - 3);
                    ty0 = (WORD)((label_room(dk) ? 3 : 2) + pad);
                    ty1 = (WORD)(H - (label_room(dk) ? 4 : 3) - pad);
                    ix = (WORD)(tx0 + (tile_w - 3 - (WORD)isz) / 2);
                    iy = row_icon_y(dk, H, (WORD)isz, shows_label(dk, g));

                    add_dhit(dk, tx0, ty0, tx1, ty1, DHIT_WIN_ITEM, (WORD)i);
                    if (!fresh[i]) {
                        cur_x = (WORD)(cur_x + tile_w);
                        continue;
                    }
                    if (some) {
                        WORD end = (WORD)(tx0 + tile_w - 1);
                        if (end > W - 1) end = (WORD)(W - 1);
                        restore_panel(dk, rp, tx0, end, W, H, use_rgb);
                        if (tx0 < dk->dirty_x0) dk->dirty_x0 = tx0;
                        if (end > dk->dirty_x1) dk->dirty_x1 = end;
                    }
                    if (use_rgb && dk->work_rgb) {
                        shade_tile(dk, W, H, tx0, ty0, tx1, ty1, is_moving,
                                   g->is_pinned && dk->launching_active && g->pinned_idx == dk->launching_pinned_idx,
                                   g->is_active);
                        if (dk->cfg->dock_transparent_icons && cached[i].rgba_large) {
                            blend_group_icon(dk, g, W, H, ix, iy, cached[i].rgba_large, isz);
                        }
                    }
                    cur_x = (WORD)(cur_x + tile_w);
                }
                if (show_sep && pin_vis >= max_items && sep_x < 0) {
                    sep_x = cur_x;
                    add_dhit(dk, cur_x, (WORD)(2 + pad), (WORD)(cur_x + 11), (WORD)(H - 3 - pad), DHIT_SEPARATOR, 0);
                }
            }

            if (use_rgb && dk->work_rgb && !some) {
                gfx_write_rgb(dk->work_rgb, (UWORD)((ULONG)W * 3UL), rp, 0, 0, (UWORD)W, (UWORD)H);
            } else if (use_rgb && dk->work_rgb) {
                for (i = 0; i < dk->num_dhits; i++) {
                    const DockHit *h = &dk->dhits[i];
                    WORD w = tile_w;
                    if (h->kind != DHIT_WIN_ITEM || !fresh[h->index] || dk->groups[h->index].is_separator) continue;
                    if (h->x0 + w > W) w = (WORD)(W - h->x0);
                    gfx_write_rgb(dk->work_rgb + (ULONG)h->x0 * 3UL, (UWORD)((ULONG)W * 3UL), rp,
                                  (UWORD)h->x0, 0, (UWORD)w, (UWORD)H);
                }
            }

            /* Pass 2: draw vector overlays, labels, non-RTG icons, dots & launch clock */
            if (n == 0) {
                d_text_clipped(rp, (WORD)(12 + pad), (WORD)(H / 2 + 3),
                               mc_str(MC_MSG_DOCK_DROP_HINT), (WORD)(W - 24 - 2 * pad), txt_pen);
            } else {
                WORD cur_x = x;
                for (i = 0; i < max_items; i++) {
                    McDockGroup *g = &dk->groups[i];
                    WORD tx0, tx1, ty0, ty1, ix, iy, dot_x, dot_y, lbl_y;
                    const char *short_lbl;
                    BOOL is_moving = (g->is_pinned &&
                                      ((dk->drag_active && (g->pinned_idx == dk->drag_pinned_idx || g->pinned_idx == dk->trash_pidx)) ||
                                       (dk->move_pick_active && g->pinned_idx == dk->move_pinned_idx)));
                    BOOL is_launching = (g->is_pinned && dk->launching_active &&
                                         g->pinned_idx == dk->launching_pinned_idx);

                    if (show_sep && i == pin_vis) {
                        WORD lx = (WORD)(cur_x + 5);
                        if (!some) draw_separator(dk, rp, TRUE, lx, (WORD)(6 + pad), (WORD)(H - 7 - pad));
                        cur_x = (WORD)(cur_x + 12);
                    }

                    if (g->is_separator) {
                        if (!some) draw_separator(dk, rp, TRUE, (WORD)(cur_x + 5), (WORD)(6 + pad), (WORD)(H - 7 - pad));
                        cur_x = (WORD)(cur_x + USER_SEP);
                        continue;
                    }

                    if (!fresh[i]) {
                        cur_x = (WORD)(cur_x + tile_w);
                        continue;
                    }

                    tx0 = cur_x;
                    tx1 = (WORD)(tx0 + tile_w - 3);
                    ty0 = (WORD)((label_room(dk) ? 3 : 2) + pad);
                    ty1 = (WORD)(H - (label_room(dk) ? 4 : 3) - pad);
                    ix = (WORD)(tx0 + (tile_w - 3 - (WORD)isz) / 2);
                    iy = row_icon_y(dk, H, (WORD)isz, shows_label(dk, g));
                    dot_x = (WORD)(tx0 + (tile_w - 3) / 2);
                    dot_y = mark_top(dk, iy, (WORD)isz, shows_label(dk, g));
                    lbl_y = label_base_y(dk, rp, ty1);
                    short_lbl = (g->is_pinned || g->count > 1)
                                ? g->display_name
                                : dk->wins.items[g->rep_idx].title;

                    frame_tile(dk, rp, use_rgb && dk->work_rgb, tx0, ty0, tx1, ty1, is_moving, is_launching, g->is_active);

                    if (use_rgb && dk->cfg->dock_transparent_icons && cached[i].rgba_large) {
                        /* alpha-composited into work_rgb in Pass 1 */
                    } else if (cached[i].bm_large) {
                        blit_group_icon(dk, g, rp, &cached[i], FALSE, ix, iy, isz);
                    } else if (g->is_mc_icon) {
                        draw_mc_mini_icon(dk, rp, ix, iy, (WORD)isz);
                    } else {
                        draw_fallback_win_icon(dk, rp, ix, iy, (WORD)isz);
                    }

                    if (g->is_subdock) {
                        draw_subdock_badge(dk, rp, (WORD)(ix + (WORD)isz), iy);
                    }
                    if (is_launching) {
                        draw_amiga_launch_clock(dk, rp, (WORD)(ix + (WORD)isz), iy, dk->launch_phase);
                    }

                    draw_running_dots(dk, rp, dot_x, dot_y,
                                      indicator_count(g),
                                      g->is_active, is_launching, dk->launch_phase);
                    if (shows_label(dk, g)) {
                        d_text_icon_label(dk, rp, (WORD)(tx0 + 3), lbl_y, short_lbl, (WORD)(tile_w - 8), txt_pen);
                    }

                    cur_x = (WORD)(cur_x + tile_w);
                }
                if (sep_x >= 0 && pin_vis >= max_items && !some) {
                    WORD lx = (WORD)(sep_x + 5);
                    draw_separator(dk, rp, TRUE, lx, (WORD)(6 + pad), (WORD)(H - 7 - pad));
                }
            }
        } else {
            /* BOTTOM + TASKBAR */
            WORD btn_h = (WORD)(H - 8 - 2 * pad);
            WORD x = (WORD)(6 + pad);
            WORD avail_w = (WORD)(W - 2 * (6 + pad) - (pin_vis > 0 ? 12 : 0));
            int seps = count_user_seps(dk);
            WORD item_w = (n > seps) ? (WORD)((avail_w - seps * USER_SEP) / (n - seps)) : 190;
            if (item_w > 190) item_w = 190;
            if (item_w < 46) item_w = 46;

            if (use_rgb && dk->work_rgb) {
                WORD px = x;
                for (i = 0; i < n && px + (dk->groups[i].is_separator ? USER_SEP : 46) <= W - 4 - pad; i++) {
                    McDockGroup *g = &dk->groups[i];
                    WORD x1, y0, y1, iy;
                    BOOL is_moving = (g->is_pinned &&
                                      ((dk->drag_active && (g->pinned_idx == dk->drag_pinned_idx || g->pinned_idx == dk->trash_pidx)) ||
                                       (dk->move_pick_active && g->pinned_idx == dk->move_pinned_idx)));
                    if (pin_vis > 0 && i == pin_vis) {
                        px = (WORD)(px + 10);
                    }
                    if (g->is_separator) {
                        px = (WORD)(px + USER_SEP);
                        continue;
                    }
                    x1 = (WORD)(px + item_w - 4);
                    y0 = (WORD)(4 + pad);
                    y1 = (WORD)(y0 + btn_h - 1);
                    iy = (WORD)(y0 + (btn_h - MC_ICON_SMALL_SZ) / 2);
                    if (x1 > W - 5 - pad) x1 = (WORD)(W - 5 - pad);

                    if (is_moving) {
                        shade_rect_in_work(dk->work_rgb, W, H, px, y0, x1, y1, 255, 200, 60, 95);
                    } else if (g->is_active) {
                        shade_rect_in_work(dk->work_rgb, W, H, px, y0, x1, y1, 255, 255, 255, 48);
                    }
                    fetch_group_icon(dk, g, isz, &cached[i]);
                    if (dk->cfg->dock_transparent_icons && cached[i].rgba_small) {
                        blend_group_icon(dk, g, W, H, (WORD)(px + 4), iy, cached[i].rgba_small, MC_ICON_SMALL_SZ);
                    }
                    px = (WORD)(x1 + 4);
                }
                gfx_write_rgb(dk->work_rgb, (UWORD)((ULONG)W * 3UL), rp, 0, 0, (UWORD)W, (UWORD)H);
            }

            if (n == 0) {
                d_text_clipped(rp, (WORD)(10 + pad), (WORD)(4 + pad + (btn_h - rp->TxHeight) / 2 + rp->TxBaseline),
                               mc_str(MC_MSG_DOCK_DROP_HINT), avail_w, txt_pen);
            } else {
                for (i = 0; i < n && x + (dk->groups[i].is_separator ? USER_SEP : 46) <= W - 4 - pad; i++) {
                    McDockGroup *g = &dk->groups[i];
                    char lbl[64];
                    WORD x1, y0, y1, iy, base_y;
                    BOOL is_moving = (g->is_pinned &&
                                      ((dk->drag_active && (g->pinned_idx == dk->drag_pinned_idx || g->pinned_idx == dk->trash_pidx)) ||
                                       (dk->move_pick_active && g->pinned_idx == dk->move_pinned_idx)));

                    if (pin_vis > 0 && i == pin_vis) {
                        add_dhit(dk, x, (WORD)(2 + pad), (WORD)(x + 9), (WORD)(H - 3 - pad), DHIT_SEPARATOR, 0);
                        draw_separator(dk, rp, TRUE, (WORD)(x + 4), (WORD)(5 + pad), (WORD)(H - 6 - pad));
                        x = (WORD)(x + 10);
                    }

                    if (g->is_separator) {
                        add_dhit(dk, x, (WORD)(2 + pad), (WORD)(x + USER_SEP - 1), (WORD)(H - 3 - pad), DHIT_WIN_ITEM, (WORD)i);
                        draw_separator(dk, rp, TRUE, (WORD)(x + 5), (WORD)(5 + pad), (WORD)(H - 6 - pad));
                        x = (WORD)(x + USER_SEP);
                        continue;
                    }

                    x1 = (WORD)(x + item_w - 4);
                    y0 = (WORD)(4 + pad);
                    y1 = (WORD)(y0 + btn_h - 1);
                    iy = (WORD)(y0 + (btn_h - MC_ICON_SMALL_SZ) / 2);
                    base_y = (WORD)(y0 + (btn_h - rp->TxHeight) / 2 + rp->TxBaseline);
                    if (x1 > W - 5 - pad) x1 = (WORD)(W - 5 - pad);

                    if (!use_rgb) {
                        d_fill_rect(rp, x, y0, x1, y1, g->is_active ? dk->pen_fill : dk->pen_bg);
                    }
                    if (is_moving) {
                        d_bevel(rp, x, y0, x1, y1, dk->pen_launch, dk->pen_launch, FALSE);
                    } else {
                        d_bevel(rp, x, y0, x1, y1, dk->pen_shine, dk->pen_shadow, g->is_active);
                    }
                    add_dhit(dk, x, y0, x1, y1, DHIT_WIN_ITEM, (WORD)i);

                    if (!use_rgb) fetch_group_icon(dk, g, isz, &cached[i]);
                    if (use_rgb && dk->cfg->dock_transparent_icons && cached[i].rgba_small) {
                        /* alpha-composited into work_rgb in Pass 1 */
                    } else if (cached[i].bm_small) {
                        blit_group_icon(dk, g, rp, &cached[i], TRUE, (WORD)(x + 4), iy, MC_ICON_SMALL_SZ);
                    } else if (g->is_mc_icon) {
                        draw_mc_mini_icon(dk, rp, (WORD)(x + 4), iy, MC_ICON_SMALL_SZ);
                    } else {
                        draw_fallback_win_icon(dk, rp, (WORD)(x + 4), iy, MC_ICON_SMALL_SZ);
                    }
                    if (indicator_count(g) > 0) {
                        d_fill_rect(rp, (WORD)(x + 4), (WORD)(y1 - 2), (WORD)(x + 21), (WORD)(y1 - 1),
                                    g->is_active ? (ULONG)dk->pen_active : (ULONG)dk->pen_dot);
                    }
                    format_group_label(dk, g, lbl, sizeof(lbl));
                    d_text_dock_label(dk, rp, (WORD)(x + 4 + MC_ICON_SMALL_SZ + 5), base_y,
                                      lbl, (WORD)(x1 - x - MC_ICON_SMALL_SZ - 12),
                                      (!use_rgb && g->is_active) ? dk->pen_filltext : txt_pen);
                    x = (WORD)(x1 + 4);
                }
            }
        }
    } else {
        /* MC_DOCK_RIGHT */
        if (dk->cfg->dock_style == MC_DOCK_MACOS) {
            WORD knob = has_knob(dk) ? FOLD_KNOB : 0;
            WORD y = (WORD)(6 + pad + (dk->knob_first ? knob : 0));
            WORD y_end = (WORD)(H - 4 - pad - (dk->knob_first ? 0 : knob));
            WORD tile_h = column_tile_h(dk, (WORD)isz, (WORD)rp->TxHeight);

            if (use_rgb && dk->work_rgb) {
                WORD cy = y;
                for (i = 0; i < n && cy + (dk->groups[i].is_separator ? USER_SEP : tile_h) <= y_end; i++) {
                    McDockGroup *g = &dk->groups[i];
                    WORD tx0 = (WORD)(4 + pad), tx1 = (WORD)(W - 5 - pad), ty0, ty1, ix, iy;
                    BOOL is_moving = (g->is_pinned &&
                                      ((dk->drag_active && (g->pinned_idx == dk->drag_pinned_idx || g->pinned_idx == dk->trash_pidx)) ||
                                       (dk->move_pick_active && g->pinned_idx == dk->move_pinned_idx)));
                    if (pin_vis > 0 && i == pin_vis) {
                        add_dhit(dk, (WORD)(2 + pad), cy, (WORD)(W - 3 - pad), (WORD)(cy + 9), DHIT_SEPARATOR, 0);
                        cy = (WORD)(cy + 10);
                    }
                    if (g->is_separator) {
                        add_dhit(dk, (WORD)(2 + pad), cy, (WORD)(W - 3 - pad), (WORD)(cy + USER_SEP - 1), DHIT_WIN_ITEM, (WORD)i);
                        if (is_moving) {
                            shade_rect_in_work(dk->work_rgb, W, H, (WORD)(2 + pad), cy, (WORD)(W - 3 - pad),
                                               (WORD)(cy + USER_SEP - 1), 255, 200, 60, 95);
                        }
                        cy = (WORD)(cy + USER_SEP);
                        continue;
                    }
                    ty0 = cy;
                    ty1 = (WORD)(cy + tile_h - 3);
                    ix = (WORD)(tx0 + (tx1 - tx0 + 1 - (WORD)isz) / 2);
                    iy = column_icon_y(dk, ty0, tile_h, (WORD)isz, shows_label(dk, g));
                    add_dhit(dk, tx0, ty0, tx1, ty1, DHIT_WIN_ITEM, (WORD)i);
                    fetch_group_icon(dk, g, isz, &cached[i]);
                    shade_tile(dk, W, H, tx0, ty0, tx1, ty1, is_moving,
                               g->is_pinned && dk->launching_active && g->pinned_idx == dk->launching_pinned_idx,
                               g->is_active);
                    if (dk->cfg->dock_transparent_icons && cached[i].rgba_large) {
                        blend_group_icon(dk, g, W, H, ix, iy, cached[i].rgba_large, isz);
                    }
                    cy = (WORD)(cy + tile_h);
                }
                gfx_write_rgb(dk->work_rgb, (UWORD)((ULONG)W * 3UL), rp, 0, 0, (UWORD)W, (UWORD)H);
            }

            if (n == 0) {
                d_text_clipped(rp, (WORD)(5 + pad), (WORD)(H / 2), mc_str(MC_MSG_DOCK_DROP_SHORT), (WORD)(W - 10 - 2 * pad), txt_pen);
            } else {
                for (i = 0; i < n && y + (dk->groups[i].is_separator ? USER_SEP : tile_h) <= y_end; i++) {
                    McDockGroup *g = &dk->groups[i];
                    WORD tx0 = (WORD)(4 + pad), tx1 = (WORD)(W - 5 - pad), ty0, ty1, ix, iy, dot_x, dot_y, lbl_y;
                    const char *short_lbl;
                    BOOL is_moving = (g->is_pinned &&
                                      ((dk->drag_active && (g->pinned_idx == dk->drag_pinned_idx || g->pinned_idx == dk->trash_pidx)) ||
                                       (dk->move_pick_active && g->pinned_idx == dk->move_pinned_idx)));
                    BOOL is_launching = (g->is_pinned && dk->launching_active &&
                                         g->pinned_idx == dk->launching_pinned_idx);

                    if (pin_vis > 0 && i == pin_vis) {
                        if (!use_rgb) add_dhit(dk, (WORD)(2 + pad), y, (WORD)(W - 3 - pad), (WORD)(y + 9), DHIT_SEPARATOR, 0);
                        draw_separator(dk, rp, FALSE, (WORD)(y + 4), (WORD)(6 + pad), (WORD)(W - 7 - pad));
                        y = (WORD)(y + 10);
                    }

                    if (g->is_separator) {
                        if (!use_rgb) {
                            add_dhit(dk, (WORD)(2 + pad), y, (WORD)(W - 3 - pad), (WORD)(y + USER_SEP - 1), DHIT_WIN_ITEM, (WORD)i);
                        }
                        draw_separator(dk, rp, FALSE, (WORD)(y + 5), (WORD)(6 + pad), (WORD)(W - 7 - pad));
                        y = (WORD)(y + USER_SEP);
                        continue;
                    }

                    ty0 = y;
                    ty1 = (WORD)(y + tile_h - 3);
                    ix = (WORD)(tx0 + (tx1 - tx0 + 1 - (WORD)isz) / 2);
                    iy = column_icon_y(dk, ty0, tile_h, (WORD)isz, shows_label(dk, g));
                    dot_x = (WORD)(tx0 + (tx1 - tx0 + 1) / 2);
                    dot_y = mark_top(dk, iy, (WORD)isz, shows_label(dk, g));
                    if (!shows_label(dk, g) && dot_y > ty0 + tile_h - 4) dot_y = (WORD)(ty0 + tile_h - 4);
                    lbl_y = (WORD)(label_base_y(dk, rp, ty1) - 1);
                    short_lbl = (g->is_pinned || g->count > 1)
                                ? g->display_name
                                : dk->wins.items[g->rep_idx].title;

                    if (!use_rgb) {
                        add_dhit(dk, tx0, ty0, tx1, ty1, DHIT_WIN_ITEM, (WORD)i);
                        fetch_group_icon(dk, g, isz, &cached[i]);
                    }

                    frame_tile(dk, rp, use_rgb && dk->work_rgb, tx0, ty0, tx1, ty1, is_moving, is_launching, g->is_active);

                    if (use_rgb && dk->cfg->dock_transparent_icons && cached[i].rgba_large) {
                        /* alpha-composited into work_rgb in Pass 1 */
                    } else if (cached[i].bm_large) {
                        blit_group_icon(dk, g, rp, &cached[i], FALSE, ix, iy, isz);
                    } else if (g->is_mc_icon) {
                        draw_mc_mini_icon(dk, rp, ix, iy, (WORD)isz);
                    } else {
                        draw_fallback_win_icon(dk, rp, ix, iy, (WORD)isz);
                    }

                    if (g->is_subdock) {
                        draw_subdock_badge(dk, rp, (WORD)(ix + (WORD)isz), iy);
                    }
                    if (is_launching) {
                        draw_amiga_launch_clock(dk, rp, (WORD)(ix + (WORD)isz), iy, dk->launch_phase);
                    }

                    draw_running_dots(dk, rp, dot_x, dot_y,
                                      indicator_count(g),
                                      g->is_active, is_launching, dk->launch_phase);
                    if (shows_label(dk, g)) {
                        d_text_icon_label(dk, rp, (WORD)(tx0 + 3), lbl_y, short_lbl, (WORD)(tx1 - tx0 - 5), txt_pen);
                    }

                    y = (WORD)(y + tile_h);
                }
            }
        } else {
            /* RIGHT + TASKBAR */
            WORD row_h = (WORD)(rp->TxHeight + 8);
            WORD y = (WORD)(5 + pad);
            if (row_h < 22) row_h = 22;

            if (use_rgb && dk->work_rgb) {
                WORD py = y;
                for (i = 0; i < n && py + (dk->groups[i].is_separator ? USER_SEP : row_h) <= H - 4 - pad; i++) {
                    McDockGroup *g = &dk->groups[i];
                    WORD x0 = (WORD)(5 + pad), x1 = (WORD)(W - 6 - pad), y1, iy;
                    BOOL is_moving = (g->is_pinned &&
                                      ((dk->drag_active && (g->pinned_idx == dk->drag_pinned_idx || g->pinned_idx == dk->trash_pidx)) ||
                                       (dk->move_pick_active && g->pinned_idx == dk->move_pinned_idx)));
                    if (pin_vis > 0 && i == pin_vis) {
                        py = (WORD)(py + 9);
                    }
                    if (g->is_separator) {
                        py = (WORD)(py + USER_SEP);
                        continue;
                    }
                    y1 = (WORD)(py + row_h - 1);
                    iy = (WORD)(py + (row_h - MC_ICON_SMALL_SZ) / 2);

                    if (is_moving) {
                        shade_rect_in_work(dk->work_rgb, W, H, x0, py, x1, y1, 255, 200, 60, 95);
                    } else if (g->is_active) {
                        shade_rect_in_work(dk->work_rgb, W, H, x0, py, x1, y1, 255, 255, 255, 48);
                    }
                    fetch_group_icon(dk, g, isz, &cached[i]);
                    if (dk->cfg->dock_transparent_icons && cached[i].rgba_small) {
                        blend_group_icon(dk, g, W, H, (WORD)(x0 + 4), iy, cached[i].rgba_small, MC_ICON_SMALL_SZ);
                    }
                    py = (WORD)(py + row_h + 4);
                }
                gfx_write_rgb(dk->work_rgb, (UWORD)((ULONG)W * 3UL), rp, 0, 0, (UWORD)W, (UWORD)H);
            }

            if (n == 0) {
                d_text_clipped(rp, (WORD)(8 + pad), (WORD)(H / 2), mc_str(MC_MSG_DOCK_DROP_HINT), (WORD)(W - 16 - 2 * pad), txt_pen);
            } else {
                for (i = 0; i < n && y + (dk->groups[i].is_separator ? USER_SEP : row_h) <= H - 4 - pad; i++) {
                    McDockGroup *g = &dk->groups[i];
                    char lbl[64];
                    WORD x0 = (WORD)(5 + pad), x1 = (WORD)(W - 6 - pad), y1, iy, base_y;
                    BOOL is_moving = (g->is_pinned &&
                                      ((dk->drag_active && (g->pinned_idx == dk->drag_pinned_idx || g->pinned_idx == dk->trash_pidx)) ||
                                       (dk->move_pick_active && g->pinned_idx == dk->move_pinned_idx)));

                    if (pin_vis > 0 && i == pin_vis) {
                        add_dhit(dk, (WORD)(2 + pad), y, (WORD)(W - 3 - pad), (WORD)(y + 8), DHIT_SEPARATOR, 0);
                        draw_separator(dk, rp, FALSE, (WORD)(y + 3), (WORD)(6 + pad), (WORD)(W - 7 - pad));
                        y = (WORD)(y + 9);
                    }

                    if (g->is_separator) {
                        add_dhit(dk, (WORD)(2 + pad), y, (WORD)(W - 3 - pad), (WORD)(y + USER_SEP - 1), DHIT_WIN_ITEM, (WORD)i);
                        draw_separator(dk, rp, FALSE, (WORD)(y + 5), (WORD)(6 + pad), (WORD)(W - 7 - pad));
                        y = (WORD)(y + USER_SEP);
                        continue;
                    }

                    y1 = (WORD)(y + row_h - 1);
                    iy = (WORD)(y + (row_h - MC_ICON_SMALL_SZ) / 2);
                    base_y = (WORD)(y + (row_h - rp->TxHeight) / 2 + rp->TxBaseline);

                    if (!use_rgb) {
                        d_fill_rect(rp, x0, y, x1, y1, g->is_active ? dk->pen_fill : dk->pen_bg);
                    }
                    if (is_moving) {
                        d_bevel(rp, x0, y, x1, y1, dk->pen_launch, dk->pen_launch, FALSE);
                    } else {
                        d_bevel(rp, x0, y, x1, y1, dk->pen_shine, dk->pen_shadow, g->is_active);
                    }
                    add_dhit(dk, x0, y, x1, y1, DHIT_WIN_ITEM, (WORD)i);

                    if (!use_rgb) fetch_group_icon(dk, g, isz, &cached[i]);
                    if (use_rgb && dk->cfg->dock_transparent_icons && cached[i].rgba_small) {
                        /* alpha-composited into work_rgb in Pass 1 */
                    } else if (cached[i].bm_small) {
                        blit_group_icon(dk, g, rp, &cached[i], TRUE, (WORD)(x0 + 4), iy, MC_ICON_SMALL_SZ);
                    } else if (g->is_mc_icon) {
                        draw_mc_mini_icon(dk, rp, (WORD)(x0 + 4), iy, MC_ICON_SMALL_SZ);
                    } else {
                        draw_fallback_win_icon(dk, rp, (WORD)(x0 + 4), iy, MC_ICON_SMALL_SZ);
                    }
                    if (indicator_count(g) > 0) {
                        d_fill_rect(rp, (WORD)(x0 + 4), (WORD)(y1 - 2), (WORD)(x0 + 21), (WORD)(y1 - 1),
                                    g->is_active ? (ULONG)dk->pen_active : (ULONG)dk->pen_dot);
                    }
                    format_group_label(dk, g, lbl, sizeof(lbl));
                    d_text_dock_label(dk, rp, (WORD)(x0 + 4 + MC_ICON_SMALL_SZ + 5), base_y,
                                      lbl, (WORD)(x1 - x0 - MC_ICON_SMALL_SZ - 12),
                                      (!use_rgb && g->is_active) ? dk->pen_filltext : txt_pen);
                    y = (WORD)(y + row_h + 4);
                }
            }
        }
    }
    if (has_knob(dk)) draw_knob(dk, rp, W, H, txt_pen);
    return some;
#undef cached
}

static void render_dock_into_rp(McDock *dk, struct RastPort *rp, WORD W, WORD H) {
    ULONG t0 = perf_now();
    BOOL some = draw_dock_into_rp(dk, rp, W, H);
    perf_end(some ? PERF_ITEMS : PERF_DOCK, t0);
}

#define DROP_MARK_HALF 5

static void draw_drop_marker_rp(const McDock *dk, struct RastPort *rp,
                                WORD ox, WORD oy, WORD W, WORD H, WORD pos) {
    BOOL row = (BOOL)(dk->cfg->dock_pos == MC_DOCK_BOTTOM);
    if (row) {
        if (pos < DROP_MARK_HALF + 1) pos = DROP_MARK_HALF + 1;
        if (pos > W - DROP_MARK_HALF - 2) pos = (WORD)(W - DROP_MARK_HALF - 2);
        /* Dark outer outline + bright white core (visible on light & dark presets) */
        d_fill_rect(rp, (WORD)(ox + pos - 2), (WORD)(oy + 4),
                        (WORD)(ox + pos + 2), (WORD)(oy + H - 5), dk->pen_shadow);
        d_fill_rect(rp, (WORD)(ox + pos - 1), (WORD)(oy + 4),
                        (WORD)(ox + pos + 1), (WORD)(oy + H - 5), dk->pen_shine);
        /* Crisp top & bottom T-caps so bar stays visible above/below dragged icon */
        d_fill_rect(rp, (WORD)(ox + pos - DROP_MARK_HALF), (WORD)(oy + 2),
                        (WORD)(ox + pos + DROP_MARK_HALF), (WORD)(oy + 5), dk->pen_shadow);
        d_fill_rect(rp, (WORD)(ox + pos - (DROP_MARK_HALF - 1)), (WORD)(oy + 3),
                        (WORD)(ox + pos + (DROP_MARK_HALF - 1)), (WORD)(oy + 4), dk->pen_shine);
        d_fill_rect(rp, (WORD)(ox + pos - DROP_MARK_HALF), (WORD)(oy + H - 6),
                        (WORD)(ox + pos + DROP_MARK_HALF), (WORD)(oy + H - 3), dk->pen_shadow);
        d_fill_rect(rp, (WORD)(ox + pos - (DROP_MARK_HALF - 1)), (WORD)(oy + H - 5),
                        (WORD)(ox + pos + (DROP_MARK_HALF - 1)), (WORD)(oy + H - 4), dk->pen_shine);
    } else {
        if (pos < DROP_MARK_HALF + 1) pos = DROP_MARK_HALF + 1;
        if (pos > H - DROP_MARK_HALF - 2) pos = (WORD)(H - DROP_MARK_HALF - 2);
        d_fill_rect(rp, (WORD)(ox + 4), (WORD)(oy + pos - 2),
                        (WORD)(ox + W - 5), (WORD)(oy + pos + 2), dk->pen_shadow);
        d_fill_rect(rp, (WORD)(ox + 4), (WORD)(oy + pos - 1),
                        (WORD)(ox + W - 5), (WORD)(oy + pos + 1), dk->pen_shine);
        d_fill_rect(rp, (WORD)(ox + 2), (WORD)(oy + pos - DROP_MARK_HALF),
                        (WORD)(ox + 5), (WORD)(oy + pos + DROP_MARK_HALF), dk->pen_shadow);
        d_fill_rect(rp, (WORD)(ox + 3), (WORD)(oy + pos - (DROP_MARK_HALF - 1)),
                        (WORD)(ox + 4), (WORD)(oy + pos + (DROP_MARK_HALF - 1)), dk->pen_shine);
        d_fill_rect(rp, (WORD)(ox + W - 6), (WORD)(oy + pos - DROP_MARK_HALF),
                        (WORD)(ox + W - 3), (WORD)(oy + pos + DROP_MARK_HALF), dk->pen_shadow);
        d_fill_rect(rp, (WORD)(ox + W - 5), (WORD)(oy + pos - (DROP_MARK_HALF - 1)),
                        (WORD)(ox + W - 4), (WORD)(oy + pos + (DROP_MARK_HALF - 1)), dk->pen_shine);
    }
}

static void drop_marker_strip_rect(const McDock *dk, WORD W, WORD H, WORD pos,
                                   WORD *rx, WORD *ry, WORD *rw, WORD *rh) {
    BOOL row = (BOOL)(dk->cfg->dock_pos == MC_DOCK_BOTTOM);
    if (row) {
        if (pos < DROP_MARK_HALF + 1) pos = DROP_MARK_HALF + 1;
        if (pos > W - DROP_MARK_HALF - 2) pos = (WORD)(W - DROP_MARK_HALF - 2);
        *rx = (WORD)(pos - DROP_MARK_HALF);
        *ry = 2;
        *rw = (WORD)(DROP_MARK_HALF * 2 + 1);
        *rh = (WORD)(H - 4);
    } else {
        if (pos < DROP_MARK_HALF + 1) pos = DROP_MARK_HALF + 1;
        if (pos > H - DROP_MARK_HALF - 2) pos = (WORD)(H - DROP_MARK_HALF - 2);
        *rx = 2;
        *ry = (WORD)(pos - DROP_MARK_HALF);
        *rw = (WORD)(W - 4);
        *rh = (WORD)(DROP_MARK_HALF * 2 + 1);
    }
}

/* Check whether any other visible window overlaps the given screen rect,
 * using LockIBase only so we never deadlock when Workbench holds LockLayers. */
static BOOL rect_covered_nolayerlock(const McDock *dk, WORD sx, WORD sy, WORD sw, WORD sh) {
    BOOL covered = FALSE;
    ULONG lock;
    struct Layer *me, *l;
    struct Task *self = FindTask(NULL);
    WORD x1 = (WORD)(sx + sw - 1);
    WORD y1 = (WORD)(sy + sh - 1);

    if (!dk || !dk->win || !dk->win->WLayer) return TRUE;
    lock = LockIBase(0);
    me = dk->win->WLayer;
    for (l = me->front; l != NULL; l = l->front) {
        struct Window *w = (struct Window *)l->Window;
        if (!w || (l->Flags & LAYERHIDDEN)) continue;
        if (w->UserPort && (w->UserPort->mp_Flags & PF_ACTION) == PA_SIGNAL &&
            w->UserPort->mp_SigTask == self) continue;
        if (l->bounds.MinX <= x1 && l->bounds.MaxX >= sx &&
            l->bounds.MinY <= y1 && l->bounds.MaxY >= sy) {
            covered = TRUE;
            break;
        }
    }
    UnlockIBase(lock);
    return covered;
}

static void drop_marker_erase_direct(McDock *dk, WORD pos) {
    WORD W, H, rx, ry, rw, rh;
    if (!dk->is_open || !dk->win || !dk->scr ||
        !dk->scr->RastPort.BitMap || !dk->bf.ready || !dk->bf.bm) {
        dk->drop_mark_drawn = FALSE;
        return;
    }
    W = dk->win->Width;
    H = dk->win->Height;
    if (dk->bf.w != (UWORD)W || dk->bf.h != (UWORD)H) {
        dk->drop_mark_drawn = FALSE;
        return;
    }
    drop_marker_strip_rect(dk, W, H, pos, &rx, &ry, &rw, &rh);
    if (rx >= 0 && ry >= 0 && rw > 0 && rh > 0 &&
        rx + rw <= W && ry + rh <= H &&
        !rect_covered_nolayerlock(dk, (WORD)(dk->win->LeftEdge + rx),
                                      (WORD)(dk->win->TopEdge + ry), rw, rh)) {
        WaitBlit();
        BltBitMap(dk->bf.bm, rx, ry, dk->scr->RastPort.BitMap,
                  (WORD)(dk->win->LeftEdge + rx), (WORD)(dk->win->TopEdge + ry),
                  (UWORD)rw, (UWORD)rh, 0xC0, 0xFF, NULL);
        WaitBlit();
    }
    dk->drop_mark_drawn = FALSE;
}

static void drop_marker_draw_direct(McDock *dk, WORD pos) {
    WORD W, H, rx, ry, rw, rh;
    struct RastPort srp;
    if (!dk->is_open || !dk->win || !dk->scr || !dk->scr->RastPort.BitMap) return;
    W = dk->win->Width;
    H = dk->win->Height;
    drop_marker_strip_rect(dk, W, H, pos, &rx, &ry, &rw, &rh);
    if (rx < 0 || ry < 0 || rw <= 0 || rh <= 0 || rx + rw > W || ry + rh > H) return;
    if (rect_covered_nolayerlock(dk, (WORD)(dk->win->LeftEdge + rx),
                                     (WORD)(dk->win->TopEdge + ry), rw, rh)) return;
    InitRastPort(&srp);
    srp.BitMap = dk->scr->RastPort.BitMap;
    SetDrMd(&srp, JAM1);
    draw_drop_marker_rp(dk, &srp, dk->win->LeftEdge, dk->win->TopEdge, W, H, pos);
    WaitBlit();
    dk->drop_mark_drawn = TRUE;
    dk->drop_mark_dirty = TRUE;
    dk->drop_mark_drawn_pos = pos;
}

static void render_dock(McDock *dk) {
    WORD W, H;
    if (!dk->is_open || !dk->win) return;
    W = dk->win->Width;
    H = dk->win->Height;
    if (ensure_backfill_cache(&dk->bf, dk->scr, dk->dri, W, H)) {
        BOOL stale = (BOOL)(!dk->bf.ready || dk->win_marked || dk->drop_mark_drawn || dk->drop_mark_dirty ||
                            dk->drop_mark_idx >= 0);
        render_dock_into_rp(dk, &dk->bf.rp, W, H);
        dk->bf.ready = TRUE;
        dk->drop_mark_drawn = FALSE;
        dk->drop_mark_dirty = FALSE;
        if (stale || dk->dirty_x1 < dk->dirty_x0) {
            dk->dirty_x0 = 0;
            dk->dirty_x1 = (WORD)(W - 1);
        }
        BltBitMapRastPort(dk->bf.bm, dk->dirty_x0, 0, dk->win->RPort, dk->dirty_x0, 0,
                          (WORD)(dk->dirty_x1 - dk->dirty_x0 + 1), H, 0xC0);
        dk->win_marked = (BOOL)(dk->drop_mark_idx >= 0);
        if (dk->drop_mark_idx >= 0) {
            draw_drop_marker_rp(dk, dk->win->RPort, 0, 0, W, H, dk->drop_mark_pos);
        }
    } else {
        dk->drop_mark_drawn = FALSE;
        dk->drop_mark_dirty = FALSE;
        render_dock_into_rp(dk, dk->win->RPort, W, H);
        if (dk->drop_mark_idx >= 0) {
            draw_drop_marker_rp(dk, dk->win->RPort, 0, 0, W, H, dk->drop_mark_pos);
        }
    }
}

static void render_subdock_into_rp(McDock *dk, const McSubDock *sd,
                                   struct RastPort *rp, WORD W, WORD H) {
    WORD pad, hdr_h;
    UWORD isz;
    WORD tile_w, cur_x;
    BOOL use_rgb, light_txt;
    ULONG txt_pen, hdr_txt_pen;
    McBgParams bgp;
    McCachedIcon scached[MC_MAX_SUB_ITEMS];
    int i;

    if (!dk || !dk->scr || !sd || !rp || W <= 0 || H <= 0) return;
    pad = dock_pad_px(dk);
    hdr_h = (WORD)(rp->TxHeight + 6);
    if (hdr_h < 16) hdr_h = 16;
    isz = dk->cfg->dock_icon_size;
    if (isz < 24 || isz > 48) isz = 36;
    tile_w = (WORD)(isz + 18);
    dk->num_shits = 0;

    ensure_wallpaper_loaded(dk);
    resolve_subdock_bg_params(dk, sd, &bgp);
    use_rgb = uses_rtg_rgb_compositor(dk);
    light_txt = text_should_be_light_p(dk, &bgp);
    txt_pen = light_txt ? (ULONG)dk->pen_shine : (ULONG)dk->pen_text;
    hdr_txt_pen = use_rgb ? (ULONG)dk->pen_shine : (ULONG)dk->pen_filltext;

    memset(scached, 0, sizeof(scached));

    if (use_rgb) {
        build_bg_into_work_p(dk, &bgp, W, H);
        if (dk->work_rgb) {
            shade_rect_in_work(dk->work_rgb, W, H,
                               (WORD)(3 + pad), (WORD)(3 + pad),
                               (WORD)(W - 4 - pad), (WORD)(3 + pad + hdr_h - 3),
                               32, 64, 118, 128);
            if (sd->count > 0) {
                WORD items_w = (WORD)(sd->count * tile_w);
                cur_x = (items_w + 12 + 2 * pad < W) ? (WORD)((W - items_w) / 2) : (WORD)(6 + pad);
                for (i = 0; i < sd->count; i++) {
                    WORD tx0 = cur_x;
                    WORD tx1 = (WORD)(tx0 + tile_w - 3);
                    WORD ty0 = (WORD)(3 + pad + hdr_h + 2);
                    WORD ix = (WORD)(tx0 + (tile_w - 3 - (WORD)isz) / 2);
                    WORD iy = (WORD)(ty0 + 2);
                    if (tx1 > W - 4 - pad) break;
                    icon_cache_get_by_path_sized(sd->items[i], dk->scr, dk->dri, dk->pen_bg, isz, &scached[i]);
                    if (dk->cfg->dock_transparent_icons && scached[i].rgba_large) {
                        blend_rgba_onto_work(dk->work_rgb, W, H, ix, iy, scached[i].rgba_large, isz, isz);
                    }
                    cur_x = (WORD)(cur_x + tile_w);
                }
            }
            gfx_write_rgb(dk->work_rgb, (UWORD)((ULONG)W * 3UL), rp, 0, 0, (UWORD)W, (UWORD)H);
        }
    } else {
        render_non_rtg_panel_bg(dk, &bgp, rp, W, H);
        d_fill_rect(rp, (WORD)(2 + pad), (WORD)(2 + pad),
                    (WORD)(W - 3 - pad), (WORD)(2 + pad + hdr_h - 2), dk->pen_fill);
    }

    d_text_clipped(rp, (WORD)(7 + pad), (WORD)(3 + pad + (hdr_h - rp->TxHeight) / 2 + rp->TxBaseline),
                   sd->name, (WORD)(W - 14 - 2 * pad), hdr_txt_pen);

    if (sd->count == 0) {
        d_text_dock_label(dk, rp, (WORD)(8 + pad), (WORD)(3 + pad + hdr_h + 14),
                          mc_str(MC_MSG_SUBDOCK_DROP_HINT), (WORD)(W - 16 - 2 * pad), txt_pen);
        return;
    }

    {
        WORD items_w = (WORD)(sd->count * tile_w);
        cur_x = (items_w + 12 + 2 * pad < W) ? (WORD)((W - items_w) / 2) : (WORD)(6 + pad);
    }
    for (i = 0; i < sd->count; i++) {
        WORD tx0 = cur_x;
        WORD tx1 = (WORD)(tx0 + tile_w - 3);
        WORD ty0 = (WORD)(3 + pad + hdr_h + 2);
        WORD ty1 = (WORD)(H - 4 - pad);
        WORD ix = (WORD)(tx0 + (tile_w - 3 - (WORD)isz) / 2);
        WORD iy = (WORD)(ty0 + 2);
        const char *bn = dock_basename(sd->items[i]);

        if (tx1 > W - 4 - pad) break;
        if (dk->num_shits < MC_MAX_SUB_ITEMS) {
            dk->shits[dk->num_shits].x0 = tx0; dk->shits[dk->num_shits].y0 = ty0;
            dk->shits[dk->num_shits].x1 = tx1; dk->shits[dk->num_shits].y1 = ty1;
            dk->shits[dk->num_shits].sub_idx = (WORD)i;
            dk->num_shits++;
        }

        if (!use_rgb) {
            icon_cache_get_by_path_sized(sd->items[i], dk->scr, dk->dri, dk->pen_bg, isz, &scached[i]);
        }
        if (use_rgb && dk->cfg->dock_transparent_icons && scached[i].rgba_large) {
            /* alpha-composited into work_rgb in Pass 1 */
        } else if (scached[i].bm_large) {
            blit_icon_bitmap(dk, rp, &scached[i], FALSE, ix, iy, isz);
        } else {
            draw_fallback_win_icon(dk, rp, ix, iy, (WORD)isz);
        }
        if (dk->cfg->dock_show_labels) {
            d_text_icon_label(dk, rp, (WORD)(tx0 + 2), (WORD)(ty1 - 2), bn[0] ? bn : sd->items[i],
                              (WORD)(tile_w - 6), txt_pen);
        }
        cur_x = (WORD)(cur_x + tile_w);
    }
}

static void render_subdock(McDock *dk) {
    McSubDock *sd;
    WORD W, H;
    if (!dk->sub_open || !dk->sub_win) return;
    sd = find_subdock(dk, dk->sub_open_id);
    if (!sd) return;
    W = dk->sub_win->Width;
    H = dk->sub_win->Height;
    if (ensure_backfill_cache(&dk->sub_bf, dk->scr, dk->dri, W, H)) {
        render_subdock_into_rp(dk, sd, &dk->sub_bf.rp, W, H);
        dk->sub_bf.ready = TRUE;
        WaitBlit();
        BltBitMapRastPort(dk->sub_bf.bm, 0, 0, dk->sub_win->RPort, 0, 0, (UWORD)W, (UWORD)H, 0xC0);
    } else {
        render_subdock_into_rp(dk, sd, dk->sub_win->RPort, W, H);
    }
}

static void close_subdock(McDock *dk) {
    if (!dk->sub_open) return;
    rmb_trap_watch_sub(dk->dock_id, NULL);
    dk->sub_bf.ready = FALSE;
    if (dk->sub_app_win && WorkbenchBase) {
        RemoveAppWindow(dk->sub_app_win);
        dk->sub_app_win = NULL;
    }
    if (dk->sub_win) {
        rt_close_window(dk->sub_win);
        dk->sub_win = NULL;
    }
    free_backfill_cache(&dk->sub_bf);
    dk->sub_open = FALSE;
    dk->sub_open_id = 0;
    dk->sub_bg_valid = FALSE;
    dk->num_shits = 0;
}

static void compute_subdock_geometry(McDock *dk, const McSubDock *sd,
                                     WORD anchor_sx, WORD anchor_sy,
                                     WORD *out_x, WORD *out_y, WORD *out_w, WORD *out_h) {
    struct TextFont *font = (dk->dri && dk->dri->dri_Font) ? dk->dri->dri_Font : dk->scr->RastPort.Font;
    WORD tx_h = font ? font->tf_YSize : 11;
    WORD hdr_h = (WORD)(tx_h + 6);
    UWORD isz = dk->cfg->dock_icon_size;
    WORD pad = dock_pad_px(dk);
    WORD tile_w, sw, sh, sx, sy, title_min_w;
    struct RastPort meas;
    int vis_n = (sd->count > 0) ? sd->count : 1;

    if (hdr_h < 16) hdr_h = 16;
    if (isz < 24 || isz > 48) isz = 36;
    tile_w = (WORD)(isz + 18);
    sw = (WORD)(vis_n * tile_w + 12 + 2 * pad);

    InitRastPort(&meas);
    if (font) SetFont(&meas, font);
    title_min_w = (WORD)(TextLength(&meas, (CONST_STRPTR)sd->name, rt_strlen(sd->name)) + 18 + 2 * pad);
    if (sw < title_min_w) sw = title_min_w;
    if (sd->count == 0 && sw < (WORD)(170 + 2 * pad)) sw = (WORD)(170 + 2 * pad);
    if (sw > dk->scr->Width - 16) sw = (WORD)(dk->scr->Width - 16);
    sh = (WORD)(hdr_h + 10 + (WORD)isz + (dk->cfg->dock_show_labels ? tx_h + 8 : 4) + 2 * pad);

    if (dk->cfg->dock_pos == MC_DOCK_BOTTOM) {
        sx = (WORD)(anchor_sx - sw / 2);
        sy = above_or_below(dk, sh, 4);
    } else if (dk->cfg->dock_pos == MC_DOCK_LEFT) {
        sx = (WORD)(dk->win->LeftEdge + dk->win->Width + 4);
        sy = (WORD)(anchor_sy - sh / 2);
    } else {
        sx = (WORD)(dk->win->LeftEdge - sw - 4);
        sy = (WORD)(anchor_sy - sh / 2);
    }
    if (sx < 4) sx = 4;
    if (sx + sw > dk->scr->Width - 4) sx = (WORD)(dk->scr->Width - sw - 4);
    if (sy < dk->scr->BarHeight + 2) sy = (WORD)(dk->scr->BarHeight + 2);
    if (sy + sh > dk->scr->Height - 4) sy = (WORD)(dk->scr->Height - sh - 4);

    *out_x = sx; *out_y = sy; *out_w = sw; *out_h = sh;
}

static void open_subdock_at(McDock *dk, UBYTE id, WORD anchor_sx, WORD anchor_sy) {
    McSubDock *sd = find_subdock(dk, id);
    struct TagItem tags[12];
    WORD sw, sh, sx, sy;
    BOOL had_tt, pre_rendered;
    int ti;

    if (!sd || !dk->scr || !dk->win) return;
    had_tt = (dk->tt_win != NULL);
    close_tooltip(dk);
    if (dk->sub_open && dk->sub_open_id == id) {
        close_subdock(dk);
        return;
    }
    close_subdock(dk);
    if (GfxBase && (had_tt || uses_rtg_rgb_compositor(dk))) {
        WaitTOF();
        WaitTOF();
    }

    compute_subdock_geometry(dk, sd, anchor_sx, anchor_sy, &sx, &sy, &sw, &sh);
    if (uses_rtg_rgb_compositor(dk)) {
        capture_bg_rect_into(dk, sx, sy, sw, sh,
                             &dk->sub_bg_raw_rgb, &dk->sub_bg_raw_cap,
                             &dk->sub_bg_x, &dk->sub_bg_y,
                             &dk->sub_bg_w, &dk->sub_bg_h, &dk->sub_bg_valid);
    }

    pre_rendered = ensure_backfill_cache(&dk->sub_bf, dk->scr, dk->dri, sw, sh);
    if (pre_rendered) {
        render_subdock_into_rp(dk, sd, &dk->sub_bf.rp, sw, sh);
        WaitBlit();
        dk->sub_bf.ready = TRUE;
    }

    tags[0].ti_Tag  = WA_CustomScreen;  tags[0].ti_Data  = (ULONG)dk->scr;
    tags[1].ti_Tag  = WA_Left;          tags[1].ti_Data  = (ULONG)sx;
    tags[2].ti_Tag  = WA_Top;           tags[2].ti_Data  = (ULONG)sy;
    tags[3].ti_Tag  = WA_Width;         tags[3].ti_Data  = (ULONG)sw;
    tags[4].ti_Tag  = WA_Height;        tags[4].ti_Data  = (ULONG)sh;
    tags[5].ti_Tag  = WA_Borderless;    tags[5].ti_Data  = TRUE;
    tags[6].ti_Tag  = WA_Activate;      tags[6].ti_Data  = FALSE;
    tags[7].ti_Tag  = WA_RMBTrap;       tags[7].ti_Data  = TRUE;
    tags[8].ti_Tag  = WA_SimpleRefresh; tags[8].ti_Data  = TRUE;
    tags[9].ti_Tag  = WA_IDCMP;
    tags[9].ti_Data = IDCMP_MOUSEBUTTONS | IDCMP_RAWKEY | IDCMP_REFRESHWINDOW | IDCMP_NEWSIZE;
    ti = 10;
    if (pre_rendered) {
        tags[ti].ti_Tag = WA_BackFill; tags[ti].ti_Data = (ULONG)&dk->sub_bf.hook; ti++;
    }
    tags[ti].ti_Tag = TAG_DONE;         tags[ti].ti_Data = 0;

    dk->sub_win = rt_open_window(tags);
    if (!dk->sub_win) {
        free_backfill_cache(&dk->sub_bf);
        return;
    }

    if (dk->dri && dk->dri->dri_Font) SetFont(dk->sub_win->RPort, dk->dri->dri_Font);
    if (WorkbenchBase && dk->app_port) {
        dk->sub_app_win = AddAppWindowA(2, (ULONG)id, dk->sub_win, dk->app_port, NULL);
    }
    dk->sub_open = TRUE;
    dk->sub_open_id = id;
    rmb_trap_watch_sub(dk->dock_id, dk->sub_win);
    dk->sub_anchor_x = anchor_sx;
    dk->sub_anchor_y = anchor_sy;
    if (!pre_rendered || dk->sub_win->Width != sw || dk->sub_win->Height != sh) {
        render_subdock(dk);
    }
}

static void close_edge_strip(McDock *dk);
struct McMorphItem;
static void dock_items_changed(McDock *dk);
static BOOL pinned_insert_at(McDock *dk, const char *raw_path, int at);
static BOOL dock_morph(McDock *dk, const struct McMorphItem *old_it, int old_n, BOOL fresh);
static void fl_close(McDock *dk);

static McDock *g_dock_by_id[MC_MAX_EXTRA_DOCKS + 1];

McDock *dock_by_id(int id) {
    return (id >= 0 && id <= MC_MAX_EXTRA_DOCKS) ? g_dock_by_id[id] : NULL;
}

static int plugin_pin(const McDock *dk, const char *file) {
    int i;
    for (i = 0; i < dk->pinned_count; i++) {
        if (dk->pinned[i].is_plugin && rt_stricmp(dock_basename(dk->pinned[i].path), file) == 0) return i;
    }
    return -1;
}

BOOL dock_has_plugin(const McDock *dk, const char *file) {
    return (BOOL)(plugin_pin(dk, file) >= 0);
}

/* What was switched off comes back where it was, with its settings, as long as the
 * program runs. */
void dock_set_plugin(McDock *dk, const char *file, BOOL on) {
    static struct { McPinnedApp item; UBYTE dock, at; } gone[MC_MAX_DOCK_PLUGINS];
    static int next;
    int at = plugin_pin(dk, file), i;

    if ((at >= 0) == (on != 0)) return;
    if (!on) {
        for (i = 0; i < MC_MAX_DOCK_PLUGINS; i++) {
            if (gone[i].item.path[0] && gone[i].dock == dk->dock_id &&
                rt_stricmp(gone[i].item.path, dk->pinned[at].path) == 0) break;
        }
        if (i == MC_MAX_DOCK_PLUGINS) { i = next; next = (next + 1) % MC_MAX_DOCK_PLUGINS; }
        gone[i].item = dk->pinned[at];
        gone[i].dock = dk->dock_id;
        gone[i].at = (UBYTE)at;
        pinned_remove(dk, at);
    } else {
        char path[160];
        int before = dk->pinned_count;
        rt_strncpy(path, "PROGDIR:Plugins/", sizeof(path));
        rt_strcat_safe(path, file, sizeof(path));
        for (i = 0; i < MC_MAX_DOCK_PLUGINS; i++) {
            if (gone[i].item.path[0] && gone[i].dock == dk->dock_id &&
                rt_stricmp(dock_basename(gone[i].item.path), file) == 0) break;
        }
        if (i < MC_MAX_DOCK_PLUGINS) rt_strncpy(path, gone[i].item.path, sizeof(path));
        pinned_insert_at(dk, path, i < MC_MAX_DOCK_PLUGINS ? gone[i].at : before);
        if (dk->pinned_count == before + 1 && i < MC_MAX_DOCK_PLUGINS) {
            dk->pinned[gone[i].at < before ? gone[i].at : before] = gone[i].item;
            gone[i].item.path[0] = '\0';
        }
        pinned_save(dk);
    }
    dock_items_changed(dk);
}

void dock_init(McDock *dk, McConfig *cfg, struct MsgPort *app_port, UBYTE id, WORD x, WORD y) {
    memset(dk, 0, sizeof(*dk));
    dk->dock_id = id;
    dk->free_x = x;
    dk->free_y = y;
    {
        int f = fold_listed(id);
        dk->folded = (BOOL)(f != 0);
        dk->knob_first = (BOOL)(f == 2);
    }
    dk->cfg = cfg;
    dk->app_port = app_port;
    dk->fl_suppress_pin = -1;
    dk->tt_dock_idx = -1;
    dk->fh_idx = -1;
    dk->drop_mark_idx = -1;
    dk->trash_pidx = -1;
    if (id < MC_MAX_EXTRA_DOCKS + 1) g_dock_by_id[id] = dk;
    popup_menu_init(&dk->popup);
    if (!id) app_ctl_init();
    pinned_load(dk);
    adopt_ops_plugin(dk);              /* now: a hidden Dock may not open for a while */
    group_rules_file(dk, FALSE);
}

void dock_shutdown(McDock *dk) {
    if (dk->dock_id <= MC_MAX_EXTRA_DOCKS && g_dock_by_id[dk->dock_id] == dk) g_dock_by_id[dk->dock_id] = NULL;
    close_edge_strip(dk);
    fl_close(dk);
    close_tooltip(dk);
    close_subdock(dk);
    popup_menu_shutdown(&dk->popup);
    dock_close(dk);
    if (!dk->dock_id) app_ctl_shutdown();
    free_wallpaper_cache(dk);
    free_sub_wallpaper_cache(dk);
    free_backfill_cache(&dk->bf);
    free_backfill_cache(&dk->sub_bf);
    free_dock_base(dk);
    if (dk->bg_raw_rgb)     { FreeVec(dk->bg_raw_rgb); dk->bg_raw_rgb = NULL; dk->bg_raw_cap = 0; }
    if (dk->sub_bg_raw_rgb) { FreeVec(dk->sub_bg_raw_rgb); dk->sub_bg_raw_rgb = NULL; dk->sub_bg_raw_cap = 0; }
    if (dk->work_rgb)       { FreeVec(dk->work_rgb); dk->work_rgb = NULL; dk->work_rgb_cap = 0; }
    dplug_free(&dk->plugs);
    dplug_free_icon(&dk->ops_icon);
    free_skin(dk);
    free_sep_image(dk);
    if (dk->move_ptr_chip) {
        FreeMem(dk->move_ptr_chip, (15UL + 2UL) * 4UL);
        dk->move_ptr_chip = NULL;
    }
}

static ULONG compute_dock_overlap_unlocked(const McDock *dk) {
    ULONG h = 2166136261UL;
    struct Window *w;
    WORD dx0, dy0, dx1, dy1;

    if (!dk->scr || !dk->win) return h;
    dx0 = dk->win->LeftEdge;
    dy0 = dk->win->TopEdge;
    dx1 = (WORD)(dx0 + dk->win->Width);
    dy1 = (WORD)(dy0 + dk->win->Height);

    for (w = dk->scr->FirstWindow; w != NULL; w = w->NextWindow) {
        if (w == dk->win || w == dk->sub_win || w == dk->tt_win || w == dk->popup.win) continue;
        if (w->Flags & WFLG_BACKDROP) continue;
        if (w->LeftEdge < dx1 && (WORD)(w->LeftEdge + w->Width) > dx0 &&
            w->TopEdge < dy1 && (WORD)(w->TopEdge + w->Height) > dy0) {
            h ^= (ULONG)w;                   h *= 16777619UL;
            h ^= (ULONG)(UWORD)w->LeftEdge;  h *= 16777619UL;
            h ^= (ULONG)(UWORD)w->TopEdge;   h *= 16777619UL;
            h ^= (ULONG)(UWORD)w->Width;     h *= 16777619UL;
            h ^= (ULONG)(UWORD)w->Height;    h *= 16777619UL;
        }
    }
    return h;
}

static void free_under_dock(McDock *dk) {
    if (dk->under_bm) {
        WaitBlit();
        FreeBitMap(dk->under_bm);
        dk->under_bm = NULL;
    }
}

static struct BitMap *alloc_screen_bitmap(struct Screen *scr, WORD w, WORD h) {
    struct BitMap *sbm = scr->RastPort.BitMap;
    ULONG depth = GetBitMapAttr(sbm, BMA_DEPTH);
    if (depth == 0 || depth > 32) depth = sbm->Depth;
    return AllocBitMap((ULONG)w, (ULONG)h, depth, BMF_MINPLANES, sbm);
}

/* Keeps what is on screen where the Dock window is about to open. */
static void grab_under_dock(McDock *dk, struct Screen *scr, WORD x, WORD y, WORD w, WORD h) {
    free_under_dock(dk);
    if (x < 0 || y < 0 || w <= 0 || h <= 0 || x + w > scr->Width || y + h > scr->Height) return;
    dk->under_bm = alloc_screen_bitmap(scr, w, h);
    if (!dk->under_bm) return;
    dk->under_w = w;
    dk->under_h = h;
    BltBitMap(scr->RastPort.BitMap, x, y, dk->under_bm, 0, 0, w, h, 0xC0, 0xFF, NULL);
}

/* One RGB frame: what is under the Dock, plus the Dock shifted by (sx, sy).
 * Pixels the Dock does not change stay put, so only the panel and icons move. */
static void compose_slide(UBYTE *out, const UBYTE *under, const UBYTE *dock,
                          WORD w, WORD h, WORD sx, WORD sy) {
    ULONG mod = (ULONG)w * 3UL;
    ULONG i, size = mod * (ULONG)h;
    WORD x, y;

    for (i = 0; i < size; i++) out[i] = under[i];
    for (y = 0; y + sy < h; y++) {
        const UBYTE *u = under + (ULONG)y * mod;
        const UBYTE *d = dock + (ULONG)y * mod;
        UBYTE *o = out + (ULONG)(y + sy) * mod;
        for (x = 0; x < w; x++, u += 3, d += 3) {
            WORD tx = (WORD)(x + sx);
            UBYTE *p;
            if (tx < 0 || tx >= w) continue;
            if (d[0] == u[0] && d[1] == u[1] && d[2] == u[2]) continue;
            p = o + (ULONG)tx * 3UL;
            p[0] = d[0];
            p[1] = d[1];
            p[2] = d[2];
        }
    }
}

/* Slides the Dock in from its screen edge, or back out. */
static void dock_slide(McDock *dk, BOOL in) {
    UBYTE *under = NULL, *dock = NULL, *out = NULL;
    struct BitMap *tmp = NULL;
    struct RastPort urp;
    ULONG mod, size;
    WORD W, H, len, f;
    /* one step per tick: more steps are slower and smoother */
    static const UBYTE speed_frames[4] = { 18, 8, 4, 0 };
    WORD frames = speed_frames[dk->cfg->dock_slide & 3];

    if (dk->cfg->fast_draw) return;
    if (!frames || !dk->win || !dk->under_bm || !dk->bf.bm) return;
    W = dk->win->Width;
    H = dk->win->Height;
    if (W != dk->under_w || H != dk->under_h || (UWORD)W != dk->bf.w || (UWORD)H != dk->bf.h) return;
    len = (dk->cfg->dock_pos == MC_DOCK_BOTTOM) ? H : W;
    mod = (ULONG)W * 3UL;
    size = mod * (ULONG)H;

    if (uses_rtg_rgb_compositor(dk)) {
        under = (UBYTE *)AllocVec(size, MEMF_PUBLIC);
        dock = (UBYTE *)AllocVec(size, MEMF_PUBLIC);
        out = (UBYTE *)AllocVec(size, MEMF_PUBLIC);
        if (!under || !dock || !out) goto done;
        InitRastPort(&urp);
        urp.BitMap = dk->under_bm;
        gfx_read_rgb(under, (UWORD)mod, &urp, 0, 0, (UWORD)W, (UWORD)H);
        gfx_read_rgb(dock, (UWORD)mod, &dk->bf.rp, 0, 0, (UWORD)W, (UWORD)H);
    } else {
        tmp = alloc_screen_bitmap(dk->scr, W, H);
        if (!tmp) goto done;
    }

    for (f = 1; f <= frames; f++) {
        /* eases out on the way in, speeds up on the way out */
        LONG rest = in ? frames - f : f;
        WORD off = (WORD)((LONG)len * rest * rest / ((LONG)frames * frames));
        ULONG t0 = perf_now(), late;
        WORD sx = 0, sy = 0;

        if (dk->cfg->dock_pos == MC_DOCK_BOTTOM) sy = off;
        else sx = (dk->cfg->dock_pos == MC_DOCK_LEFT) ? (WORD)-off : off;

        if (out) {
            compose_slide(out, under, dock, W, H, sx, sy);
            gfx_write_rgb(out, (UWORD)mod, dk->win->RPort, 0, 0, (UWORD)W, (UWORD)H);
        } else {
            /* planar screens: the panel is opaque, move it as a whole */
            WORD cw = (WORD)(W - (sx < 0 ? -sx : sx));
            WORD ch = (WORD)(H - sy);
            BltBitMap(dk->under_bm, 0, 0, tmp, 0, 0, W, H, 0xC0, 0xFF, NULL);
            if (cw > 0 && ch > 0) {
                BltBitMap(dk->bf.bm, sx < 0 ? -sx : 0, 0, tmp, sx > 0 ? sx : 0, sy,
                          cw, ch, 0xC0, 0xFF, NULL);
            }
            BltBitMapRastPort(tmp, 0, 0, dk->win->RPort, 0, 0, (UWORD)W, (UWORD)H, 0xC0);
        }
        /* on a slow Amiga fewer steps, so that it takes no longer than elsewhere */
        late = perf_ms(t0) / 20;
        if (late && f < frames) f = (f + (LONG)late < frames) ? (WORD)(f + late) : (WORD)(frames - 1);
        Delay(1);
    }

done:
    if (under) FreeVec(under);
    if (dock) FreeVec(dock);
    if (out) FreeVec(out);
    if (tmp) {
        WaitBlit();
        FreeBitMap(tmp);
    }
}

/* Closes the auto-hidden Dock, sliding it away first. */
static void dock_slide_away(McDock *dk) {
    ULONG sig, lock;

    close_tooltip(dk);
    lock = LockIBase(0);
    sig = compute_dock_overlap_unlocked(dk);
    UnlockIBase(lock);
    /* a window moved underneath: the copy is stale, so just close */
    if (sig == dk->under_sig) {
        dk->bf.ready = FALSE;
        dock_slide(dk, FALSE);
    }
    dock_close(dk);
}

static void dock_reopen_fresh_bg(McDock *dk) {
    struct Window *behind = NULL;
    BOOL keep_covered = FALSE;

    if (dk->is_open && dk->win && dk->cfg->dock_visibility != MC_DOCK_VIS_ALWAYS_TOP &&
        win_mgr_is_covered(dk->win)) {
        keep_covered = TRUE;
        behind = win_mgr_window_behind(dk->win);
    }
    dock_close(dk);
    if (GfxBase) {
        WaitTOF();
        WaitTOF();
    }
    dock_open(dk);
    if (keep_covered && dk->is_open && dk->win) {
        win_mgr_restore_depth(dk->win, behind);
        /* The glass background shows the covering window: take it again
         * once the Dock is in front. */
        dk->bg_recapture_ticks = 3;
    }
}

/* While the Dock is hidden an AppWindow on a thin strip at its edge still takes
 * dropped icons. Workbench would not wait for a Dock window opened in the middle of
 * a drag, so something has to be there before the drag starts. */
static void close_edge_strip(McDock *dk) {
    if (dk->edge_app && WorkbenchBase) {
        RemoveAppWindow(dk->edge_app);
        dk->edge_app = NULL;
    }
    if (dk->edge_win) {
        rt_close_window(dk->edge_win);
        dk->edge_win = NULL;
    }
    dk->edge_age = 0;
}

static void open_edge_strip(McDock *dk) {
    struct Screen *scr;
    struct TagItem tags[10];
    WORD x, y, w, h, sw = 0, sh = 0, bar = 0;
    BOOL wb = FALSE;
    ULONG lock;
    const WORD t = 3;

    struct Screen *home;

    if (dk->edge_win || !WorkbenchBase || !dk->app_port) return;
    home = win_mgr_home_screen(dk->cfg->all_screens);
    lock = LockIBase(0);
    scr = IntuitionBase->FirstScreen;
    if (scr && scr == home) {
        wb = TRUE;
        sw = scr->Width;
        sh = scr->Height;
        bar = scr->BarHeight;
    }
    UnlockIBase(lock);
    if (!wb) return;

    if (dk->cfg->dock_pos == MC_DOCK_BOTTOM) {
        x = 0; y = (WORD)(sh - t); w = sw; h = t;
    } else if (dk->cfg->dock_pos == MC_DOCK_LEFT) {
        x = 0; y = (WORD)(bar + 1); w = t; h = (WORD)(sh - bar - 1);
    } else {
        x = (WORD)(sw - t); y = (WORD)(bar + 1); w = t; h = (WORD)(sh - bar - 1);
    }

    tags[0].ti_Tag = WA_CustomScreen;  tags[0].ti_Data = (ULONG)scr;
    tags[1].ti_Tag = WA_Left;          tags[1].ti_Data = (ULONG)x;
    tags[2].ti_Tag = WA_Top;           tags[2].ti_Data = (ULONG)y;
    tags[3].ti_Tag = WA_Width;         tags[3].ti_Data = (ULONG)w;
    tags[4].ti_Tag = WA_Height;        tags[4].ti_Data = (ULONG)h;
    tags[5].ti_Tag = WA_Borderless;    tags[5].ti_Data = TRUE;
    tags[6].ti_Tag = WA_Activate;      tags[6].ti_Data = FALSE;
    tags[7].ti_Tag = WA_SimpleRefresh; tags[7].ti_Data = TRUE;
    tags[8].ti_Tag = WA_BackFill;      tags[8].ti_Data = (ULONG)LAYERS_NOBACKFILL;
    tags[9].ti_Tag = TAG_DONE;         tags[9].ti_Data = 0;
    dk->edge_win = rt_open_window(tags);
    if (dk->edge_win) {
        dk->edge_app = AddAppWindowA(3, 0, dk->edge_win, dk->app_port, NULL);
        dk->edge_age = 0;
    }
}

/* Called while the Dock is hidden. The strip keeps the pixels it was opened over, so it
 * is renewed now and then; never while a button is held, as that could be a drag. */
static void edge_strip_tick(McDock *dk) {
    if (!dk->edge_win) {
        if (!rmb_trap_lmb_down()) open_edge_strip(dk);
        return;
    }
    if (rmb_trap_lmb_down()) return;
    if (++dk->edge_age >= 20) {
        close_edge_strip(dk);
        open_edge_strip(dk);
    } else if (win_mgr_is_covered(dk->edge_win)) {
        WindowToFront(dk->edge_win);
    }
}

/* Opens the Dock window at the given box and registers it for dropped icons. */
static BOOL open_dock_window(McDock *dk, WORD x, WORD y, WORD w, WORD h, BOOL pre_rendered) {
    struct TagItem tags[13];
    int ti = 10;

    tags[0].ti_Tag  = WA_CustomScreen;  tags[0].ti_Data  = (ULONG)dk->scr;
    tags[1].ti_Tag  = WA_Left;          tags[1].ti_Data  = (ULONG)x;
    tags[2].ti_Tag  = WA_Top;           tags[2].ti_Data  = (ULONG)y;
    tags[3].ti_Tag  = WA_Width;         tags[3].ti_Data  = (ULONG)w;
    tags[4].ti_Tag  = WA_Height;        tags[4].ti_Data  = (ULONG)h;
    tags[5].ti_Tag  = WA_Borderless;    tags[5].ti_Data  = TRUE;
    tags[6].ti_Tag  = WA_Activate;      tags[6].ti_Data  = FALSE;
    tags[7].ti_Tag  = WA_RMBTrap;       tags[7].ti_Data  = TRUE;
    tags[8].ti_Tag  = WA_SimpleRefresh; tags[8].ti_Data  = TRUE;
    tags[9].ti_Tag  = WA_IDCMP;
    tags[9].ti_Data = IDCMP_MOUSEBUTTONS | IDCMP_REFRESHWINDOW | IDCMP_NEWSIZE |
                      IDCMP_RAWKEY | IDCMP_INACTIVEWINDOW;
    if (pre_rendered) {
        tags[ti].ti_Tag = WA_BackFill; tags[ti].ti_Data = (ULONG)&dk->bf.hook; ti++;
    }
    tags[ti].ti_Tag = TAG_DONE;         tags[ti].ti_Data = 0;

    dk->win = rt_open_window(tags);
    if (!dk->win) return FALSE;

    if (dk->dri && dk->dri->dri_Font) SetFont(dk->win->RPort, dk->dri->dri_Font);
    else if (dk->scr->RastPort.Font)  SetFont(dk->win->RPort, dk->scr->RastPort.Font);

    if (WorkbenchBase && dk->app_port) {
        dk->app_win = AddAppWindowA(1, 0, dk->win, dk->app_port, NULL);
    }
    return TRUE;
}

BOOL dock_open(McDock *dk) {
    struct Screen *scr;
    WORD dx, dy, dw, dh;
    ULONG lock;
    BOOL pre_rendered;
    BOOL slide = dk->slide_next;

    dk->slide_next = FALSE;
    if (dk->is_open) return TRUE;
    if (!dk->cfg->dock_enabled) return FALSE;
    close_edge_strip(dk);

    scr = win_mgr_home_screen(dk->cfg->all_screens);
    if (!scr) return FALSE;

    dk->scr = scr;
    alloc_dock_palette(dk);

    win_mgr_collect(&dk->wins, NULL, dk->cfg->show_backdrop, dk->cfg->show_docks,
                    dk->cfg->ignore_titles, FALSE);
    rebuild_dock_groups(dk);
    dk->last_sig = win_mgr_get_state_signature(dk->cfg->show_backdrop, dk->cfg->show_docks,
                                               dk->cfg->ignore_titles, FALSE);

    dk->labels_auto_hidden = dock_wants_auto_hide_labels(dk, scr, dk->group_count);
    compute_dock_geometry(dk, scr, dk->group_count, &dx, &dy, &dw, &dh);

    ensure_wallpaper_loaded(dk);
    if (uses_rtg_rgb_compositor(dk)) {
        capture_bg_rect(dk, dx, dy, dw, dh);
    }

    pre_rendered = ensure_backfill_cache(&dk->bf, scr, dk->dri, dw, dh);
    if (pre_rendered) {
        render_dock_into_rp(dk, &dk->bf.rp, dw, dh);
        WaitBlit();
        dk->bf.ready = TRUE;
    }

    free_under_dock(dk);
    if (dk->cfg->dock_visibility == MC_DOCK_VIS_AUTOHIDE) {
        grab_under_dock(dk, scr, dx, dy, dw, dh);
    }
    slide = slide && pre_rendered && dk->under_bm;
    /* While it slides in, the backfill hook must leave the screen alone. */
    if (slide) dk->bf.ready = FALSE;

    if (!open_dock_window(dk, dx, dy, dw, dh, pre_rendered)) {
        free_backfill_cache(&dk->bf);
        free_dock_palette(dk);
        dk->scr = NULL;
        return FALSE;
    }

    dk->is_open = TRUE;
    lock = LockIBase(0);
    dk->last_overlap_sig = compute_dock_overlap_unlocked(dk);
    UnlockIBase(lock);
    dk->under_sig = dk->last_overlap_sig;
    dk->bg_recapture_ticks = 0;
    if (slide) {
        dock_slide(dk, TRUE);
        dk->bf.ready = TRUE;
        BltBitMapRastPort(dk->bf.bm, 0, 0, dk->win->RPort, 0, 0, dk->bf.w, dk->bf.h, 0xC0);
    }
    if (!pre_rendered || dk->win->Width != dw || dk->win->Height != dh) {
        render_dock(dk);
    }
    return TRUE;
}

void dock_close(McDock *dk) {
    close_edge_strip(dk);
    close_tooltip(dk);
    fl_close(dk);
    close_subdock(dk);
    popup_menu_close(&dk->popup);
    dk->drag_active = FALSE;
    dk->lmb_down = FALSE;
    dk->move_pick_active = FALSE;
    dk->win_drag = FALSE;
    dk->win_follow = FALSE;
    dk->knob_down = FALSE;
    if (!dk->is_open) return;
    rmb_trap_watch(dk->dock_id, NULL);
    dk->bf.ready = FALSE;
    if (dk->win) clear_move_cursor(dk);
    if (dk->app_win && WorkbenchBase) {
        RemoveAppWindow(dk->app_win);
        dk->app_win = NULL;
    }
    if (dk->app_port) {
        struct Message *m;
        while ((m = GetMsg(dk->app_port)) != NULL) ReplyMsg(m);
    }
    if (dk->win) {
        rt_close_window(dk->win);
        dk->win = NULL;
    }
    free_backfill_cache(&dk->bf);
    free_dock_base(dk);
    free_under_dock(dk);
    free_dock_palette(dk);
    dk->scr = NULL;
    dk->is_open = FALSE;
    clear_dhits(dk);
}

static void resize_and_render_subdock(McDock *dk);

void dock_backdrop_changed(McDock *dk) {
    dock_touch(dk);
    if (!dk->is_open || !dk->win || dk->win_drag || dk->win_follow) return;
    if (uses_rtg_rgb_compositor(dk)) dock_reopen_fresh_bg(dk);
}

void dock_reapply_layout_and_bg(McDock *dk, BOOL recapture_bg) {
    dock_touch(dk);
    if (!dk->cfg->dock_enabled) {
        dock_close(dk);
        return;
    }
    if (!dk->is_open) {
        dock_open(dk);
        return;
    }
    if (recapture_bg) {
        WORD dx, dy, dw, dh;
        free_dock_palette(dk);
        alloc_dock_palette(dk);
        ensure_wallpaper_loaded(dk);
        rebuild_dock_groups(dk);
        dk->labels_auto_hidden = dock_wants_auto_hide_labels(dk, dk->scr, dk->group_count);
        compute_dock_geometry(dk, dk->scr, dk->group_count, &dx, &dy, &dw, &dh);

        if (uses_rtg_rgb_compositor(dk)) {
            BOOL same_box = (dk->win &&
                             dx == dk->win->LeftEdge && dy == dk->win->TopEdge &&
                             dw == dk->win->Width && dh == dk->win->Height);
            if (same_box && dk->bg_valid &&
                dk->bg_x == dx && dk->bg_y == dy && dk->bg_w == dw && dk->bg_h == dh) {
                render_dock(dk);
                if (dk->sub_open) resize_and_render_subdock(dk);
                return;
            }
            dock_reopen_fresh_bg(dk);
            return;
        }
    }
    dock_refresh_if_changed(dk, TRUE);
    if (dk->sub_open) resize_and_render_subdock(dk);
}

/* ---- Changing what the Dock shows without closing it ----
 *
 * The new Dock is drawn off screen and a window covering the old and the new box
 * shows the steps in between: the panel grows or shrinks, icons slide to their new
 * places, new ones fade in and removed ones fade out. The real Dock window is then
 * swapped underneath it, so nothing is ever seen half drawn. */

#define MC_MORPH_FRAMES 6

struct McMorphItem {
    ULONG id;
    WORD x0, y0, x1, y1;
};
typedef struct McMorphItem McMorphItem;

static McMorphItem g_morph_old[MAX_DOCK_HITS], g_morph_new[MAX_DOCK_HITS];

static ULONG morph_hash(const char *p) {
    ULONG h = 2166136261UL;
    while (*p) { h ^= (UBYTE)*p++; h *= 16777619UL; }
    return h;
}

/* What makes an item the same item before and after a change. */
static ULONG morph_group_id(const McDock *dk, const McDockGroup *g) {
    if (g->is_mc_icon) return 2;
    if (g->is_subdock) return 0x100UL + g->subdock_id;
    if (g->is_pinned) return morph_hash(g->pin_path);
    if (g->count > 0) return (ULONG)dk->wins.items[g->win_indices[0]].win;
    return morph_hash(g->key);
}

static int morph_snapshot(const McDock *dk, McMorphItem *out) {
    int i, n = 0;
    for (i = 0; i < dk->num_dhits; i++) {
        const DockHit *h = &dk->dhits[i];
        if (h->kind == DHIT_WIN_ITEM) {
            if (h->index < 0 || h->index >= dk->group_count) continue;
            out[n].id = morph_group_id(dk, &dk->groups[h->index]);
        } else if (h->kind == DHIT_SEPARATOR) {
            out[n].id = 1;
        } else {
            continue;
        }
        out[n].x0 = h->x0; out[n].y0 = h->y0;
        out[n].x1 = h->x1; out[n].y1 = h->y1;
        n++;
    }
    return n;
}

/* TRUE when the groups are no longer the items that were drawn. */
static BOOL morph_items_differ(const McDock *dk, const McMorphItem *old_it, int old_n) {
    int i, gi = 0;
    for (i = 0; i < old_n; i++) {
        if (old_it[i].id == 1) continue;
        if (gi >= dk->group_count || morph_group_id(dk, &dk->groups[gi]) != old_it[i].id) return TRUE;
        gi++;
    }
    return gi != dk->group_count;
}

static void morph_read(const struct McDock *dk, struct BitMap *bm, UBYTE *buf,
                       WORD x, WORD y, WORD w, WORD h) {
    struct RastPort rp;
    InitRastPort(&rp);
    rp.BitMap = bm ? bm : dk->scr->RastPort.BitMap;
    gfx_read_rgb(buf, (UWORD)((ULONG)w * 3UL), &rp, (UWORD)x, (UWORD)y, (UWORD)w, (UWORD)h);
}

/* Copies a w*h block between two RGB buffers of widths dw and sw. */
static void morph_copy(UBYTE *dst, WORD dw, WORD dx, WORD dy,
                       const UBYTE *src, WORD sw, WORD sx, WORD sy, WORD w, WORD h) {
    WORD y;
    for (y = 0; y < h; y++) {
        CopyMem((APTR)(src + ((ULONG)(sy + y) * (ULONG)sw + (ULONG)sx) * 3UL),
                (APTR)(dst + ((ULONG)(dy + y) * (ULONG)dw + (ULONG)dx) * 3UL),
                (ULONG)w * 3UL);
    }
}

/* The empty panel of size w*h over the background bg, left in dk->work_rgb. */
static void morph_panel(McDock *dk, const UBYTE *bg, WORD w, WORD h) {
    McBgParams bp;
    resolve_dock_bg_params(dk, &bp);
    bp.bg_raw_rgb = (UBYTE *)bg;
    bp.bg_w = w;
    bp.bg_h = h;
    bp.bg_valid = TRUE;
    build_bg_into_work_p(dk, &bp, w, h);
}

/* Puts one item (the pixels of img that differ from the empty panel) at px,py. */
static void morph_item(UBYTE *out, WORD ow, WORD oh, WORD px, WORD py,
                       const UBYTE *img, const UBYTE *panel, WORD iw, WORD ih,
                       const McMorphItem *it, ULONG alpha) {
    WORD x, y, w = (WORD)(it->x1 - it->x0 + 1), h = (WORD)(it->y1 - it->y0 + 1);

    for (y = 0; y < h; y++) {
        WORD sy = (WORD)(it->y0 + y), dy = (WORD)(py + y);
        if (sy < 0 || sy >= ih || dy < 0 || dy >= oh) continue;
        for (x = 0; x < w; x++) {
            WORD sx = (WORD)(it->x0 + x), dx = (WORD)(px + x);
            const UBYTE *s, *p;
            UBYTE *d;
            if (sx < 0 || sx >= iw || dx < 0 || dx >= ow) continue;
            s = img + ((ULONG)sy * (ULONG)iw + (ULONG)sx) * 3UL;
            p = panel + ((ULONG)sy * (ULONG)iw + (ULONG)sx) * 3UL;
            if (s[0] == p[0] && s[1] == p[1] && s[2] == p[2]) continue;
            d = out + ((ULONG)dy * (ULONG)ow + (ULONG)dx) * 3UL;
            if (alpha >= 255) { d[0] = s[0]; d[1] = s[1]; d[2] = s[2]; }
            else blend_px_rgb(d, s[0], s[1], s[2], alpha);
        }
    }
}

static WORD morph_lerp(WORD a, WORD b, LONG e) {
    return (WORD)(a + ((LONG)(b - a) * e) / 256L);
}

/* Takes over the RGB buffer as the background of a Dock at x,y,w,h. */
static void morph_set_bg(McDock *dk, UBYTE *buf, WORD x, WORD y, WORD w, WORD h) {
    dock_touch(dk);
    if (dk->bg_raw_rgb) FreeVec(dk->bg_raw_rgb);
    dk->bg_raw_rgb = buf;
    dk->bg_raw_cap = (ULONG)w * (ULONG)h * 3UL;
    dk->bg_x = x; dk->bg_y = y; dk->bg_w = w; dk->bg_h = h;
    dk->bg_valid = TRUE;
}

/* Brings the open Dock to dk->groups. `fresh` takes the background anew, for when a
 * window behind the Dock has changed; that needs the old Dock gone for two frames.
 * FALSE means nothing was done and the caller has to reopen it. */
static BOOL morph_dock(McDock *dk, const McMorphItem *old_it, int old_n, BOOL fresh) {
    WORD ox, oy, ow, oh, nx, ny, nw, nh, ux, uy, uw, uh;
    UBYTE *under = NULL, *out = NULL, *oldimg = NULL, *newimg = NULL, *newbg = NULL;
    UBYTE *oldpanel = NULL, *newpanel = NULL, *crop = NULL;
    struct BitMap *tmp = NULL;
    struct RastPort trp;
    struct Window *cover = NULL, *behind = NULL;
    BOOL keep_covered = FALSE;
    struct TagItem tags[9];
    ULONG osize, nsize, usize, lock;
    int new_n, k, i, j, frames = MC_MORPH_FRAMES;
    BOOL quick;
    BOOL used[MAX_DOCK_HITS];
    BOOL done = FALSE;

    if (!dk->is_open || !dk->win || !dk->scr || !uses_rtg_rgb_compositor(dk)) return FALSE;
    ox = dk->win->LeftEdge; oy = dk->win->TopEdge; ow = dk->win->Width; oh = dk->win->Height;
    if (!dk->bg_valid || !dk->bg_raw_rgb || dk->bg_x != ox || dk->bg_y != oy ||
        dk->bg_w != ow || dk->bg_h != oh) {
        return FALSE;
    }
    compute_dock_geometry(dk, dk->scr, dk->group_count, &nx, &ny, &nw, &nh);
    if (nx < 0 || ny < 0 || nx + nw > dk->scr->Width || ny + nh > dk->scr->Height) return FALSE;
    close_tooltip(dk);
    nsize = (ULONG)nw * (ULONG)nh * 3UL;
    newbg = (UBYTE *)AllocVec(nsize, MEMF_PUBLIC);
    if (!newbg) return FALSE;

    if (win_mgr_is_covered(dk->win)) {
        /* Behind a window: resize in place, no steps and no change of depth. */
        WORD ix0 = (ox > nx) ? ox : nx, iy0 = (oy > ny) ? oy : ny;
        WORD ix1 = (WORD)((ox + ow < nx + nw) ? ox + ow : nx + nw);
        WORD iy1 = (WORD)((oy + oh < ny + nh) ? oy + oh : ny + nh);
        morph_read(dk, NULL, newbg, nx, ny, nw, nh);
        if (ix1 > ix0 && iy1 > iy0) {
            morph_copy(newbg, nw, (WORD)(ix0 - nx), (WORD)(iy0 - ny), dk->bg_raw_rgb, ow,
                       (WORD)(ix0 - ox), (WORD)(iy0 - oy), (WORD)(ix1 - ix0), (WORD)(iy1 - iy0));
        }
        dk->bf.ready = FALSE;
        if (!ensure_backfill_cache(&dk->bf, dk->scr, dk->dri, nw, nh)) { FreeVec(newbg); return FALSE; }
        morph_set_bg(dk, newbg, nx, ny, nw, nh);
        render_dock_into_rp(dk, &dk->bf.rp, nw, nh);
        WaitBlit();
        dk->bf.ready = TRUE;
        ChangeWindowBox(dk->win, nx, ny, nw, nh);
        for (k = 0; k < 10 && (dk->win->Width != nw || dk->win->Height != nh ||
                               dk->win->LeftEdge != nx || dk->win->TopEdge != ny); k++) {
            WaitTOF();
        }
        BltBitMapRastPort(dk->bf.bm, 0, 0, dk->win->RPort, 0, 0, (UWORD)nw, (UWORD)nh, 0xC0);
        free_under_dock(dk);
        dk->bg_recapture_ticks = 3;   /* once it is in front again */
        return TRUE;
    }

    ux = (ox < nx) ? ox : nx;
    uy = (oy < ny) ? oy : ny;
    uw = (WORD)(((ox + ow > nx + nw) ? ox + ow : nx + nw) - ux);
    uh = (WORD)(((oy + oh > ny + nh) ? oy + oh : ny + nh) - uy);
    /* nothing moves, or no time for it: only the new Dock, without the steps */
    quick = perf_quick() || dk->cfg->dock_slide == MC_SLIDE_NONE || (nx == ox && ny == oy && nw == ow && nh == oh &&
                             !morph_items_differ(dk, old_it, old_n));
    if (quick) frames = 1;
    osize = (ULONG)ow * (ULONG)oh * 3UL;
    usize = (ULONG)uw * (ULONG)uh * 3UL;
    under    = (UBYTE *)AllocVec(usize, MEMF_PUBLIC);
    out      = (UBYTE *)AllocVec(usize, MEMF_PUBLIC);
    crop     = (UBYTE *)AllocVec(usize, MEMF_PUBLIC);
    oldimg   = (UBYTE *)AllocVec(osize, MEMF_PUBLIC);
    oldpanel = (UBYTE *)AllocVec(osize, MEMF_PUBLIC);
    newimg   = (UBYTE *)AllocVec(nsize, MEMF_PUBLIC);
    newpanel = (UBYTE *)AllocVec(nsize, MEMF_PUBLIC);
    tmp = alloc_screen_bitmap(dk->scr, uw, uh);
    if (!under || !out || !crop || !oldimg || !oldpanel || !newimg || !newpanel || !tmp) goto cleanup;
    InitRastPort(&trp);
    trp.BitMap = tmp;

    /* the empty old panel, read back through a screen bitmap like the Dock itself */
    if (!quick) {
        morph_panel(dk, dk->bg_raw_rgb, ow, oh);
        if (!dk->work_rgb) goto cleanup;
        gfx_write_rgb(dk->work_rgb, (UWORD)((ULONG)ow * 3UL), &trp, 0, 0, (UWORD)ow, (UWORD)oh);
        morph_read(dk, tmp, oldpanel, 0, 0, ow, oh);
    }

    morph_read(dk, NULL, oldimg, ox, oy, ow, oh);
    if (fresh) {
        dk->bf.ready = FALSE;
        rmb_trap_watch(dk->dock_id, NULL);
        if (dk->app_win && WorkbenchBase) { RemoveAppWindow(dk->app_win); dk->app_win = NULL; }
        rt_close_window(dk->win);
        dk->win = NULL;
        WaitTOF();
        WaitTOF();
        morph_read(dk, NULL, under, ux, uy, uw, uh);
    } else {
        morph_read(dk, NULL, under, ux, uy, uw, uh);
        morph_copy(under, uw, (WORD)(ox - ux), (WORD)(oy - uy), dk->bg_raw_rgb, ow, 0, 0, ow, oh);
    }

    CopyMem(under, out, usize);
    morph_copy(out, uw, (WORD)(ox - ux), (WORD)(oy - uy), oldimg, ow, 0, 0, ow, oh);
    tags[0].ti_Tag = WA_CustomScreen;  tags[0].ti_Data = (ULONG)dk->scr;
    tags[1].ti_Tag = WA_Left;          tags[1].ti_Data = (ULONG)ux;
    tags[2].ti_Tag = WA_Top;           tags[2].ti_Data = (ULONG)uy;
    tags[3].ti_Tag = WA_Width;         tags[3].ti_Data = (ULONG)uw;
    tags[4].ti_Tag = WA_Height;        tags[4].ti_Data = (ULONG)uh;
    tags[5].ti_Tag = WA_Borderless;    tags[5].ti_Data = TRUE;
    tags[6].ti_Tag = WA_Activate;      tags[6].ti_Data = FALSE;
    tags[7].ti_Tag = WA_BackFill;      tags[7].ti_Data = (ULONG)LAYERS_NOBACKFILL;
    tags[8].ti_Tag = TAG_DONE;         tags[8].ti_Data = 0;
    cover = rt_open_window(tags);
    if (cover) gfx_write_rgb(out, (UWORD)((ULONG)uw * 3UL), cover->RPort, 0, 0, (UWORD)uw, (UWORD)uh);

    /* the new Dock, off screen */
    morph_copy(newbg, nw, 0, 0, under, uw, (WORD)(nx - ux), (WORD)(ny - uy), nw, nh);
    dk->bf.ready = FALSE;
    if (!ensure_backfill_cache(&dk->bf, dk->scr, dk->dri, nw, nh)) goto swap;
    morph_set_bg(dk, newbg, nx, ny, nw, nh);
    newbg = NULL;
    render_dock_into_rp(dk, &dk->bf.rp, nw, nh);
    WaitBlit();
    morph_read(dk, dk->bf.bm, newimg, 0, 0, nw, nh);
    new_n = morph_snapshot(dk, g_morph_new);
    if (!quick) {
        morph_panel(dk, dk->bg_raw_rgb, nw, nh);
        gfx_write_rgb(dk->work_rgb, (UWORD)((ULONG)nw * 3UL), &trp, 0, 0, (UWORD)nw, (UWORD)nh);
        morph_read(dk, tmp, newpanel, 0, 0, nw, nh);
    }

    if (nx == ox && ny == oy && nw == ow && nh == oh && old_n == new_n) {
        for (i = 0; i < new_n && g_morph_new[i].id == old_it[i].id; i++) { }
        if (i == new_n) frames = 1;   /* nothing moves */
    }

    for (k = 1; cover && k <= frames; k++) {
        ULONG t0 = perf_now();
        LONG e = 256L - ((LONG)(frames - k) * (frames - k) * 256L) / ((LONG)frames * frames);
        CopyMem(under, out, usize);
        if (k == frames) {
            morph_copy(out, uw, (WORD)(nx - ux), (WORD)(ny - uy), newimg, nw, 0, 0, nw, nh);
        } else {
            WORD rx = morph_lerp(ox, nx, e), ry = morph_lerp(oy, ny, e);
            WORD rw = morph_lerp(ow, nw, e), rh = morph_lerp(oh, nh, e);
            if (rx + rw > ux + uw) rw = (WORD)(ux + uw - rx);
            if (ry + rh > uy + uh) rh = (WORD)(uy + uh - ry);
            morph_copy(crop, rw, 0, 0, under, uw, (WORD)(rx - ux), (WORD)(ry - uy), rw, rh);
            morph_panel(dk, crop, rw, rh);
            morph_copy(out, uw, (WORD)(rx - ux), (WORD)(ry - uy), dk->work_rgb, rw, 0, 0, rw, rh);

            for (i = 0; i < old_n; i++) used[i] = FALSE;
            for (j = 0; j < new_n; j++) {
                const McMorphItem *n = &g_morph_new[j];
                WORD px = (WORD)(nx + n->x0), py = (WORD)(ny + n->y0);
                ULONG alpha = (ULONG)(e * 255L / 256L);
                for (i = 0; i < old_n; i++) {
                    if (!used[i] && old_it[i].id == n->id) {
                        used[i] = TRUE;
                        px = morph_lerp((WORD)(ox + old_it[i].x0), px, e);
                        py = morph_lerp((WORD)(oy + old_it[i].y0), py, e);
                        alpha = 255;
                        break;
                    }
                }
                morph_item(out, uw, uh, (WORD)(px - ux), (WORD)(py - uy),
                           newimg, newpanel, nw, nh, n, alpha);
            }
            for (i = 0; i < old_n; i++) {
                if (used[i]) continue;
                morph_item(out, uw, uh, (WORD)(ox + old_it[i].x0 - ux), (WORD)(oy + old_it[i].y0 - uy),
                           oldimg, oldpanel, ow, oh, &old_it[i], (ULONG)((256L - e) * 255L / 256L));
            }
        }
        gfx_write_rgb(out, (UWORD)((ULONG)uw * 3UL), cover->RPort, 0, 0, (UWORD)uw, (UWORD)uh);
        if (perf_end(PERF_STEP, t0) > 60 && k < frames - 1) k = frames - 1;   /* too slow to look like moving */
        if (k < frames) Delay(1);
    }

swap:
    /* the real Dock window: the old one goes away under the cover, the new one opens on it */
    /* a window that opened over the Dock during the steps stays over it */
    if (cover && dk->cfg->dock_visibility != MC_DOCK_VIS_ALWAYS_TOP && win_mgr_is_covered(cover)) {
        keep_covered = TRUE;
        behind = win_mgr_window_behind(cover);
    }
    if (dk->win) {
        rmb_trap_watch(dk->dock_id, NULL);
        if (dk->app_win && WorkbenchBase) { RemoveAppWindow(dk->app_win); dk->app_win = NULL; }
        rt_close_window(dk->win);
        dk->win = NULL;
    }
    dk->bf.ready = TRUE;
    done = dk->bf.bm != NULL && open_dock_window(dk, nx, ny, nw, nh, TRUE);
    if (done && keep_covered) win_mgr_restore_depth(dk->win, behind);
    if (cover) rt_close_window(cover);

    if (done) {
        rmb_trap_watch(dk->dock_id, dk->win);
        free_under_dock(dk);
        if (dk->cfg->dock_visibility == MC_DOCK_VIS_AUTOHIDE &&
            (dk->under_bm = alloc_screen_bitmap(dk->scr, nw, nh)) != NULL) {
            struct RastPort urp;
            InitRastPort(&urp);
            urp.BitMap = dk->under_bm;
            dk->under_w = nw;
            dk->under_h = nh;
            morph_copy(crop, nw, 0, 0, under, uw, (WORD)(nx - ux), (WORD)(ny - uy), nw, nh);
            gfx_write_rgb(crop, (UWORD)((ULONG)nw * 3UL), &urp, 0, 0, (UWORD)nw, (UWORD)nh);
        }
        lock = LockIBase(0);
        dk->last_overlap_sig = compute_dock_overlap_unlocked(dk);
        UnlockIBase(lock);
        dk->under_sig = dk->last_overlap_sig;
        dk->bg_recapture_ticks = 0;
    } else {
        dock_close(dk);   /* could not open it again: start over */
        dock_open(dk);
        done = TRUE;
    }

cleanup:
    if (tmp) { WaitBlit(); FreeBitMap(tmp); }
    if (under) FreeVec(under);
    if (out) FreeVec(out);
    if (crop) FreeVec(crop);
    if (oldimg) FreeVec(oldimg);
    if (oldpanel) FreeVec(oldpanel);
    if (newimg) FreeVec(newimg);
    if (newpanel) FreeVec(newpanel);
    if (newbg) FreeVec(newbg);
    return done;
}

static BOOL dock_morph(McDock *dk, const McMorphItem *old_it, int old_n, BOOL fresh) {
    ULONG t0 = perf_now();
    BOOL done = morph_dock(dk, old_it, old_n, fresh);
    perf_end(PERF_CHANGE, t0);
    return done;
}

/* A program was kept in the Dock or removed from it: show that without reopening. */
/* Plugins that have left the Dock end: they may have been at work all the time. */
static void drop_unused_plugins(McDock *dk) {
    int i, k;
    for (i = dk->plugs.count - 1; i >= 0; i--) {
        for (k = 0; k < dk->pinned_count; k++) {
            if (dk->pinned[k].is_plugin && rt_stricmp(dk->pinned[k].path, dk->plugs.slot[i].path) == 0) break;
        }
        if (k == dk->pinned_count) dplug_unload(&dk->plugs, i);
    }
}

static void items_changed(McDock *dk);

static void dock_items_changed(McDock *dk) {
    items_changed(dk);
    drop_unused_plugins(dk);
}

static void items_changed(McDock *dk) {
    if (dk->is_open && dk->win && dk->cfg->dock_enabled) {
        int n = morph_snapshot(dk, g_morph_old);
        rebuild_dock_groups(dk);
        if (dock_morph(dk, g_morph_old, n, FALSE)) return;
    }
    dock_reapply_layout_and_bg(dk, TRUE);
}

void dock_set_folded(McDock *dk, BOOL folded) {
    if (dk->folded == folded) return;
    close_tooltip(dk);
    close_subdock(dk);
    fl_close(dk);
    dk->folded = folded;
    fold_store(dk->dock_id, folded, dk->knob_first);
    dock_items_changed(dk);   /* the icons slide in or out */
}

void dock_set_ops_open(McDock *dk, BOOL open) {
    if (dk->ops_open == open) return;
    dk->ops_open = open;
    dock_refresh_if_changed(dk, TRUE);
}

void dock_refresh_if_changed(McDock *dk, BOOL force) {
    ULONG sig, cx_sig;
    int old_n;
    WORD dx, dy, dw, dh;
    struct Screen *front;
    ULONG lock;
    BOOL old_hide;

    if (!dk->is_open || !dk->win) return;
    if (!force && (dk->popup.is_open || dk->sub_open ||
                   dk->drag_active || dk->move_pick_active ||
                   (dk->tt_win && dk->tt_is_preview))) {
        return;
    }

    front = win_mgr_home_screen(dk->cfg->all_screens);
    if (front && front != dk->scr) {
        dock_close(dk);
        dock_open(dk);
        return;
    }

    sig = win_mgr_get_state_signature(dk->cfg->show_backdrop, dk->cfg->show_docks,
                                      dk->cfg->ignore_titles, FALSE);
    cx_sig = refresh_broker_cache(dk);
    if (!force && sig == dk->last_sig && cx_sig == dk->last_cx_sig) return;

    dk->last_sig = sig;
    dk->last_cx_sig = cx_sig;
    if (dk->tt_win) close_tooltip(dk);
    old_n = morph_snapshot(dk, g_morph_old);
    old_hide = dk->labels_auto_hidden;
    win_mgr_collect(&dk->wins, NULL, dk->cfg->show_backdrop, dk->cfg->show_docks,
                    dk->cfg->ignore_titles, FALSE);
    rebuild_dock_groups(dk);
    dk->labels_auto_hidden = dock_wants_auto_hide_labels(dk, dk->scr, dk->group_count);
    compute_dock_geometry(dk, dk->scr, dk->group_count, &dx, &dy, &dw, &dh);

    if (uses_rtg_rgb_compositor(dk) &&
        (dx != dk->win->LeftEdge || dy != dk->win->TopEdge ||
         dw != dk->win->Width || dh != dk->win->Height ||
         old_hide != dk->labels_auto_hidden ||
         morph_items_differ(dk, g_morph_old, old_n))) {
        BOOL fresh;
        lock = LockIBase(0);
        fresh = old_hide != dk->labels_auto_hidden || dk->bg_recapture_ticks > 0 ||
                compute_dock_overlap_unlocked(dk) != dk->last_overlap_sig;
        UnlockIBase(lock);
        if (dock_morph(dk, g_morph_old, old_n, fresh)) return;
    }

    if (dx != dk->win->LeftEdge || dy != dk->win->TopEdge ||
        dw != dk->win->Width || dh != dk->win->Height) {
        if (uses_rtg_rgb_compositor(dk)) {
            dock_reopen_fresh_bg(dk);
            return;
        }
        ChangeWindowBox(dk->win, dx, dy, dw, dh);
    }
    render_dock(dk);
}

static BOOL ensure_tt_scale_bm(McDock *dk, UWORD req_w, UWORD req_h, struct BitMap *friend_bm) {
    UWORD depth;
    if (!friend_bm) return FALSE;
    if (dk->tt_scale_bm && dk->tt_scale_w >= req_w && dk->tt_scale_h >= req_h) return TRUE;
    if (dk->tt_scale_bm) {
        WaitBlit();
        FreeBitMap(dk->tt_scale_bm);
        dk->tt_scale_bm = NULL;
    }
    depth = (UWORD)GetBitMapAttr(friend_bm, BMA_DEPTH);
    if (depth == 0 || depth > 32) depth = friend_bm->Depth;
    dk->tt_scale_bm = AllocBitMap(req_w, req_h, depth, BMF_MINPLANES | BMF_CLEAR, friend_bm);
    if (!dk->tt_scale_bm) {
        dk->tt_scale_w = 0;
        dk->tt_scale_h = 0;
        return FALSE;
    }
    dk->tt_scale_w = req_w;
    dk->tt_scale_h = req_h;
    return TRUE;
}

/* Title list: one row per window, no thumbnails. */
static void render_preview_rows(McDock *dk, struct RastPort *rp) {
    int c;
    for (c = 0; c < dk->tt_card_count; c++) {
        WORD x0 = dk->tt_cards[c].x0;
        WORD y0 = dk->tt_cards[c].y0;
        WORD x1 = dk->tt_cards[c].x1;
        WORD y1 = dk->tt_cards[c].y1;
        int wi = dk->tt_cards[c].win_idx;
        const McWindowEntry *e = (wi >= 0 && wi < dk->wins.count) ? &dk->wins.items[wi] : NULL;
        BOOL hi = (c == dk->tt_hover_card);

        d_fill_rect(rp, x0, y0, x1, y1, hi ? dk->pen_pv_hi : dk->pen_pv_bg);
        if (!e) continue;
        if (e->is_active) {
            d_fill_rect(rp, (WORD)(x0 + 2), (WORD)(y0 + 3), (WORD)(x0 + 4), (WORD)(y1 - 3), dk->pen_active);
        }
        d_text_clipped(rp, (WORD)(x0 + 10),
                       (WORD)(y0 + (y1 - y0 + 1 - rp->TxHeight) / 2 + rp->TxBaseline),
                       e->title, (WORD)(x1 - x0 - 14),
                       hi ? dk->pen_pv_hitext : dk->pen_pv_text);
    }
}

/* Row width that fits the longest title, within reason. */
static WORD preview_row_width(const McDock *dk, const McDockGroup *g, int rows, struct TextFont *font) {
    struct RastPort meas;
    WORD max_w = (WORD)(dk->scr->Width / 2);
    WORD w = 140;
    int c;

    InitRastPort(&meas);
    if (font) SetFont(&meas, font);
    for (c = 0; c < rows; c++) {
        const char *title = dk->wins.items[g->win_indices[c]].title;
        WORD need = (WORD)(TextLength(&meas, (CONST_STRPTR)title, rt_strlen(title)) + 24);
        if (need > w) w = need;
    }
    return w < max_w ? w : max_w;
}

static void render_hover_preview(McDock *dk) {
    struct RastPort *rp;
    WORD W, H, hdr_h;
    int c;

    if (!dk->tt_win || !dk->tt_is_preview) return;
    rp = dk->tt_win->RPort;
    W = dk->tt_win->Width;
    H = dk->tt_win->Height;
    hdr_h = (WORD)(rp->TxHeight + 5);
    if (hdr_h < 14) hdr_h = 14;

    d_fill_rect(rp, 0, 0, (WORD)(W - 1), (WORD)(H - 1), dk->pen_pv_bg);
    d_bevel(rp, 0, 0, (WORD)(W - 1), (WORD)(H - 1), dk->pen_shine, dk->pen_shadow, FALSE);

    if (dk->tt_is_list) {
        render_preview_rows(dk, rp);
        return;
    }

    for (c = 0; c < dk->tt_card_count; c++) {
        WORD x0 = dk->tt_cards[c].x0;
        WORD y0 = dk->tt_cards[c].y0;
        WORD x1 = dk->tt_cards[c].x1;
        WORD y1 = dk->tt_cards[c].y1;
        WORD cw = (WORD)(x1 - x0 + 1);
        int wi = dk->tt_cards[c].win_idx;
        McWindowEntry *e = (wi >= 0 && wi < dk->wins.count) ? &dk->wins.items[wi] : NULL;
        BOOL hi = (c == dk->tt_hover_card);
        BOOL act = (e && e->is_active);
        WORD bx0 = (WORD)(x0 + 3);
        WORD by0 = (WORD)(y0 + 2 + hdr_h + 1);
        WORD bw = (WORD)(cw - 6);
        WORD bh = (WORD)((y1 - 3) - by0 + 1);

        if (e) {
            e->thumb_bm = NULL;
            win_mgr_attach_thumb(e);
        }

        d_fill_rect(rp, x0, y0, x1, y1, hi ? dk->pen_pv_hi : dk->pen_pv_bg);
        if (e) {
            d_text_clipped(rp, (WORD)(x0 + 5),
                           (WORD)(y0 + 2 + (hdr_h - rp->TxHeight) / 2 + rp->TxBaseline),
                           e->title, (WORD)(cw - 10),
                           hi ? dk->pen_pv_hitext : dk->pen_pv_text);
        }
        if (act) {
            d_fill_rect(rp, (WORD)(x0 + 5), (WORD)(y0 + hdr_h), (WORD)(x1 - 5), (WORD)(y0 + hdr_h + 1),
                        dk->pen_active);
        }

        if (bw > 8 && bh > 8) {
            if (e && e->thumb_bm && e->thumb_w > 0 && e->thumb_h > 0) {
                UWORD fit_w, fit_h;
                ULONG tw = e->thumb_w;
                ULONG th = e->thumb_h;
                ULONG avail_w = (ULONG)(bw - 4);
                ULONG avail_h = (ULONG)(bh - 4);

                if (tw * avail_h >= th * avail_w) {
                    fit_w = (UWORD)avail_w;
                    fit_h = (UWORD)((avail_w * th) / tw);
                } else {
                    fit_h = (UWORD)avail_h;
                    fit_w = (UWORD)((avail_h * tw) / th);
                }
                if (fit_w > e->thumb_w || fit_h > e->thumb_h) {
                    fit_w = e->thumb_w;
                    fit_h = e->thumb_h;
                }
                if (fit_w < 8) fit_w = 8;
                if (fit_h < 8) fit_h = 8;
                if (fit_w > (UWORD)(bw - 2)) fit_w = (UWORD)(bw - 2);
                if (fit_h > (UWORD)(bh - 2)) fit_h = (UWORD)(bh - 2);

                {
                    WORD dx = (WORD)(bx0 + (bw - (WORD)fit_w) / 2);
                    WORD dy = (WORD)(by0 + (bh - (WORD)fit_h) / 2);
                    if (fit_w == e->thumb_w && fit_h == e->thumb_h) {
                        BltBitMapRastPort(e->thumb_bm, 0, 0, rp, dx, dy, fit_w, fit_h, 0xC0);
                    } else {
                        UWORD req_w = ScalerDiv(e->thumb_w, fit_w, e->thumb_w);
                        UWORD req_h = ScalerDiv(e->thumb_h, fit_h, e->thumb_h);
                        if (req_w < fit_w) req_w = fit_w;
                        if (req_h < fit_h) req_h = fit_h;
                        if (ensure_tt_scale_bm(dk, req_w, req_h, e->thumb_bm)) {
                            gfx_scale_bitmap(e->thumb_bm, e->thumb_w, e->thumb_h,
                                             dk->tt_scale_bm, fit_w, fit_h);
                            BltBitMapRastPort(dk->tt_scale_bm, 0, 0, rp, dx, dy, fit_w, fit_h, 0xC0);
                        }
                    }
                }
            } else if (e) {
                char dim[32], n1[12], n2[12];
                rt_fmt_s32(n1, e->width);
                rt_fmt_s32(n2, e->height);
                rt_strncpy(dim, n1, sizeof(dim));
                rt_strcat_safe(dim, "x", sizeof(dim));
                rt_strcat_safe(dim, n2, sizeof(dim));
                d_text_clipped(rp, (WORD)(bx0 + 12), (WORD)(by0 + bh / 2 + rp->TxBaseline / 2),
                               dim, (WORD)(bw - 24), hi ? dk->pen_pv_hitext : dk->pen_pv_text);
            }
        }
    }
}

static char g_tip[64];       /* what the text tooltip says */

static void open_tooltip_for_hit(McDock *dk, const DockHit *hb) {
    const McDockGroup *g;
    char text[64];
    struct TagItem tags[12];
    struct TextFont *font;
    struct RastPort meas;
    WORD tw, th, tx, ty, cx, cy;
    BOOL use_thumb_preview;
    struct Window *old_tt = NULL;

    if (!hb || hb->kind != DHIT_WIN_ITEM || hb->index < 0 || hb->index >= dk->group_count) {
        close_tooltip(dk);
        return;
    }

    g = &dk->groups[hb->index];
    if (g->is_separator) {
        close_tooltip(dk);
        return;
    }
    use_thumb_preview = (g->count > 0) &&
        ((dk->cfg->dock_hover_preview == MC_HOVER_BOTH) ||
         (dk->cfg->dock_hover_preview == MC_HOVER_TASKBAR && dk->cfg->dock_style == MC_DOCK_TASKBAR));

    if (!use_thumb_preview && !dk->cfg->dock_tooltip) {
        close_tooltip(dk);
        return;
    }

    if (dk->tt_win && dk->tt_dock_idx == hb->index && dk->tt_is_preview == use_thumb_preview) {
        return;
    }
    /* Moving from one text tooltip to the next: keep the old window until the new one
     * is drawn, so there is no empty moment in between. */
    if (!use_thumb_preview && dk->tt_win && !dk->tt_is_preview) {
        old_tt = dk->tt_win;
        dk->tt_win = NULL;
    }
    close_tooltip(dk);

    font = (dk->dri && dk->dri->dri_Font) ? dk->dri->dri_Font : dk->scr->RastPort.Font;
    cx = (WORD)(dk->win->LeftEdge + (hb->x0 + hb->x1) / 2);
    cy = (WORD)(dk->win->TopEdge + (hb->y0 + hb->y1) / 2);

    if (use_thumb_preview) {
        int ncards = g->count;
        int c;
        WORD card_w, card_h, gap = 6, pad = 6;
        BOOL vertical = (dk->cfg->dock_pos != MC_DOCK_BOTTOM);
        BOOL as_list = (dk->cfg->preview_style == MC_PREVIEW_LIST);
        int max_cards = as_list ? MC_MAX_HOVER_CARDS : MC_MAX_THUMB_CARDS;

        if (ncards > max_cards) ncards = max_cards;
        for (c = 0; c < ncards && !as_list; c++) {
            int wi = g->win_indices[c];
            win_mgr_capture_window(dk->wins.items[wi].win);
            win_mgr_attach_thumb(&dk->wins.items[wi]);
        }

        if (as_list) {
            gap = 0;
            pad = 4;
            card_h = (WORD)((font ? font->tf_YSize : 11) + 9);
            card_w = preview_row_width(dk, g, ncards, font);
            tw = (WORD)(card_w + 2 * pad);
            th = (WORD)(ncards * card_h + 2 * pad);
            if (!vertical) {
                tx = (WORD)(cx - tw / 2);
                ty = above_or_below(dk, th, 2);
            } else {
                tx = (dk->cfg->dock_pos == MC_DOCK_LEFT)
                     ? (WORD)(dk->win->LeftEdge + dk->win->Width + 2)
                     : (WORD)(dk->win->LeftEdge - tw - 2);
                ty = (WORD)(cy - th / 2);
            }
            vertical = TRUE; /* rows are stacked wherever the Dock is */
        } else if (!vertical) {
            WORD max_w = (WORD)(dk->scr->Width - 16);
            card_w = 142;
            card_h = 108;
            if (ncards * card_w + (ncards - 1) * gap + 2 * pad > max_w) {
                card_w = (WORD)((max_w - 2 * pad - (ncards - 1) * gap) / ncards);
                if (card_w < 84) card_w = 84;
                card_h = (WORD)((card_w * 3) / 4);
                if (card_h < 70) card_h = 70;
            }
            tw = (WORD)(ncards * card_w + (ncards - 1) * gap + 2 * pad);
            th = (WORD)(card_h + 2 * pad);
            tx = (WORD)(cx - tw / 2);
            ty = above_or_below(dk, th, 2);
        } else {
            WORD max_h = (WORD)(dk->scr->Height - dk->scr->BarHeight - 16);
            card_w = 152;
            card_h = 104;
            if (ncards * card_h + (ncards - 1) * gap + 2 * pad > max_h) {
                card_h = (WORD)((max_h - 2 * pad - (ncards - 1) * gap) / ncards);
                if (card_h < 62) card_h = 62;
            }
            tw = (WORD)(card_w + 2 * pad);
            th = (WORD)(ncards * card_h + (ncards - 1) * gap + 2 * pad);
            tx = (dk->cfg->dock_pos == MC_DOCK_LEFT)
                 ? (WORD)(dk->win->LeftEdge + dk->win->Width + 2)
                 : (WORD)(dk->win->LeftEdge - tw - 2);
            ty = (WORD)(cy - th / 2);
        }
        if (tx < 4) tx = 4;
        if (tx + tw > dk->scr->Width - 4) tx = (WORD)(dk->scr->Width - tw - 4);
        if (ty < dk->scr->BarHeight + 2) ty = (WORD)(dk->scr->BarHeight + 2);
        if (ty + th > dk->scr->Height - 4) ty = (WORD)(dk->scr->Height - th - 4);

        tags[0].ti_Tag  = WA_CustomScreen;  tags[0].ti_Data  = (ULONG)dk->scr;
        tags[1].ti_Tag  = WA_Left;          tags[1].ti_Data  = (ULONG)tx;
        tags[2].ti_Tag  = WA_Top;           tags[2].ti_Data  = (ULONG)ty;
        tags[3].ti_Tag  = WA_Width;         tags[3].ti_Data  = (ULONG)tw;
        tags[4].ti_Tag  = WA_Height;        tags[4].ti_Data  = (ULONG)th;
        tags[5].ti_Tag  = WA_Borderless;    tags[5].ti_Data  = TRUE;
        tags[6].ti_Tag  = WA_Activate;      tags[6].ti_Data  = FALSE;
        tags[7].ti_Tag  = WA_RMBTrap;       tags[7].ti_Data  = TRUE;
        tags[8].ti_Tag  = WA_SimpleRefresh; tags[8].ti_Data  = TRUE;
        tags[9].ti_Tag  = WA_BackFill;      tags[9].ti_Data  = (ULONG)LAYERS_NOBACKFILL;
        tags[10].ti_Tag = TAG_DONE;         tags[10].ti_Data = 0;
        /* Attach IDCMP for clickable preview cards */
        {
            struct TagItem ptags[12];
            int k;
            for (k = 0; k < 10; k++) ptags[k] = tags[k];
            ptags[10].ti_Tag = WA_IDCMP;
            ptags[10].ti_Data = IDCMP_MOUSEBUTTONS | IDCMP_REFRESHWINDOW;
            ptags[11].ti_Tag = TAG_DONE;
            ptags[11].ti_Data = 0;
            dk->tt_win = rt_open_window(ptags);
        }
        if (!dk->tt_win) return;
        if (font) SetFont(dk->tt_win->RPort, font);

        dk->tt_is_preview = TRUE;
        dk->tt_is_list = as_list;
        dk->tt_dock_idx = hb->index;
        dk->tt_hover_card = -1;
        dk->tt_leave_ticks = 0;
        dk->tt_card_count = ncards;
        for (c = 0; c < ncards; c++) {
            int wi = g->win_indices[c];
            WORD x0 = vertical ? pad : (WORD)(pad + c * (card_w + gap));
            WORD y0 = vertical ? (WORD)(pad + c * (card_h + gap)) : pad;
            dk->tt_cards[c].x0 = x0;
            dk->tt_cards[c].y0 = y0;
            dk->tt_cards[c].x1 = (WORD)(x0 + card_w - 1);
            dk->tt_cards[c].y1 = (WORD)(y0 + card_h - 1);
            dk->tt_cards[c].win = dk->wins.items[wi].win;
            dk->tt_cards[c].win_idx = wi;
        }
        render_hover_preview(dk);
        return;
    }

    format_group_label(dk, g, text, sizeof(text));
    if (g->is_pinned && dk->pinned[g->pinned_idx].is_plugin && g->count == 0 &&
        !dk->pinned[g->pinned_idx].x.label[0]) {
        McDockPlug *pl = dplug_get(&dk->plugs, dk->pinned[g->pinned_idx].path);
        if (pl) dplug_text(pl, text, sizeof(text));
    }
    if (!text[0]) {
        if (old_tt) rt_close_window(old_tt);
        return;
    }
    rt_strncpy(g_tip, text, sizeof(g_tip));

    InitRastPort(&meas);
    if (font) SetFont(&meas, font);
    tw = (WORD)(TextLength(&meas, (CONST_STRPTR)text, rt_strlen(text)) + 14);
    th = (WORD)((font ? font->tf_YSize : 11) + 8);

    if (dk->cfg->dock_pos == MC_DOCK_BOTTOM) {
        tx = (WORD)(cx - tw / 2);
        ty = above_or_below(dk, th, 4);
    } else if (dk->cfg->dock_pos == MC_DOCK_LEFT) {
        tx = (WORD)(dk->win->LeftEdge + dk->win->Width + 4);
        ty = (WORD)(cy - th / 2);
    } else {
        tx = (WORD)(dk->win->LeftEdge - tw - 4);
        ty = (WORD)(cy - th / 2);
    }
    if (tx < 4) tx = 4;
    if (tx + tw > dk->scr->Width - 4) tx = (WORD)(dk->scr->Width - tw - 4);
    if (ty < dk->scr->BarHeight + 2) ty = (WORD)(dk->scr->BarHeight + 2);
    if (ty + th > dk->scr->Height - 4) ty = (WORD)(dk->scr->Height - th - 4);

    tags[0].ti_Tag  = WA_CustomScreen;  tags[0].ti_Data  = (ULONG)dk->scr;
    tags[1].ti_Tag  = WA_Left;          tags[1].ti_Data  = (ULONG)tx;
    tags[2].ti_Tag  = WA_Top;           tags[2].ti_Data  = (ULONG)ty;
    tags[3].ti_Tag  = WA_Width;         tags[3].ti_Data  = (ULONG)tw;
    tags[4].ti_Tag  = WA_Height;        tags[4].ti_Data  = (ULONG)th;
    tags[5].ti_Tag  = WA_Borderless;    tags[5].ti_Data  = TRUE;
    tags[6].ti_Tag  = WA_Activate;      tags[6].ti_Data  = FALSE;
    tags[7].ti_Tag  = WA_SimpleRefresh; tags[7].ti_Data  = TRUE;
    tags[8].ti_Tag  = WA_BackFill;      tags[8].ti_Data  = (ULONG)LAYERS_NOBACKFILL;
    tags[9].ti_Tag  = TAG_DONE;         tags[9].ti_Data  = 0;

    dk->tt_win = rt_open_window(tags);
    if (!dk->tt_win) {
        if (old_tt) rt_close_window(old_tt);
        return;
    }

    if (font) SetFont(dk->tt_win->RPort, font);
    d_fill_rect(dk->tt_win->RPort, 0, 0, (WORD)(tw - 1), (WORD)(th - 1), dk->pen_pv_bg);
    d_bevel(dk->tt_win->RPort, 0, 0, (WORD)(tw - 1), (WORD)(th - 1), dk->pen_shine, dk->pen_shadow, FALSE);
    d_text_clipped(dk->tt_win->RPort, 7, (WORD)(4 + (font ? font->tf_Baseline : 8)),
                   text, (WORD)(tw - 12), dk->pen_pv_text);
    dk->tt_dock_idx = hb->index;
    dk->tt_is_preview = FALSE;
    if (old_tt) rt_close_window(old_tt);
}

void dock_handle_tooltip_events(McDock *dk) {
    struct IntuiMessage *im;
    if (!dk->tt_win || !dk->tt_win->UserPort) return;

    while (dk->tt_win && (im = (struct IntuiMessage *)GetMsg(dk->tt_win->UserPort)) != NULL) {
        ULONG cls = im->Class;
        UWORD code = im->Code;
        WORD mx = im->MouseX;
        WORD my = im->MouseY;
        ReplyMsg((struct Message *)im);

        if (cls == IDCMP_REFRESHWINDOW) {
            BeginRefresh(dk->tt_win);
            if (dk->tt_is_preview) render_hover_preview(dk);
            EndRefresh(dk->tt_win, TRUE);
        } else if (cls == IDCMP_MOUSEBUTTONS) {
            if (code == SELECTDOWN && dk->tt_is_preview) {
                int c;
                struct Window *target = NULL;
                for (c = 0; c < dk->tt_card_count; c++) {
                    if (mx >= dk->tt_cards[c].x0 && mx <= dk->tt_cards[c].x1 &&
                        my >= dk->tt_cards[c].y0 && my <= dk->tt_cards[c].y1) {
                        target = dk->tt_cards[c].win;
                        break;
                    }
                }
                close_tooltip(dk);
                if (target) {
                    win_mgr_switch_to(target);
                    dock_refresh_if_changed(dk, TRUE);
                }
                return;
            } else if (code == MENUDOWN) {
                close_tooltip(dk);
                return;
            }
        }
    }
}

static BOOL dock_bg_uses_raw_pixels(const McDock *dk) {
    UBYTE m;
    if (!uses_rtg_rgb_compositor(dk) || !dk->bg_valid) return FALSE;
    if (dk->cfg->dock_frame_style == MC_FRAME_MACOS ||
        dk->cfg->dock_frame_style == MC_FRAME_ROUND_3D ||
        dk->cfg->dock_frame_style == MC_FRAME_NONE) {
        return TRUE;
    }
    m = effective_bg_mode(dk);
    if (m == MC_BG_GRAY || m == MC_BG_WALLPAPER) return FALSE;
    if (m == MC_BG_DARK) return TRUE;
    return (dk->cfg->dock_bg_opacity < 100);
}

static BOOL cursor_on_dock_edge(const McDock *dk, const struct Screen *scr, WORD mx, WORD my) {
    if (!dk || !dk->cfg || !scr) return FALSE;
    if (dk->cfg->dock_pos == MC_DOCK_BOTTOM) return (my >= (WORD)(scr->Height - 3));
    if (dk->cfg->dock_pos == MC_DOCK_LEFT)   return (mx <= 2);
    return (mx >= (WORD)(scr->Width - 3));
}

static void begin_knob_move(McDock *dk);

static int calc_drop_slot(const McDock *dk, WORD mx, WORD my, WORD *out_pos);

void dock_tick(McDock *dk, struct Window *ov_win, struct Window *prefs_win) {
    ULONG lock;
    struct Screen *scr;
    BOOL need_raise = FALSE;
    BOOL layers_free = TRUE;
    WORD mx = -1, my = -1;
    BOOL inside_dock = FALSE;
    BOOL inside_tt = FALSE;
    BOOL inside_sub = FALSE;
    BOOL inside_popup = FALSE;
    BOOL on_edge = FALSE;
    BOOL blocked_by_ui = FALSE;
    BOOL do_recapture = FALSE;
    BOOL track_bg;
    ULONG cur_osig;

    app_ctl_poll();
    if (dk->is_open && dk->scr) {
        layers_free = AttemptSemaphore(&dk->scr->LayerInfo.Lock);
        if (layers_free) ReleaseSemaphore(&dk->scr->LayerInfo.Lock);
    }
    if (layers_free) {
        rmb_trap_watch(dk->dock_id, dk->is_open ? dk->win : NULL);
        rmb_trap_watch_sub(dk->dock_id, dk->sub_open ? dk->sub_win : NULL);
    }
    if (dk->knob_down) {
        if (dk->dock_id && --dk->knob_ticks <= 0) begin_knob_move(dk);
        return;
    }
    if (layers_free && dk->is_open && !dk->win_drag && !dk->win_follow && dplug_tick(&dk->plugs)) render_dock(dk);

    if (!dk->cfg->dock_enabled) {
        close_edge_strip(dk);
        if (dk->is_open) dock_close(dk);
        return;
    }

    if (dk->cfg->dock_visibility != MC_DOCK_VIS_AUTOHIDE) {
        dk->autohide_leave_ticks = 0;
        if (!dk->is_open) {
            dock_open(dk);
            return;
        }
    } else if (!dk->is_open) {
        BOOL show_now = FALSE;
        struct Screen *home = win_mgr_home_screen(dk->cfg->all_screens);
        lock = LockIBase(0);
        scr = IntuitionBase->FirstScreen;
        if (scr && scr == home) {
            if (prefs_win) {
                show_now = TRUE;
            } else if (!ov_win && !rmb_trap_lmb_down() && cursor_on_dock_edge(dk, scr, scr->MouseX, scr->MouseY)) {
                show_now = TRUE;
            }
        }
        UnlockIBase(lock);
        if (show_now) {
            dk->autohide_leave_ticks = 0;
            dk->slide_next = TRUE;
            dock_open(dk);
        } else if (!prefs_win && !ov_win) {
            edge_strip_tick(dk);
        }
        return;
    }

    if (!dk->is_open || !dk->win) return;
    track_bg = dock_bg_uses_raw_pixels(dk);
    cur_osig = dk->last_overlap_sig;

    /* 1. Update launch clock animation */
    if (layers_free && dk->launching_active) {
        BOOL started = FALSE;
        int i;
        for (i = 0; i < dk->group_count; i++) {
            if (dk->groups[i].is_pinned &&
                dk->groups[i].pinned_idx == dk->launching_pinned_idx &&
                dk->groups[i].count > 0) {
                started = TRUE;
                break;
            }
        }
        if (started || dk->launching_ticks <= 0) {
            dk->launching_active = FALSE;
            render_dock(dk);
        } else {
            dk->launching_ticks--;   /* nothing animated: drawn once when the launch began */
        }
    }

    /* 2. Check visibility mode, edge-raise, overlapping-window bg drift & tooltip */
    lock = LockIBase(0);
    scr = IntuitionBase->FirstScreen;
    if (scr && scr == dk->scr) {
        mx = scr->MouseX;
        my = scr->MouseY;
        on_edge = cursor_on_dock_edge(dk, scr, mx, my);
        if (ov_win) blocked_by_ui = TRUE;
        if (dk->popup.is_open || dk->sub_open || dk->fl_open || dk->drag_active || dk->move_pick_active) {
            blocked_by_ui = TRUE;
        }
        if (!blocked_by_ui && !prefs_win && !dk->tt_win) {
            need_raise = (dk->cfg->dock_visibility == MC_DOCK_VIS_ALWAYS_TOP) ||
                         (on_edge && (dk->cfg->dock_visibility == MC_DOCK_VIS_EDGE_RAISE ||
                                      dk->cfg->dock_visibility == MC_DOCK_VIS_AUTOHIDE));
        }
        if (mx >= dk->win->LeftEdge && mx < dk->win->LeftEdge + dk->win->Width &&
            my >= dk->win->TopEdge && my < dk->win->TopEdge + dk->win->Height) {
            inside_dock = TRUE;
        }
        if (dk->tt_win && dk->tt_is_preview &&
            mx >= dk->tt_win->LeftEdge && mx < dk->tt_win->LeftEdge + dk->tt_win->Width &&
            my >= dk->tt_win->TopEdge && my < dk->tt_win->TopEdge + dk->tt_win->Height) {
            inside_tt = TRUE;
        }
        if (dk->sub_open && dk->sub_win &&
            mx >= dk->sub_win->LeftEdge && mx < dk->sub_win->LeftEdge + dk->sub_win->Width &&
            my >= dk->sub_win->TopEdge && my < dk->sub_win->TopEdge + dk->sub_win->Height) {
            inside_sub = TRUE;
        }
        if (dk->popup.is_open && dk->popup.win &&
            mx >= dk->popup.win->LeftEdge && mx < dk->popup.win->LeftEdge + dk->popup.win->Width &&
            my >= dk->popup.win->TopEdge && my < dk->popup.win->TopEdge + dk->popup.win->Height) {
            inside_popup = TRUE;
        }
        if (track_bg) {
            cur_osig = compute_dock_overlap_unlocked(dk);
        }
    }
    UnlockIBase(lock);

    if (dk->cfg->dock_visibility == MC_DOCK_VIS_AUTOHIDE) {
        if (prefs_win || inside_dock || inside_tt || inside_sub || inside_popup || on_edge ||
            dk->popup.is_open || dk->sub_open || dk->fl_open || dk->drag_active || dk->move_pick_active ||
            dk->lmb_down || dk->launching_active) {
            dk->autohide_leave_ticks = 0;
        } else {
            dk->autohide_leave_ticks++;
            if (layers_free && dk->autohide_leave_ticks >= 5) {
                dk->autohide_leave_ticks = 0;
                dock_slide_away(dk);
                return;
            }
        }
    }

    if (track_bg && layers_free) {
        if (cur_osig != dk->last_overlap_sig) {
            dk->last_overlap_sig = cur_osig;
            dk->bg_recapture_ticks = 3;
        } else if (dk->bg_recapture_ticks > 0 &&
                   !ov_win && !dk->popup.is_open && !dk->sub_open &&
                   !dk->drag_active && !dk->move_pick_active && !dk->lmb_down &&
                   !(dk->tt_win && dk->tt_is_preview) &&
                   !win_mgr_is_covered(dk->win)) {
            dk->bg_recapture_ticks--;
            if (dk->bg_recapture_ticks == 0) {
                do_recapture = TRUE;
            }
        }
    }

    if (layers_free && do_recapture) {
        int n = morph_snapshot(dk, g_morph_old);
        if (!dock_morph(dk, g_morph_old, n, TRUE)) dock_reopen_fresh_bg(dk);
        return;
    }

    if (layers_free && !blocked_by_ui && !dk->lmb_down && !dk->win_drag && !dk->win_follow) {
        BOOL want_hide = dock_wants_auto_hide_labels(dk, dk->scr, dk->group_count);
        if (want_hide != dk->labels_auto_hidden) {
            int n = morph_snapshot(dk, g_morph_old);
            dk->labels_auto_hidden = want_hide;
            if (!dock_morph(dk, g_morph_old, n, TRUE)) dock_reopen_fresh_bg(dk);
            return;
        }
    }

    if (layers_free && need_raise && win_mgr_is_covered(dk->win)) {
        WindowToFront(dk->win);
    }

    /* Live drop-slot indicator when dragging an icon over the Dock from Workbench.
     * Note: AmigaOS Workbench holds LockLayers() for the entire icon drag, so when
     * layers are busy we draw/restore the narrow bar strip directly on the screen
     * bitmap (keeping dk->bf.bm clean) and repaint normally once the drag ends. */
    {
        int want_slot = -1;
        WORD want_pos = 0;
        /* Selecting icons with a frame leaves the layers free, and moving a window
         * locks them only for moments: neither can be dropped here. */
        if (layers_free) dk->drop_busy_ticks = 0;
        else if (dk->drop_busy_ticks < 2) dk->drop_busy_ticks++;
        if (dk->drop_busy_ticks >= 2 &&
            !blocked_by_ui && inside_dock && rmb_trap_lmb_from_outside() &&
            !dk->lmb_down && !dk->drag_active && !dk->move_pick_active &&
            !dk->win_drag && !dk->win_follow) {
            WORD lmx = (WORD)(mx - dk->win->LeftEdge);
            WORD lmy = (WORD)(my - dk->win->TopEdge);
            const DockHit *hb = find_dhit(dk, lmx, lmy);
            BOOL into_target = FALSE;
            if (hb && hb->kind == DHIT_WIN_ITEM &&
                hb->index >= 0 && hb->index < dk->group_count) {
                const McDockGroup *hg = &dk->groups[hb->index];
                if (hg->is_subdock) {
                    into_target = TRUE;
                } else if (hg->is_pinned && hg->pinned_idx >= 0 &&
                           hg->pinned_idx < dk->pinned_count &&
                           (dk->pinned[hg->pinned_idx].is_plugin
                            ? dplug_takes(dplug_get(&dk->plugs, dk->pinned[hg->pinned_idx].path))
                            : dk->pinned[hg->pinned_idx].x.drop_mode != MC_DROP_ADD)) {
                    into_target = TRUE;
                }
            }
            if (!into_target) {
                want_slot = calc_drop_slot(dk, lmx, lmy, &want_pos);
            }
        }
        if (want_slot != dk->drop_mark_idx || (want_slot >= 0 && want_pos != dk->drop_mark_pos) ||
            (layers_free && (dk->drop_mark_drawn || dk->drop_mark_dirty))) {
            dk->drop_mark_idx = want_slot;
            dk->drop_mark_pos = want_pos;
            if (layers_free) render_dock(dk);
        }
        if (!layers_free) {
            /* Again on every tick: whoever drags the icon puts back what was under
             * it, which wipes the marker or brings back pieces of the old one. */
            if (dk->drop_mark_drawn && (want_slot < 0 || want_pos != dk->drop_mark_drawn_pos)) {
                dk->drop_mark_old_pos = dk->drop_mark_drawn_pos;
                dk->drop_mark_old_ticks = 3;
            }
            if (dk->drop_mark_old_ticks > 0) {
                dk->drop_mark_old_ticks--;
                if (want_slot < 0 || want_pos != dk->drop_mark_old_pos) {
                    drop_marker_erase_direct(dk, dk->drop_mark_old_pos);
                }
            }
            if (want_slot >= 0) drop_marker_draw_direct(dk, want_pos);
        } else {
            dk->drop_mark_old_ticks = 0;
        }
    }

    if (!layers_free) return;

    if (blocked_by_ui) {
        close_tooltip(dk);
    } else if (inside_tt && dk->tt_win && dk->tt_is_preview) {
        int c, hc = -1;
        WORD tmx = (WORD)(mx - dk->tt_win->LeftEdge);
        WORD tmy = (WORD)(my - dk->tt_win->TopEdge);
        dk->tt_leave_ticks = 0;
        dk->tt_switch_ticks = 0;
        for (c = 0; c < dk->tt_card_count; c++) {
            if (tmx >= dk->tt_cards[c].x0 && tmx <= dk->tt_cards[c].x1 &&
                tmy >= dk->tt_cards[c].y0 && tmy <= dk->tt_cards[c].y1) {
                hc = c;
                break;
            }
        }
        if (hc != dk->tt_hover_card) {
            dk->tt_hover_card = hc;
            render_hover_preview(dk);
        }
    } else if ((dk->cfg->dock_tooltip || dk->cfg->dock_hover_preview != MC_HOVER_OFF) && inside_dock) {
        const DockHit *hb = find_dhit(dk, (WORD)(mx - dk->win->LeftEdge),
                                      (WORD)(my - dk->win->TopEdge));
        dk->tt_leave_ticks = 0;
        if (dk->tt_win && dk->tt_is_preview && dk->tt_hover_card != -1) {
            dk->tt_hover_card = -1;
            render_hover_preview(dk);
        }
        if (dk->tt_win && dk->tt_is_preview) {
            /* On the way to the preview the cursor may cross neighbouring
             * icons, so react only once it rests somewhere else. */
            int target = (hb && hb->kind == DHIT_WIN_ITEM) ? hb->index : -1;
            if (target == dk->tt_dock_idx) {
                dk->tt_switch_ticks = 0;
            } else {
                if (target != dk->tt_switch_idx) {
                    dk->tt_switch_idx = target;
                    dk->tt_switch_ticks = 0;
                }
                if (++dk->tt_switch_ticks >= (target >= 0 ? MC_TT_SWITCH_TICKS : MC_TT_CLOSE_TICKS)) {
                    dk->tt_switch_ticks = 0;
                    if (target >= 0) open_tooltip_for_hit(dk, hb);
                    else close_tooltip(dk);
                }
            }
        } else if (hb && hb->kind == DHIT_WIN_ITEM) {
            open_tooltip_for_hit(dk, hb);
        } else {
            close_tooltip(dk);
        }
    } else if (dk->tt_win && dk->tt_is_preview) {
        dk->tt_switch_ticks = 0;
        dk->tt_leave_ticks++;
        if (dk->tt_leave_ticks >= MC_TT_CLOSE_TICKS) {
            close_tooltip(dk);
        }
    } else {
        close_tooltip(dk);
    }
}

static ULONG read_screen_rgb(struct Screen *scr, UBYTE *rgb, LONG x, LONG y, LONG w, LONG h) {
    struct RastPort rp;
    if (!scr || w <= 0 || h <= 0 || x < 0 || y < 0 || x + w > scr->Width || y + h > scr->Height) return FALSE;
    if (!gfx_is_rtg_truecolor(scr->RastPort.BitMap)) return FALSE;
    InitRastPort(&rp);
    rp.BitMap = scr->RastPort.BitMap;
    gfx_read_rgb(rgb, (UWORD)(w * 3), &rp, (UWORD)x, (UWORD)y, (UWORD)w, (UWORD)h);
    return TRUE;
}

static void write_window_rgb(struct RastPort *rp, const UBYTE *rgb, LONG x, LONG y, LONG w, LONG h) {
    gfx_write_rgb((APTR)rgb, (UWORD)(w * 3), rp, (UWORD)x, (UWORD)y, (UWORD)w, (UWORD)h);
}

/* Only the icon, over what was kept from behind it. FALSE: the whole Dock is needed. */
static BOOL draw_live_icon(McDock *dk, McDockPlug *p) {
    ULONG bytes = (ULONG)p->live_sz * p->live_sz * 3UL;
    UWORD sz = p->live_sz;
    const UBYTE *rgba;
    UBYTE *out;

    if (p->live_flat) {              /* an opaque icon needs nothing from behind it */
        McCachedIcon ic;
        struct BitMap *bm;
        dplug_icon(p, p->size, TRUE, dk->scr, dk->pen_bg, &ic);
        bm = (p->live_sz == p->size) ? ic.bm_large : ic.bm_small;
        if (!bm) return FALSE;
        if (dk->bf.ready && dk->bf.bm) {
            BltBitMapRastPort(bm, 0, 0, &dk->bf.rp, p->live_x, p->live_y, sz, sz, 0xC0);
        }
        BltBitMapRastPort(bm, 0, 0, dk->win->RPort, p->live_x, p->live_y, sz, sz, 0xC0);
        return TRUE;
    }
    if (!p->live_ok || !p->under || bytes > p->under_cap) return FALSE;
    rgba = dplug_redraw(p);
    if (!rgba) return FALSE;
    out = p->under + p->under_cap;
    memcpy(out, p->under, bytes);
    blend_rgba_onto_work(out, (WORD)sz, (WORD)sz, 0, 0, rgba, sz, sz);
    if (dk->bf.ready && dk->bf.bm) {
        gfx_write_rgb(out, (UWORD)(sz * 3), &dk->bf.rp, (UWORD)p->live_x, (UWORD)p->live_y, sz, sz);
        WaitBlit();
        BltBitMapRastPort(dk->bf.bm, p->live_x, p->live_y, dk->win->RPort, p->live_x, p->live_y, sz, sz, 0xC0);
    } else {
        gfx_write_rgb(out, (UWORD)(sz * 3), dk->win->RPort, (UWORD)p->live_x, (UWORD)p->live_y, sz, sz);
    }
    return TRUE;
}

/* Drawers and files a plugin wants to be opened. */
static void plug_opens(McDockPlug *p) {
    char path[200];
    int i;
    for (i = 0; i < 8 && dplug_open(p, path, sizeof(path)); i++) item_run(path);
}

BOOL dock_pointer_near(const McDock *dk) {
    BOOL near = FALSE;
    ULONG lock;

    if (!dk->is_open || !dk->win || !dk->scr) return FALSE;
    lock = LockIBase(0);
    if (IntuitionBase->FirstScreen == dk->scr) {
        LONG dx = dk->scr->MouseX - dk->win->LeftEdge, dy = dk->scr->MouseY - dk->win->TopEdge;
        near = (BOOL)(dx >= -NEAR_PX && dx < dk->win->Width + NEAR_PX &&
                      dy >= -NEAR_PX && dy < dk->win->Height + NEAR_PX);
    }
    UnlockIBase(lock);
    return near;
}

BOOL dock_calm(const McDock *dk) {
    return (BOOL)(!dk->popup.is_open && !dk->sub_open && !dk->fl_open && !dk->tt_win && !dk->lmb_down &&
                  !dk->drag_active && !dk->move_pick_active && !dk->win_drag && !dk->win_follow &&
                  !dk->knob_down && !dk->launching_active && dk->bg_recapture_ticks == 0 &&
                  dk->autohide_leave_ticks == 0 && dk->drop_mark_idx < 0 && !dk->drop_mark_drawn &&
                  !dk->drop_mark_dirty);
}

ULONG dock_live_next_ms(const McDock *dk) {
    return dplug_next_ms(&dk->plugs);
}

BOOL dock_wants_live(const McDock *dk) {
    return dplug_awake(&dk->plugs);
}

/* The words of a plugin may change while they are being read: a countdown. */
static void refresh_tip(McDock *dk, ULONG ms) {
    static ULONG since;
    char text[64];
    const McDockGroup *g;
    McDockPlug *pl;
    int i;

    since += ms;
    if (since < 500) return;
    since = 0;
    if (!dk->tt_win || dk->tt_is_preview || dk->tt_dock_idx < 0 || dk->tt_dock_idx >= dk->group_count) return;
    g = &dk->groups[dk->tt_dock_idx];
    if (!g->is_pinned || g->count || !dk->pinned[g->pinned_idx].is_plugin || dk->pinned[g->pinned_idx].x.label[0]) return;
    pl = dplug_get(&dk->plugs, dk->pinned[g->pinned_idx].path);
    if (!pl) return;
    text[0] = '\0';
    dplug_text(pl, text, sizeof(text));
    if (!text[0] || rt_strcmp(text, g_tip) == 0) return;
    for (i = 0; i < dk->num_dhits; i++) {
        if (dk->dhits[i].kind != DHIT_WIN_ITEM || dk->dhits[i].index != dk->tt_dock_idx) continue;
        dk->tt_dock_idx = -1;                    /* anew */
        open_tooltip_for_hit(dk, &dk->dhits[i]);
        break;
    }
}

/* The plugins with moving pictures. ms: since the last call. The caller has seen that
 * the layers are free. */
void dock_live(McDock *dk, ULONG ms) {
    struct McDockFrame f;
    BOOL shown = (BOOL)(dk->is_open && dk->win && dk->scr && !dk->folded);
    BOOL whole = FALSE;
    int i;

    if (!dplug_awake(&dk->plugs)) return;
    memset(&f, 0, sizeof(f));
    f.read_rgb = read_screen_rgb;
    f.write_rgb = write_window_rgb;
    if (shown) {
        ULONG lock = LockIBase(0);
        f.screen = dk->scr;
        f.in_front = (BOOL)(IntuitionBase->FirstScreen == dk->scr);
        f.mouse_x = dk->scr->MouseX;
        f.mouse_y = dk->scr->MouseY;
        UnlockIBase(lock);
    }
    dplug_live(&dk->plugs, ms, &f, shown ? dk->win->LeftEdge : 0, shown ? dk->win->TopEdge : 0);
    for (i = 0; i < dk->plugs.count; i++) plug_opens(&dk->plugs.slot[i]);
    if (shown) refresh_tip(dk, ms);
    if (dk->live_ms < 1000) dk->live_ms = (UWORD)(dk->live_ms + ms);
    /* the picture waits while the Dock is being changed */
    if (!shown || dk->win_drag || dk->win_follow || dk->drag_active || dk->move_pick_active ||
        dk->knob_down || dk->launching_active || dk->drop_mark_idx >= 0 || dk->drop_mark_drawn) return;
    for (i = 0; i < dk->plugs.count; i++) {
        McDockPlug *p = &dk->plugs.slot[i];
        if (!p->dirty || !p->live_sz) continue;
        if (draw_live_icon(dk, p)) p->dirty = FALSE;
        else whole = TRUE;
    }
    /* no memory for it: the whole Dock, so not too often */
    if (whole && dk->live_ms >= 400) {
        dk->live_ms = 0;
        render_dock(dk);
        for (i = 0; i < dk->plugs.count; i++) dk->plugs.slot[i].dirty = FALSE;
    }
}

BOOL dock_wants_fast_poll(const McDock *dk) {
    return dk->is_open && dk->win && !dk->tt_win &&
           (dk->cfg->dock_tooltip || dk->cfg->dock_hover_preview != MC_HOVER_OFF) &&
           !dk->popup.is_open && !dk->sub_open && !dk->fl_open &&
           !dk->drag_active && !dk->move_pick_active && !dk->lmb_down &&
           !dk->launching_active;
}

void dock_fast_hover(McDock *dk) {
    struct Screen *scr;
    ULONG lock;
    WORD mx = 0, my = 0;
    BOOL inside = FALSE;
    const DockHit *hb;

    if (!dock_wants_fast_poll(dk)) { dk->fh_idx = -1; return; }
    lock = LockIBase(0);
    scr = IntuitionBase->FirstScreen;
    if (scr && scr == dk->scr) {
        mx = scr->MouseX;
        my = scr->MouseY;
        inside = (mx >= dk->win->LeftEdge && mx < dk->win->LeftEdge + dk->win->Width &&
                  my >= dk->win->TopEdge && my < dk->win->TopEdge + dk->win->Height);
    }
    UnlockIBase(lock);
    if (!inside) { dk->fh_idx = -1; return; }

    hb = find_dhit(dk, (WORD)(mx - dk->win->LeftEdge), (WORD)(my - dk->win->TopEdge));
    if (!hb || hb->kind != DHIT_WIN_ITEM) { dk->fh_idx = -1; return; }
    if (dk->fh_idx != hb->index) {
        dk->fh_idx = hb->index;      /* rest on the icon for one more poll first */
        return;
    }
    open_tooltip_for_hit(dk, hb);
}

static void collect_group_windows(McDock *dk, const McDockGroup *g, struct Window **out_wins) {
    int i;
    for (i = 0; i < g->count; i++) {
        out_wins[i] = dk->wins.items[g->win_indices[i]].win;
    }
}

static int calc_drop_slot(const McDock *dk, WORD mx, WORD my, WORD *out_pos) {
    BOOL row = (BOOL)(dk->cfg->dock_pos == MC_DOCK_BOTTOM);
    WORD cur = row ? mx : my;
    int i;
    int best = -1;
    WORD best_pos = 0;
    WORD prev_end = -1;
    BOOL have_any = FALSE;
    WORD W, H;

    if (!dk || !dk->win) return 0;
    W = dk->win->Width;
    H = dk->win->Height;

    for (i = 0; i < dk->num_dhits; i++) {
        const DockHit *h = &dk->dhits[i];
        const McDockGroup *g;
        WORD s0, s1, center;
        if (h->kind != DHIT_WIN_ITEM || h->index < 0 || h->index >= dk->group_count) continue;
        g = &dk->groups[h->index];
        if (!g->is_pinned || g->pinned_idx < 0) continue;
        s0 = row ? h->x0 : h->y0;
        s1 = row ? h->x1 : h->y1;
        center = (WORD)((s0 + s1) / 2);
        if (!have_any) have_any = TRUE;
        if (cur < center) {
            best = g->pinned_idx;
            best_pos = (prev_end >= 0) ? (WORD)((prev_end + s0) / 2) : (WORD)(s0 - 2);
            break;
        }
        best = g->pinned_idx + 1;
        best_pos = (WORD)(s1 + 2);
        prev_end = s1;
    }

    if (have_any && best >= 0 && prev_end >= 0) {
        for (i = 0; i < dk->num_dhits; i++) {
            const DockHit *h = &dk->dhits[i];
            const McDockGroup *g;
            WORD s0;
            if (h->kind != DHIT_WIN_ITEM || h->index < 0 || h->index >= dk->group_count) continue;
            g = &dk->groups[h->index];
            if (!g->is_pinned || g->pinned_idx < 0) continue;
            s0 = row ? h->x0 : h->y0;
            if (s0 > prev_end) {
                if (g->pinned_idx == best) {
                    best_pos = (WORD)((prev_end + s0) / 2);
                }
                break;
            }
        }
    }

    if (!have_any) {
        best = dk->pinned_count;
        best_pos = row ? (WORD)(W / 2) : (WORD)(H / 2);
    }
    if (best < 0) best = dk->pinned_count;
    if (best > dk->pinned_count) best = dk->pinned_count;
    if (best_pos < DROP_MARK_HALF + 1) best_pos = DROP_MARK_HALF + 1;
    if (row && best_pos > W - DROP_MARK_HALF - 2) best_pos = (WORD)(W - DROP_MARK_HALF - 2);
    if (!row && best_pos > H - DROP_MARK_HALF - 2) best_pos = (WORD)(H - DROP_MARK_HALF - 2);
    if (out_pos) *out_pos = best_pos;
    return best;
}

static BOOL pinned_insert_at(McDock *dk, const char *raw_path, int at) {
    int before = dk->pinned_count;
    pinned_add_internal(dk, raw_path);
    if (dk->pinned_count == before + 1) {
        int new_idx = dk->pinned_count - 1;
        if (at >= 0 && at < new_idx) {
            McPinnedApp tmp = dk->pinned[new_idx];
            int k;
            for (k = new_idx; k > at; k--) {
                dk->pinned[k] = dk->pinned[k - 1];
            }
            dk->pinned[at] = tmp;
        }
        return TRUE;
    }
    return FALSE;
}

/* The trashcan under the mouse that would take the dragged icon out of the Dock. Its
 * edges are left out: there the icon goes past it. Groups and Ops have their menus. */
static int trash_at(McDock *dk, int pidx, WORD mx, WORD my) {
    const DockHit *hb = find_dhit(dk, mx, my);
    const McDockGroup *g;
    WORD a0, a1, at, edge;

    if (pidx < 0 || pidx >= dk->pinned_count || dk->pinned[pidx].is_mc_icon || dk->pinned[pidx].is_subdock) return -1;
    if (!hb || hb->kind != DHIT_WIN_ITEM || hb->index < 0 || hb->index >= dk->group_count) return -1;
    g = &dk->groups[hb->index];
    if (!g->is_pinned || g->pinned_idx == pidx || !dk->pinned[g->pinned_idx].is_plugin) return -1;
    a0 = (dk->cfg->dock_pos == MC_DOCK_BOTTOM) ? hb->x0 : hb->y0;
    a1 = (dk->cfg->dock_pos == MC_DOCK_BOTTOM) ? hb->x1 : hb->y1;
    at = (dk->cfg->dock_pos == MC_DOCK_BOTTOM) ? mx : my;
    edge = (WORD)((a1 - a0) / 7);
    if (at < a0 + edge || at > a1 - edge) return -1;
    return dplug_is_trash(dplug_get(&dk->plugs, dk->pinned[g->pinned_idx].path)) ? g->pinned_idx : -1;
}

static void handle_drag_motion(McDock *dk, int tracked_pidx, WORD mx, WORD my) {
    const DockHit *hb = find_dhit(dk, mx, my);
    int trash = dk->drag_active ? trash_at(dk, tracked_pidx, mx, my) : -1;
    if (trash != dk->trash_pidx) {
        dk->trash_pidx = trash;
        render_dock(dk);
    }
    if (trash >= 0) return;
    if (hb && hb->kind == DHIT_WIN_ITEM && hb->index >= 0 && hb->index < dk->group_count) {
        McDockGroup *tg = &dk->groups[hb->index];
        if (tg->is_pinned && tg->pinned_idx != tracked_pidx) {
            WORD center = (dk->cfg->dock_pos == MC_DOCK_BOTTOM)
                          ? (WORD)((hb->x0 + hb->x1) / 2)
                          : (WORD)((hb->y0 + hb->y1) / 2);
            WORD cur = (dk->cfg->dock_pos == MC_DOCK_BOTTOM) ? mx : my;
            int step = (tg->pinned_idx > tracked_pidx) ? 1 : -1;
            WORD near = dk->pinned[tracked_pidx].is_separator ? 0 : 8;
            if (dk->drag_active && !dk->pinned[tracked_pidx].is_mc_icon && !dk->pinned[tracked_pidx].is_subdock &&
                dk->pinned[tg->pinned_idx].is_plugin &&
                dplug_is_trash(dplug_get(&dk->plugs, dk->pinned[tg->pinned_idx].path))) {
                near = (WORD)(-((dk->cfg->dock_pos == MC_DOCK_BOTTOM ? hb->x1 - hb->x0 : hb->y1 - hb->y0) / 3));
            }
            if ((step > 0 && cur >= center - near) || (step < 0 && cur <= center + near)) {
                pinned_swap(dk, tracked_pidx, tg->pinned_idx);
                rebuild_dock_groups(dk);
                render_dock(dk);
            }
        }
    }
}

/* ---- A pinned folder shown as a list of its contents ---- */

static BOOL path_is_dir(const char *path) {
    struct Process *me = (struct Process *)FindTask(NULL);
    APTR old_wp = NULL;
    BPTR lock;
    BOOL is_dir = FALSE;

    if (!path || !path[0]) return FALSE;
    if (me) { old_wp = me->pr_WindowPtr; me->pr_WindowPtr = (APTR)-1L; }
    lock = Lock((CONST_STRPTR)path, ACCESS_READ);
    if (lock) {
        struct FileInfoBlock *fib = (struct FileInfoBlock *)AllocDosObject(DOS_FIB, NULL);
        if (fib) {
            if (Examine(lock, fib)) is_dir = (fib->fib_DirEntryType > 0);
            FreeDosObject(DOS_FIB, fib);
        }
        UnLock(lock);
    }
    if (me) me->pr_WindowPtr = old_wp;
    return is_dir;
}

static void fl_close(McDock *dk) {
    if (dk->fl_win) {
        rt_close_window(dk->fl_win);
        dk->fl_win = NULL;
    }
    dk->fl_open = FALSE;
    dk->fl_hover = -1;
}

/* Drawers first, then by name. */
static BOOL fl_before(BOOL a_dir, const char *a, BOOL b_dir, const char *b) {
    if (a_dir != b_dir) return a_dir;
    return rt_stricmp(a, b) < 0;
}

#define MC_FL_SCAN_LIMIT 4000   /* entries looked at in a huge folder */

/* Keeps only the MC_FL_SCAN first entries in display order while reading, so a folder
 * with thousands of files costs one pass and a small, sorted array. */
static void fl_scan(McDock *dk, const char *dir) {
    struct Process *me = (struct Process *)FindTask(NULL);
    APTR old_wp = NULL;
    BPTR lock;

    dk->fl_count = 0;
    dk->fl_total = 0;
    if (me) { old_wp = me->pr_WindowPtr; me->pr_WindowPtr = (APTR)-1L; }
    lock = Lock((CONST_STRPTR)dir, ACCESS_READ);
    if (lock) {
        struct FileInfoBlock *fib = (struct FileInfoBlock *)AllocDosObject(DOS_FIB, NULL);
        if (fib && Examine(lock, fib)) {
            while (dk->fl_total < MC_FL_SCAN_LIMIT && ExNext(lock, fib)) {
                const char *fn = (const char *)fib->fib_FileName;
                ULONG len = rt_strlen(fn);
                BOOL isd;
                int pos, k;
                if (len == 0) continue;
                if (len > 5 && rt_stricmp(fn + len - 5, ".info") == 0) continue;
                dk->fl_total++;
                isd = (fib->fib_DirEntryType > 0);
                /* insertion point in the sorted array */
                pos = dk->fl_count;
                while (pos > 0 && fl_before(isd, fn, dk->fl_entries[pos - 1].is_dir,
                                            dk->fl_entries[pos - 1].name)) pos--;
                if (pos >= MC_FL_SCAN) continue;      /* sorts after everything kept */
                if (dk->fl_count < MC_FL_SCAN) dk->fl_count++;
                for (k = dk->fl_count - 1; k > pos; k--) {
                    rt_strncpy(dk->fl_entries[k].name, dk->fl_entries[k - 1].name,
                               sizeof(dk->fl_entries[0].name));
                    dk->fl_entries[k].is_dir = dk->fl_entries[k - 1].is_dir;
                }
                rt_strncpy(dk->fl_entries[pos].name, fn, sizeof(dk->fl_entries[0].name));
                dk->fl_entries[pos].is_dir = isd;
            }
        }
        if (fib) FreeDosObject(DOS_FIB, fib);
        UnLock(lock);
    }
    if (me) me->pr_WindowPtr = old_wp;
}

static void fl_entry_path(const McDock *dk, int idx, char *out, ULONG max_len) {
    rt_strncpy(out, dk->fl_dir, max_len);
    AddPart((STRPTR)out, (CONST_STRPTR)dk->fl_entries[idx].name, (ULONG)max_len);
}

/* Row 0 is the folder itself, then the entries, then "more" when some are cut off. */
static int fl_row_count(const McDock *dk) {
    return 1 + dk->fl_vis + (dk->fl_more ? 1 : 0);
}

static WORD fl_row_y(const McDock *dk, int row) {
    return (WORD)(3 + row * dk->fl_row_h + (row > 0 ? 2 : 0));
}

static int fl_hit_row(const McDock *dk, WORD mx, WORD my) {
    int r, n;
    if (!dk->fl_win || mx < 3 || mx >= dk->fl_win->Width - 3) return -1;
    n = fl_row_count(dk);
    for (r = 0; r < n; r++) {
        WORD y0 = fl_row_y(dk, r);
        if (my >= y0 && my < y0 + dk->fl_row_h) return r;
    }
    return -1;
}

static void fl_draw_row(McDock *dk, int row) {
    struct RastPort *rp = dk->fl_win->RPort;
    WORD W = dk->fl_win->Width;
    WORD y0 = fl_row_y(dk, row);
    WORD y1 = (WORD)(y0 + dk->fl_row_h - 1);
    BOOL hi = (row == dk->fl_hover);
    BOOL is_hdr = (row == 0);
    BOOL is_more = (dk->fl_more && row == dk->fl_vis + 1);
    const char *label;
    char path[160];
    McCachedIcon ic;
    WORD ix = 6;
    WORD iy = (WORD)(y0 + (dk->fl_row_h - MC_ICON_SMALL_SZ) / 2);

    d_fill_rect(rp, 3, y0, (WORD)(W - 4), y1, hi ? dk->pen_pv_hi : dk->pen_pv_bg);

    if (is_hdr) {
        label = dock_basename(dk->fl_dir);
        if (!label[0]) label = dk->fl_dir;
        rt_strncpy(path, dk->fl_dir, sizeof(path));
    } else if (is_more) {
        label = mc_str(MC_MSG_FL_MORE);
        path[0] = '\0';
    } else {
        label = dk->fl_entries[row - 1].name;
        fl_entry_path(dk, row - 1, path, sizeof(path));
    }

    if (path[0]) {
        icon_cache_get_by_path(path, dk->scr, dk->dri, dk->pen_pv_bg, &ic);
        if (ic.bm_small) blit_icon_bitmap(dk, rp, &ic, TRUE, ix, iy, MC_ICON_SMALL_SZ);
        else draw_fallback_win_icon(dk, rp, ix, iy, MC_ICON_SMALL_SZ);
    }
    d_text_clipped(rp, (WORD)(ix + MC_ICON_SMALL_SZ + 6),
                   (WORD)(y0 + (dk->fl_row_h - rp->TxHeight) / 2 + rp->TxBaseline),
                   label, (WORD)(W - ix - MC_ICON_SMALL_SZ - 16),
                   hi ? dk->pen_pv_hitext : dk->pen_pv_text);
}

static void fl_render(McDock *dk) {
    struct RastPort *rp;
    WORD W, H;
    int r, n;

    if (!dk->fl_win) return;
    rp = dk->fl_win->RPort;
    W = dk->fl_win->Width;
    H = dk->fl_win->Height;
    d_fill_rect(rp, 0, 0, (WORD)(W - 1), (WORD)(H - 1), dk->pen_pv_bg);
    d_bevel(rp, 0, 0, (WORD)(W - 1), (WORD)(H - 1), dk->pen_shine, dk->pen_shadow, FALSE);
    n = fl_row_count(dk);
    for (r = 0; r < n; r++) fl_draw_row(dk, r);
    {
        WORD ly = (WORD)(fl_row_y(dk, 1) - 1);
        SetAPen(rp, dk->pen_shadow);
        Move(rp, 4, ly);
        Draw(rp, (WORD)(W - 5), ly);
    }
    if (dk->fl_vis == 0) {
        d_text_clipped(rp, 10, (WORD)(fl_row_y(dk, 1) + 2 + rp->TxBaseline),
                       mc_str(MC_MSG_FL_EMPTY), (WORD)(W - 20), dk->pen_pv_text);
    }
}

static void open_folder_list(McDock *dk, int pin_idx, WORD win_mx, WORD win_my) {
    struct TagItem tags[12];
    struct TextFont *font;
    struct RastPort meas;
    WORD w = 150, h, x, y, text_h, nrows;
    int i;

    if (!dk->scr || !dk->win || pin_idx < 0 || pin_idx >= dk->pinned_count) return;
    if (dk->fl_suppress_pin == pin_idx) {   /* this click just closed the list */
        dk->fl_suppress_pin = -1;
        return;
    }
    if (dk->fl_open) fl_close(dk);
    close_tooltip(dk);

    rt_strncpy(dk->fl_dir, dk->pinned[pin_idx].path, sizeof(dk->fl_dir));
    dk->fl_pin = pin_idx;
    fl_scan(dk, dk->fl_dir);
    dk->fl_vis = (dk->fl_count > MC_FL_VISIBLE) ? MC_FL_VISIBLE : dk->fl_count;
    dk->fl_more = (dk->fl_total > dk->fl_vis);
    dk->fl_hover = -1;

    font = (dk->dri && dk->dri->dri_Font) ? dk->dri->dri_Font : dk->scr->RastPort.Font;
    InitRastPort(&meas);
    if (font) SetFont(&meas, font);
    text_h = (WORD)(font ? font->tf_YSize : 8);
    dk->fl_row_h = (WORD)(text_h + 6);
    if (dk->fl_row_h < MC_ICON_SMALL_SZ + 4) dk->fl_row_h = (WORD)(MC_ICON_SMALL_SZ + 4);

    {
        const char *hn = dock_basename(dk->fl_dir);
        WORD need = (WORD)(TextLength(&meas, (CONST_STRPTR)(hn[0] ? hn : dk->fl_dir),
                                      rt_strlen(hn[0] ? hn : dk->fl_dir)) + MC_ICON_SMALL_SZ + 26);
        if (need > w) w = need;
        for (i = 0; i < dk->fl_vis; i++) {
            need = (WORD)(TextLength(&meas, (CONST_STRPTR)dk->fl_entries[i].name,
                                     rt_strlen(dk->fl_entries[i].name)) + MC_ICON_SMALL_SZ + 26);
            if (need > w) w = need;
        }
        if (dk->fl_more) {
            need = (WORD)(TextLength(&meas, (CONST_STRPTR)mc_str(MC_MSG_FL_MORE),
                                     rt_strlen(mc_str(MC_MSG_FL_MORE))) + MC_ICON_SMALL_SZ + 26);
            if (need > w) w = need;
        }
    }
    if (w > dk->scr->Width / 3) w = (WORD)(dk->scr->Width / 3);
    nrows = (WORD)fl_row_count(dk);
    if (dk->fl_vis == 0) nrows++;           /* room for "(empty)" */
    h = (WORD)(6 + nrows * dk->fl_row_h + 2);

    if (dk->cfg->dock_pos == MC_DOCK_BOTTOM) {
        x = (WORD)(dk->win->LeftEdge + win_mx - w / 2);
        y = above_or_below(dk, h, 4);
    } else if (dk->cfg->dock_pos == MC_DOCK_LEFT) {
        x = (WORD)(dk->win->LeftEdge + dk->win->Width + 4);
        y = (WORD)(dk->win->TopEdge + win_my - h / 2);
    } else {
        x = (WORD)(dk->win->LeftEdge - w - 4);
        y = (WORD)(dk->win->TopEdge + win_my - h / 2);
    }
    if (x < 4) x = 4;
    if (x + w > dk->scr->Width - 4) x = (WORD)(dk->scr->Width - w - 4);
    if (y < dk->scr->BarHeight + 2) y = (WORD)(dk->scr->BarHeight + 2);
    if (y + h > dk->scr->Height - 4) y = (WORD)(dk->scr->Height - h - 4);

    tags[0].ti_Tag  = WA_CustomScreen;  tags[0].ti_Data  = (ULONG)dk->scr;
    tags[1].ti_Tag  = WA_Left;          tags[1].ti_Data  = (ULONG)x;
    tags[2].ti_Tag  = WA_Top;           tags[2].ti_Data  = (ULONG)y;
    tags[3].ti_Tag  = WA_Width;         tags[3].ti_Data  = (ULONG)w;
    tags[4].ti_Tag  = WA_Height;        tags[4].ti_Data  = (ULONG)h;
    tags[5].ti_Tag  = WA_Borderless;    tags[5].ti_Data  = TRUE;
    tags[6].ti_Tag  = WA_Activate;      tags[6].ti_Data  = TRUE;
    tags[7].ti_Tag  = WA_RMBTrap;       tags[7].ti_Data  = TRUE;
    tags[8].ti_Tag  = WA_ReportMouse;   tags[8].ti_Data  = TRUE;
    tags[9].ti_Tag  = WA_SimpleRefresh; tags[9].ti_Data  = TRUE;
    tags[10].ti_Tag = WA_IDCMP;
    tags[10].ti_Data = IDCMP_MOUSEBUTTONS | IDCMP_MOUSEMOVE | IDCMP_INACTIVEWINDOW |
                       IDCMP_RAWKEY | IDCMP_REFRESHWINDOW;
    tags[11].ti_Tag = TAG_DONE;         tags[11].ti_Data = 0;
    dk->fl_win = rt_open_window(tags);
    if (!dk->fl_win) return;
    if (font) SetFont(dk->fl_win->RPort, font);
    dk->fl_open = TRUE;
    fl_render(dk);
}

void dock_handle_folder_events(McDock *dk) {
    struct IntuiMessage *im;

    while (dk->fl_open && dk->fl_win && (im = (struct IntuiMessage *)GetMsg(dk->fl_win->UserPort)) != NULL) {
        ULONG cls = im->Class;
        UWORD code = im->Code;
        WORD mx = im->MouseX;
        WORD my = im->MouseY;
        ReplyMsg((struct Message *)im);

        if (cls == IDCMP_REFRESHWINDOW) {
            BeginRefresh(dk->fl_win);
            fl_render(dk);
            EndRefresh(dk->fl_win, TRUE);
        } else if (cls == IDCMP_INACTIVEWINDOW) {
            /* The Dock or a tooltip taking over activation must not close the list;
             * a click in any other window does. */
            struct Window *aw;
            ULONG lock = LockIBase(0);
            aw = IntuitionBase->ActiveWindow;
            UnlockIBase(lock);
            if (aw == dk->win || aw == dk->tt_win) {
                ActivateWindow(dk->fl_win);
            } else {
                fl_close(dk);
                return;
            }
        } else if (cls == IDCMP_RAWKEY) {
            if (code == 0x45) { fl_close(dk); return; }
        } else if (cls == IDCMP_MOUSEMOVE) {
            int row = fl_hit_row(dk, mx, my);
            if (row != dk->fl_hover) {
                int old = dk->fl_hover;
                dk->fl_hover = row;
                if (old >= 0) fl_draw_row(dk, old);
                if (row >= 0) fl_draw_row(dk, row);
            }
        } else if (cls == IDCMP_MOUSEBUTTONS) {
            if (code == SELECTDOWN) {
                int row = fl_hit_row(dk, mx, my);
                char path[160];
                path[0] = '\0';
                if (row == 0 || (dk->fl_more && row == dk->fl_vis + 1)) {
                    rt_strncpy(path, dk->fl_dir, sizeof(path));
                } else if (row >= 1 && row <= dk->fl_vis) {
                    fl_entry_path(dk, row - 1, path, sizeof(path));
                }
                fl_close(dk);
                if (path[0]) item_launch(path);
                return;
            } else if (code == MENUDOWN) {
                fl_close(dk);
                return;
            }
        }
    }
}

static void dock_menu_at(McDock *dk, WORD mx, WORD my);

static void trigger_dock_item(McDock *dk, int dock_idx, WORD win_mx, WORD win_my, McDockActions *act) {
    const McDockGroup *g;
    if (dock_idx < 0 || dock_idx >= dk->group_count) return;
    g = &dk->groups[dock_idx];
    if (g->is_separator) return;

    if (g->is_mc_icon) {
        if (act) act->toggle_mc = TRUE;
        return;
    }
    if (g->is_subdock) {
        open_subdock_at(dk, g->subdock_id,
                        (WORD)(dk->win->LeftEdge + win_mx),
                        (WORD)(dk->win->TopEdge + win_my));
        return;
    }
    if (g->is_pinned && dk->pinned[g->pinned_idx].is_plugin) {
        const McPinnedApp *p = &dk->pinned[g->pinned_idx];
        McDockPlug *pl = dplug_get(&dk->plugs, p->path);
        ULONG r = pl ? dplug_click(pl) : MCDOCK_CLICK_NONE;
        if (r == MCDOCK_CLICK_OPS) {
            if (act) act->toggle_mc = TRUE;
            return;
        }
        if (r == MCDOCK_CLICK_REDRAW) render_dock(dk);
        if (r == MCDOCK_CLICK_MENU) {
            dock_menu_at(dk, win_mx, win_my);
            return;
        }
        if (pl) plug_opens(pl);
        if (r != MCDOCK_CLICK_OPEN || !plugin_open(p)[0]) return;
        if (g->count == 0) {
            dk->launching_active = TRUE;
            dk->launching_pinned_idx = g->pinned_idx;
            dk->launching_ticks = 25;
            dk->launch_phase = 0;
            render_dock(dk);
            item_launch(plugin_open(p));
            return;
        }
    }
    if (g->is_pinned && dk->pinned[g->pinned_idx].folder_list) {
        open_folder_list(dk, g->pinned_idx, win_mx, win_my);
        return;
    }
    if (g->count == 0 && g->is_pinned) {
        const char *port = app_ctl_hidden_port(g->pin_path);
        if (port) {
            app_ctl_command(port, "show");
            return;
        }
    }
    if (g->count > 0) {
        struct Window *gwins[MC_MAX_WINDOWS];
        collect_group_windows(dk, g, gwins);
        win_mgr_bring_group_to_front(gwins, g->count);
        dock_refresh_if_changed(dk, TRUE);
    } else if (g->cx_running && g->cx_show_hide && g->cx_name[0] && CxBase) {
        mc_BrokerCommand((CONST_STRPTR)g->cx_name, CXCMD_APPEAR);
    } else if (g->is_pinned) {
        dk->launching_active = TRUE;
        dk->launching_pinned_idx = g->pinned_idx;
        dk->launching_ticks = 25;
        dk->launch_phase = 0;
        render_dock(dk);
        item_launch(dk->pinned[g->pinned_idx].path);
    }
}

/* A commodity only hides when its window is closed; it quits when told to.
 * Our own preferences window must not take Amigravity down with it. */
static BOOL group_quits_as_commodity(const McDockGroup *g) {
    return CxBase && g->is_commodity && g->cx_name[0] &&
           rt_strnicmp(g->cx_name, "Amigravity", 10) != 0;
}

/* The pinned program or file under (mx, my), or NULL: those have settings. */
static McPinnedApp *item_at(McDock *dk, WORD mx, WORD my) {
    const DockHit *hb = find_dhit(dk, mx, my);
    const McDockGroup *g;

    if (!hb || hb->kind != DHIT_WIN_ITEM || hb->index < 0 || hb->index >= dk->group_count) return NULL;
    g = &dk->groups[hb->index];
    if (!g->is_pinned || g->is_mc_icon || g->is_subdock || g->is_separator) return NULL;
    return &dk->pinned[g->pinned_idx];
}

static void dock_middle_at(McDock *dk, WORD mx, WORD my) {
    McPinnedApp *p = item_at(dk, mx, my);
    if (!p || !p->x.middle[0]) return;
    close_tooltip(dk);
    item_run(p->x.middle);
}

/* Opens the context menu for the point (mx, my) inside the Dock window. */
static void dock_menu_at(McDock *dk, WORD mx, WORD my) {
    static struct McDockMenu plug_menu;
    const DockHit *hb;
    McPopupContext ctx;
    ULONG t0 = perf_now();

    if (dk->move_pick_active) {
        dk->move_pick_active = FALSE;
        clear_move_cursor(dk);
        if (dk->move_dirty) { dk->move_dirty = FALSE; pinned_save(dk); }
        render_dock(dk);
        return;
    }
    close_tooltip(dk);

    hb = find_dhit(dk, mx, my);
    memset(&ctx, 0, sizeof(ctx));
    if (hb && hb->kind == DHIT_WIN_ITEM &&
        hb->index >= 0 && hb->index < dk->group_count) {
        McDockGroup *g = &dk->groups[hb->index];
        McCachedIcon ic;
        fetch_group_icon(dk, g, dk->cfg->dock_icon_size, &ic);
        ctx.has_item = TRUE;
        ctx.dock_idx = hb->index;
        ctx.is_mc_icon = g->is_mc_icon;
        ctx.is_subdock = g->is_subdock;
        ctx.is_separator = g->is_separator;
        ctx.item_pinned = g->is_pinned;
        ctx.item_running = (g->count > 0);
        ctx.item_can_pin = (!g->is_pinned && !g->is_mc_icon && !g->is_subdock && g->rep_idx >= 0);
        ctx.item_has_info = (!g->is_subdock && (g->is_pinned || ic.resolved_path[0] != '\0'));
        ctx.item_is_cx = g->is_commodity;
        ctx.item_cx_active = g->cx_active;
        ctx.item_cx_show_hide = g->cx_show_hide;
        ctx.item_name = g->is_separator ? "Separator" : g->display_name;
        if (g->is_pinned && !g->is_mc_icon && !g->is_subdock && !g->is_separator) {
            const McItemExtra *x = &dk->pinned[g->pinned_idx].x;
            ctx.item_can_edit = TRUE;
            if (x->menu_cmd[0]) {
                ctx.item_action = x->menu_label[0] ? x->menu_label : mc_str(MC_MSG_PM_ACTION);
            }
        }
        if (g->is_pinned && dk->pinned[g->pinned_idx].is_plugin) {
            McDockPlug *pl = dplug_get(&dk->plugs, dk->pinned[g->pinned_idx].path);
            if (pl) {
                dplug_menu(pl, &plug_menu);
                ctx.item_plug = &plug_menu;
            }
        }
        dk->menu_port[0] = '\0';
        dk->menu_key[0] = '\0';
        if (!g->is_mc_icon && !g->is_subdock && g->count > 0) {
            char wname[48];
            build_group_key(&dk->wins.items[g->win_indices[0]], dk->menu_key, sizeof(dk->menu_key),
                            wname, sizeof(wname));
            ctx.item_has_windows = TRUE;
            ctx.item_group_rule = group_rule(dk, dk->menu_key);
            struct Window *first = dk->wins.items[g->win_indices[0]].win;
            int w;
            ctx.item_is_wb = app_ctl_is_workbench(first);
            if (!ctx.item_is_wb) {
                app_ctl_find_mui(first, dk->menu_port, sizeof(dk->menu_port));
            }
            ctx.item_can_iconify = (dk->menu_port[0] != '\0');
            ctx.item_can_quit = ctx.item_can_iconify;
            for (w = 0; w < g->count && !ctx.item_can_quit; w++) {
                ctx.item_can_quit =
                    app_ctl_has_close_gadget(dk->wins.items[g->win_indices[w]].win);
            }
        } else if (g->is_pinned && !g->is_mc_icon && !g->is_subdock) {
            const char *port = app_ctl_hidden_port(g->pin_path);
            if (port) {
                rt_strncpy(dk->menu_port, port, sizeof(dk->menu_port));
                ctx.item_hidden = TRUE;
                ctx.item_can_quit = TRUE;
            }
        }
        if (group_quits_as_commodity(g)) ctx.item_can_quit = TRUE;
        if (g->is_pinned && !g->is_mc_icon && !g->is_subdock && path_is_dir(g->pin_path)) {
            ctx.item_is_folder = TRUE;
            ctx.item_folder_list = dk->pinned[g->pinned_idx].folder_list;
        }
    }
    ctx.dock_extra = (dk->dock_id != 0);
    ctx.dock_removed = docks_has_removed();
    ctx.dock_title = dk->title;
    popup_menu_open(&dk->popup, dk->scr,
                    (WORD)(dk->win->LeftEdge + mx),
                    (WORD)(dk->win->TopEdge + my),
                    dk->cfg, &ctx);
    perf_end(PERF_MENU, t0);
}

static void subdock_menu_xy(McDock *dk, WORD mx, WORD my);

void dock_handle_rmb(McDock *dk) {
    WORD mx, my;
    BOOL middle;
    if (dk->sub_open && dk->sub_win && rmb_trap_take(dk->sub_win, &mx, &my, &middle)) {
        subdock_menu_xy(dk, mx, my);
        return;
    }
    if (!dk->is_open || !rmb_trap_take(dk->win, &mx, &my, &middle)) return;
    if (middle) dock_middle_at(dk, mx, my);
    else dock_menu_at(dk, mx, my);
}

/* The Dock window follows the mouse; its backdrop is redone when it lands. */
static void drag_dock_window(McDock *dk) {
    WORD x = (WORD)(dk->scr->MouseX - dk->grab_x);
    WORD y = (WORD)(dk->scr->MouseY - dk->grab_y);
    WORD top = (WORD)(dk->scr->BarHeight + 1);

    if (x > dk->scr->Width - dk->win->Width) x = (WORD)(dk->scr->Width - dk->win->Width);
    if (x < 0) x = 0;
    if (y > dk->scr->Height - dk->win->Height) y = (WORD)(dk->scr->Height - dk->win->Height);
    if (y < top) y = top;
    if (x == dk->win->LeftEdge && y == dk->win->TopEdge) return;
    MoveWindow(dk->win, (LONG)(x - dk->win->LeftEdge), (LONG)(y - dk->win->TopEdge));
    dk->free_x = (WORD)(x - dk->fold_dx);
    dk->free_y = (WORD)(y - dk->fold_dy);
    dk->moved = TRUE;
}

static void start_dock_drag(McDock *dk, WORD mx, WORD my) {
    dk->grab_x = mx;
    dk->grab_y = my;
    dk->free_x = (WORD)(dk->win->LeftEdge - dk->fold_dx);
    dk->free_y = (WORD)(dk->win->TopEdge - dk->fold_dy);
    dk->win->Flags |= WFLG_REPORTMOUSE;
    ModifyIDCMP(dk->win, dk->win->IDCMPFlags | IDCMP_MOUSEMOVE);
}

/* The knob was held or pulled: the Dock follows until the button is let go. */
static void begin_knob_move(McDock *dk) {
    dk->knob_down = FALSE;
    if (!dk->is_open || !dk->win) return;
    close_tooltip(dk);
    dk->win_drag = TRUE;
    start_dock_drag(dk, dk->drag_start_x, dk->drag_start_y);
    apply_move_cursor(dk);   /* it moves only once the mouse does */
}

/* Put down folded, the knob stays where it was dropped: the Dock unfolds
 * towards the middle of the screen from there. */
static void fold_landed(McDock *dk) {
    BOOL row = (BOOL)(dk->cfg->dock_pos == MC_DOCK_BOTTOM);
    WORD x = dk->win->LeftEdge, y = dk->win->TopEdge;

    dk->knob_first = row ? (BOOL)(x + dk->win->Width / 2 < dk->scr->Width / 2)
                         : (BOOL)(y + dk->win->Height / 2 < dk->scr->Height / 2);
    dk->fold_dx = (row && !dk->knob_first) ? dk->fold_gap : 0;
    dk->fold_dy = (!row && !dk->knob_first) ? dk->fold_gap : 0;
    dk->free_x = (WORD)(x - dk->fold_dx);
    dk->free_y = (WORD)(y - dk->fold_dy);
    fold_store(dk->dock_id, TRUE, dk->knob_first);
}

BOOL dock_handle_events(McDock *dk, McDockActions *out_actions) {
    BOOL landed = FALSE;
    struct IntuiMessage *im;
    if (out_actions) memset(out_actions, 0, sizeof(*out_actions));
    if (!dk->is_open || !dk->win) return FALSE;

    while (dk->is_open && !landed && (im = (struct IntuiMessage *)GetMsg(dk->win->UserPort)) != NULL) {
        ULONG cls = im->Class;
        UWORD code = im->Code;
        WORD mx = im->MouseX;
        WORD my = im->MouseY;
        ReplyMsg((struct Message *)im);

        if (cls == IDCMP_REFRESHWINDOW) {
            BeginRefresh(dk->win);
            if (!dk->bf.ready || !dk->bf.bm ||
                dk->bf.w != (UWORD)dk->win->Width ||
                dk->bf.h != (UWORD)dk->win->Height) {
                dk->win_marked = TRUE;
                render_dock(dk);
            }
            EndRefresh(dk->win, TRUE);
        } else if (cls == IDCMP_NEWSIZE) {
            dk->win_marked = TRUE;
            render_dock(dk);
        } else if (cls == IDCMP_RAWKEY && code == 0x45) {
            if (dk->move_pick_active) {
                dk->move_pick_active = FALSE;
                dk->move_dirty = FALSE;
                clear_move_cursor(dk);
                render_dock(dk);
            }
        } else if (cls == IDCMP_INACTIVEWINDOW) {
            dk->knob_down = FALSE;
            if (dk->win_drag || dk->win_follow) {
                dk->win_drag = FALSE;
                dk->win_follow = FALSE;
                landed = dk->moved;
                if (!landed) clear_move_cursor(dk);
            }
            if (dk->drag_active || dk->lmb_down) {
                dk->drag_active = FALSE;
                dk->lmb_down = FALSE;
                clear_move_cursor(dk);
                if (dk->move_dirty) {
                    dk->move_dirty = FALSE;
                    pinned_save(dk);
                }
                render_dock(dk);
            }
            if (dk->move_pick_active) {
                dk->move_pick_active = FALSE;
                clear_move_cursor(dk);
                if (dk->move_dirty) {
                    dk->move_dirty = FALSE;
                    pinned_save(dk);
                }
                render_dock(dk);
            }
        } else if (cls == IDCMP_MOUSEMOVE) {
            if (dk->win_drag || dk->win_follow) {
                drag_dock_window(dk);
                continue;
            }
            if (dk->knob_down && dk->dock_id &&
                (mx - dk->drag_start_x >= 4 || dk->drag_start_x - mx >= 4 ||
                 my - dk->drag_start_y >= 4 || dk->drag_start_y - my >= 4)) {
                begin_knob_move(dk);
                drag_dock_window(dk);
                continue;
            }
            if (dk->lmb_down && !dk->drag_active && dk->drag_pinned_idx >= 0) {
                WORD dx = (WORD)(mx - dk->drag_start_x);
                WORD dy = (WORD)(my - dk->drag_start_y);
                if (dx < 0) dx = (WORD)(-dx);
                if (dy < 0) dy = (WORD)(-dy);
                if (dx >= 6 || dy >= 6) {
                    dk->drag_active = TRUE;
                    dk->trash_pidx = -1;
                    close_tooltip(dk);
                    apply_move_cursor(dk);
                    render_dock(dk);
                }
            }
            if (dk->drag_active) {
                handle_drag_motion(dk, dk->drag_pinned_idx, mx, my);
            } else if (dk->move_pick_active) {
                handle_drag_motion(dk, dk->move_pinned_idx, mx, my);
            }
        } else if (cls == IDCMP_MOUSEBUTTONS) {
            if (code == SELECTDOWN) {
                close_tooltip(dk);
                dk->fl_suppress_pin = dk->fl_open ? dk->fl_pin : -1;
                if (dk->fl_open) fl_close(dk);
                if (dk->win_follow) {
                    dk->win_follow = FALSE;
                    landed = dk->moved;
                    if (!landed) clear_move_cursor(dk);
                    continue;
                }
                if (dk->move_pick_active) {
                    /* Left click confirms new moved position */
                    dk->move_pick_active = FALSE;
                    clear_move_cursor(dk);
                    if (dk->move_dirty) {
                        dk->move_dirty = FALSE;
                        pinned_save(dk);
                    }
                    render_dock(dk);
                    continue;
                }
                {
                    const DockHit *hb = find_dhit(dk, mx, my);
                    if (hb && hb->kind == DHIT_FOLD) {
                        /* folds when let go; held or pulled, it moves the Dock */
                        dk->knob_down = TRUE;
                        dk->knob_ticks = 4;
                        dk->drag_start_x = mx;
                        dk->drag_start_y = my;
                        dk->win->Flags |= WFLG_REPORTMOUSE;
                        ModifyIDCMP(dk->win, dk->win->IDCMPFlags | IDCMP_MOUSEMOVE);
                        continue;
                    }
                    if (hb && hb->kind == DHIT_WIN_ITEM &&
                        hb->index >= 0 && hb->index < dk->group_count) {
                        const McDockGroup *g = &dk->groups[hb->index];
                        if (g->is_pinned) {
                            dk->lmb_down = TRUE;
                            dk->drag_active = FALSE;
                            dk->move_dirty = FALSE;
                            dk->drag_start_x = mx;
                            dk->drag_start_y = my;
                            dk->drag_pinned_idx = g->pinned_idx;
                            dk->win->Flags |= WFLG_REPORTMOUSE;
                            ModifyIDCMP(dk->win, dk->win->IDCMPFlags | IDCMP_MOUSEMOVE);
                        } else {
                            trigger_dock_item(dk, hb->index, mx, my, out_actions);
                        }
                    } else if (dk->dock_id) {
                        dk->win_drag = TRUE;
                        start_dock_drag(dk, mx, my);
                    }
                }
            } else if (code == SELECTUP) {
                if (dk->win_drag) {
                    dk->win_drag = FALSE;
                    landed = dk->moved;
                    if (!landed) clear_move_cursor(dk);
                    continue;
                }
                if (dk->knob_down) {
                    const DockHit *hb = find_dhit(dk, mx, my);
                    dk->knob_down = FALSE;
                    if (hb && hb->kind == DHIT_FOLD) {
                        dock_set_folded(dk, !dk->folded);
                        break;   /* the window may be a new one now */
                    }
                    continue;
                }
                if (dk->lmb_down) {
                    BOOL was_drag = dk->drag_active;
                    int pidx = dk->drag_pinned_idx, trash = dk->trash_pidx;
                    dk->lmb_down = FALSE;
                    dk->drag_active = FALSE;
                    clear_move_cursor(dk);

                    dk->trash_pidx = -1;
                    if (was_drag && trash >= 0) {
                        dk->move_dirty = FALSE;
                        pinned_remove(dk, pidx);
                        dock_items_changed(dk);
                        break;   /* the window may be a new one now */
                    } else if (was_drag) {
                        if (dk->move_dirty) {
                            dk->move_dirty = FALSE;
                            pinned_save(dk);
                        }
                        render_dock(dk);
                    } else {
                        int gi;
                        for (gi = 0; gi < dk->group_count; gi++) {
                            if (dk->groups[gi].is_pinned && dk->groups[gi].pinned_idx == pidx) {
                                trigger_dock_item(dk, gi, mx, my, out_actions);
                                break;
                            }
                        }
                    }
                }
            } else if (code == MENUDOWN) {
                dk->knob_down = FALSE;
                dock_menu_at(dk, mx, my);
            } else if (code == MIDDLEDOWN) {
                dock_middle_at(dk, mx, my);
            }
        }
    }
    if (landed && dk->is_open) {
        /* a new window at the new place, with what is behind it there */
        if (dk->folded && has_knob(dk)) fold_landed(dk);
        dock_close(dk);
        dock_open(dk);
    }
    return dk->is_open;
}

static void add_program(McDock *dk);

static void tell(McStrId text, int a, int b, int c);

static void edit_item(McDock *dk, int idx) {
    McPinnedApp *p;
    McItemExtra x;
    char path[160];

    if (idx < 0 || idx >= dk->pinned_count) return;
    if (prefs_mui_app_exists()) {
        tell(MC_MSG_CLOSE_PREFS, 0, 0, 0);
        return;
    }
    p = &dk->pinned[idx];
    x = p->x;
    /* show what a click really opens */
    if (p->is_plugin && !x.open[0]) rt_strncpy(x.open, plugin_open(p), sizeof(x.open));
    rt_strncpy(path, p->path, sizeof(path));
    if (!prefs_mui_edit_item(dk->scr, p->name, path, sizeof(path), &x)) return;
    p->x = x;
    if (path[0] && rt_stricmp(path, p->path) != 0) {
        rt_strncpy(p->path, path, sizeof(p->path));
        name_item(p);
    }
    pinned_save(dk);
    dock_reapply_layout_and_bg(dk, TRUE);
}

static void resize_and_render_subdock(McDock *dk);

/* The settings window of a group; what it changes is seen at once. */
static void edit_group(McDock *dk, UBYTE id) {
    McSubDock *sd = find_subdock(dk, id);
    int i;

    if (!sd) return;
    if (prefs_mui_app_exists()) {
        tell(MC_MSG_CLOSE_PREFS, 0, 0, 0);
        return;
    }
    if (sd->bg_mode == MC_SUBBG_INHERIT) {
        /* start from what the group shows now */
        sd->bg_r = dk->cfg->dock_bg_r;
        sd->bg_g = dk->cfg->dock_bg_g;
        sd->bg_b = dk->cfg->dock_bg_b;
        sd->bg_opacity = dk->cfg->dock_bg_opacity;
    }
    if (!prefs_mui_edit_group(dk->scr, sd)) return;
    for (i = 0; i < dk->pinned_count; i++) {
        if (dk->pinned[i].is_subdock && dk->pinned[i].subdock_id == id) {
            rt_strncpy(dk->pinned[i].name, sd->name, sizeof(dk->pinned[i].name));
        }
    }
    free_sub_wallpaper_cache(dk);
    pinned_save(dk);
    dock_reapply_layout_and_bg(dk, TRUE);
    if (dk->sub_open && dk->sub_open_id == id) resize_and_render_subdock(dk);
}

/* The menu of an open group: of the icon hit, or (-1) of the group alone. */
static void subdock_menu_at(McDock *dk, int hit, WORD mx, WORD my) {
    McSubDock *sd = find_subdock(dk, dk->sub_open_id);
    McPopupContext ctx;

    if (!sd || !dk->sub_win) return;
    memset(&ctx, 0, sizeof(ctx));
    ctx.has_item = TRUE;
    ctx.in_group = TRUE;
    ctx.dock_idx = (hit >= 0 && hit < sd->count) ? hit : -1;
    ctx.item_name = sd->name;
    if (ctx.dock_idx >= 0) {
        const char *bn = dock_basename(sd->items[hit]);
        ctx.item_name = bn[0] ? bn : sd->items[hit];
    }
    dk->menu_sub_id = sd->id;
    popup_menu_open(&dk->popup, dk->scr, (WORD)(dk->sub_win->LeftEdge + mx),
                    (WORD)(dk->sub_win->TopEdge + my), dk->cfg, &ctx);
}

BOOL dock_handle_popup_events(McDock *dk, McDockActions *out_actions) {
    int tidx = -1;
    UBYTE act;
    if (out_actions) memset(out_actions, 0, sizeof(*out_actions));
    if (!dk->popup.is_open) return FALSE;

    act = popup_menu_handle_events(&dk->popup, &tidx);
    if (act == PM_ACT_NONE) return FALSE;

    if (act >= PM_ACT_PLUG_FIRST && act <= PM_ACT_PLUG_LAST) {
        if (tidx >= 0 && tidx < dk->group_count && dk->groups[tidx].is_pinned &&
            dk->pinned[dk->groups[tidx].pinned_idx].is_plugin) {
            McDockPlug *pl = dplug_get(&dk->plugs, dk->pinned[dk->groups[tidx].pinned_idx].path);
            if (pl) {
                dplug_pick(pl, (ULONG)(act - PM_ACT_PLUG_FIRST));
                render_dock(dk);   /* it may look otherwise now */
                plug_opens(pl);
            }
        }
        return TRUE;
    }
    switch (act) {
        case PM_ACT_OPEN_MC:
            if (out_actions) out_actions->toggle_mc = TRUE;
            break;
        case PM_ACT_TOGGLE_STYLE:
            dk->cfg->dock_style = (dk->cfg->dock_style == MC_DOCK_MACOS) ? MC_DOCK_TASKBAR : MC_DOCK_MACOS;
            dock_reapply_layout_and_bg(dk, TRUE);
            break;
        case PM_ACT_TOGGLE_POS:
            if (dk->cfg->dock_pos == MC_DOCK_BOTTOM) dk->cfg->dock_pos = MC_DOCK_RIGHT;
            else if (dk->cfg->dock_pos == MC_DOCK_RIGHT) dk->cfg->dock_pos = MC_DOCK_LEFT;
            else dk->cfg->dock_pos = MC_DOCK_BOTTOM;
            dock_reapply_layout_and_bg(dk, TRUE);
            break;
        case PM_ACT_TOGGLE_GROUP:
            dk->cfg->dock_group = !dk->cfg->dock_group;
            dock_reapply_layout_and_bg(dk, TRUE);
            break;
        case PM_ACT_ITEM_GROUP:
        case PM_ACT_ITEM_SPLIT:
            if (dk->menu_key[0]) {
                BYTE want = (BYTE)(act == PM_ACT_ITEM_GROUP ? 1 : 0);
                /* choosing the checked one again goes back to the preferences */
                if (group_rule(dk, dk->menu_key) == want) want = -1;
                group_rule_set(dk, dk->menu_key, want);
                group_rules_file(dk, TRUE);
                dock_reapply_layout_and_bg(dk, TRUE);
            }
            break;
        case PM_ACT_TOGGLE_EDGE:
            dk->cfg->dock_visibility = (UBYTE)((dk->cfg->dock_visibility + 1) % 4);
            dk->cfg->edge_raise = (dk->cfg->dock_visibility == MC_DOCK_VIS_EDGE_RAISE);
            break;
        case PM_ACT_TOGGLE_LABELS:
            dk->cfg->dock_show_labels = !dk->cfg->dock_show_labels;
            dock_reapply_layout_and_bg(dk, TRUE);
            break;
        case PM_ACT_TOGGLE_TOOLTIP:
            dk->cfg->dock_tooltip = !dk->cfg->dock_tooltip;
            if (!dk->cfg->dock_tooltip) close_tooltip(dk);
            break;
        case PM_ACT_ADD_SUBDOCK:
            if (dk->pinned_count < MC_MAX_PINNED) {
                McSubDock *sd = alloc_subdock(dk, 0, NULL);
                if (sd) {
                    char nb[12], buf[64];
                    rt_fmt_u32(nb, sd->id);
                    rt_strncpy(buf, "SUBDOCK:", sizeof(buf));
                    rt_strcat_safe(buf, nb, sizeof(buf));
                    rt_strcat_safe(buf, ":", sizeof(buf));
                    rt_strcat_safe(buf, sd->name, sizeof(buf));
                    pinned_add_internal(dk, buf);
                    pinned_save(dk);
                    dock_items_changed(dk);
                }
            }
            break;
        case PM_ACT_REFRESH_BG:
            dock_reopen_fresh_bg(dk);
            break;
        case PM_ACT_ABOUT:
            if (out_actions) out_actions->about = TRUE;
            break;
        case PM_ACT_OPEN_PREFS:
            if (out_actions) out_actions->open_prefs = TRUE;
            break;
        case PM_ACT_TOGGLE_BAR:
            if (out_actions) out_actions->toggle_bar = TRUE;
            break;
        case PM_ACT_TOGGLE_MC_ICON:
            if (out_actions) out_actions->toggle_mc_icon = TRUE;
            break;
        case PM_ACT_HIDE_DOCK:
            dk->cfg->dock_enabled = FALSE;
            dock_close(dk);
            break;
        case PM_ACT_QUIT_APP:
            if (out_actions) out_actions->quit_app = TRUE;
            break;
        case PM_ACT_ITEM_FRONT:
            if (tidx >= 0 && tidx < dk->group_count) {
                WORD ax = 8, ay = 8;
                int h;
                /* a group opens above its icon */
                for (h = 0; h < dk->num_dhits; h++) {
                    const DockHit *d = &dk->dhits[h];
                    if (d->kind == DHIT_WIN_ITEM && d->index == tidx) {
                        ax = (WORD)((d->x0 + d->x1) / 2);
                        ay = (WORD)((d->y0 + d->y1) / 2);
                        break;
                    }
                }
                trigger_dock_item(dk, tidx, ax, ay, out_actions);
            }
            break;
        case PM_ACT_ITEM_BACK:
            if (tidx >= 0 && tidx < dk->group_count && dk->groups[tidx].count > 0) {
                struct Window *gwins[MC_MAX_WINDOWS];
                collect_group_windows(dk, &dk->groups[tidx], gwins);
                win_mgr_send_group_to_back(gwins, dk->groups[tidx].count);
                dock_refresh_if_changed(dk, TRUE);
            }
            break;
        case PM_ACT_ITEM_ICONIFY:
            if (tidx >= 0 && tidx < dk->group_count && dk->menu_port[0]) {
                McDockGroup *g = &dk->groups[tidx];
                if (g->is_pinned) app_ctl_remember_hidden(g->pin_path, dk->menu_port);
                app_ctl_command(dk->menu_port, "hide");
            }
            break;
        case PM_ACT_ITEM_QUIT:
            if (tidx >= 0 && tidx < dk->group_count) {
                McDockGroup *g = &dk->groups[tidx];
                if (dk->menu_port[0]) {
                    app_ctl_command(dk->menu_port, "quit");
                } else if (group_quits_as_commodity(g)) {
                    mc_BrokerCommand((CONST_STRPTR)g->cx_name, CXCMD_KILL);
                    Delay(2);
                    dock_refresh_if_changed(dk, TRUE);
                } else if (g->count > 0) {
                    struct Window *gwins[MC_MAX_WINDOWS];
                    collect_group_windows(dk, g, gwins);
                    app_ctl_close_windows(gwins, g->count);
                }
            }
            break;
        case PM_ACT_ITEM_INFO:
            if (tidx >= 0 && tidx < dk->group_count) {
                McDockGroup *g = &dk->groups[tidx];
                McCachedIcon ic;
                fetch_group_icon(dk, g, dk->cfg->dock_icon_size, &ic);
                if (g->is_mc_icon) open_icon_wb_info(dk->scr, "PROGDIR:Amigravity");
                else if (g->is_subdock) {
                    McSubDock *sd = find_subdock(dk, g->subdock_id);
                    if (sd && sd->icon_path[0]) open_icon_wb_info(dk->scr, sd->icon_path);
                }
                else if (g->is_pinned) open_icon_wb_info(dk->scr, g->pin_path);
                else if (ic.resolved_path[0]) open_icon_wb_info(dk->scr, ic.resolved_path);
            }
            break;
        case PM_ACT_FOLDER_MODE:
            if (tidx >= 0 && tidx < dk->group_count && dk->groups[tidx].is_pinned) {
                McPinnedApp *fp = &dk->pinned[dk->groups[tidx].pinned_idx];
                fp->folder_list = !fp->folder_list;
                pinned_save(dk);
            }
            break;
        case PM_ACT_ITEM_MOVE:
            if (tidx >= 0 && tidx < dk->group_count && dk->groups[tidx].is_pinned && dk->win) {
                dk->move_pick_active = TRUE;
                dk->move_pinned_idx = dk->groups[tidx].pinned_idx;
                dk->move_dirty = FALSE;
                ActivateWindow(dk->win);
                apply_move_cursor(dk);
                render_dock(dk);
            }
            break;
        case PM_ACT_ITEM_PIN_UNPIN:
            if (tidx >= 0 && tidx < dk->group_count) {
                McDockGroup *g = &dk->groups[tidx];
                if (g->is_pinned && !g->is_mc_icon) {
                    pinned_remove(dk, g->pinned_idx);
                    dock_items_changed(dk);
                } else if (!g->is_pinned && !g->is_mc_icon && !g->is_subdock && g->rep_idx >= 0) {
                    McCachedIcon ic;
                    char pin_target[160];
                    fetch_group_icon(dk, g, dk->cfg->dock_icon_size, &ic);
                    pin_target[0] = '\0';
                    if (ic.resolved_path[0]) {
                        rt_strncpy(pin_target, ic.resolved_path, sizeof(pin_target));
                    } else {
                        char picked[160];
                        if (prefs_mui_pick_file(dk->scr, mc_str(MC_MSG_REQ_PIN_PROGRAM),
                                                "SYS:", TRUE, NULL, picked, sizeof(picked))) {
                            ULONG plen = rt_strlen(picked);
                            if (plen > 5 && rt_stricmp(picked + plen - 5, ".info") == 0) {
                                picked[plen - 5] = '\0';
                            }
                            rt_strncpy(pin_target, picked, sizeof(pin_target));
                        }
                    }
                    if (pin_target[0]) {
                        pinned_add_internal(dk, pin_target);
                        pinned_save(dk);
                        dock_items_changed(dk);
                    }
                }
            }
            break;
        case PM_ACT_ADD_SEPARATOR: {
            int at = dk->pinned_count;
            if (tidx >= 0 && tidx < dk->group_count && dk->groups[tidx].is_pinned) {
                at = dk->groups[tidx].pinned_idx + 1;
            }
            pinned_add_separator(dk, at);
            pinned_save(dk);
            dock_items_changed(dk);
            break;
        }
        case PM_ACT_ADD_PLUGIN: {
            char picked[160];
            if (dk->scr && prefs_mui_pick_file(dk->scr, mc_str(MC_MSG_PM_ADD_PLUGIN),
                                               "PROGDIR:Plugins/", TRUE, "#?.mcdock", picked, sizeof(picked))) {
                if (!dk->dock_id && rt_stricmp(dock_basename(picked), MC_OPS_PLUGIN) == 0) {
                    /* here that is the built-in icon */
                    if (!dk->cfg->dock_mc_icon && out_actions) out_actions->toggle_mc_icon = TRUE;
                    break;
                }
                pinned_add_internal(dk, picked);
                pinned_save(dk);
                dock_items_changed(dk);
            }
            break;
        }
        case PM_ACT_ADD_PROGRAM:
            add_program(dk);
            break;
        case PM_ACT_RESTORE_DOCK:
            if (out_actions) out_actions->restore_dock = TRUE;
            break;
        case PM_ACT_NEW_DOCK:
            if (out_actions) out_actions->new_dock = TRUE;
            break;
        case PM_ACT_EDIT_DOCK:
            if (out_actions) out_actions->edit_dock = TRUE;
            break;
        case PM_ACT_REMOVE_DOCK:
            if (out_actions) out_actions->remove_dock = TRUE;
            break;
        case PM_ACT_MOVE_DOCK:
            if (dk->is_open && dk->win) {
                /* the pointer jumps to nothing: keep it where the Dock is held */
                dk->win_follow = TRUE;
                start_dock_drag(dk, (WORD)(dk->win->Width / 2), (WORD)(dk->win->Height / 2));
                ActivateWindow(dk->win);
                drag_dock_window(dk);
            }
            break;
        case PM_ACT_ITEM_CUSTOM:
            if (tidx >= 0 && tidx < dk->group_count && dk->groups[tidx].is_pinned) {
                item_run(dk->pinned[dk->groups[tidx].pinned_idx].x.menu_cmd);
            }
            break;
        case PM_ACT_ITEM_EDIT:
            if (tidx >= 0 && tidx < dk->group_count && dk->groups[tidx].is_pinned) {
                edit_item(dk, dk->groups[tidx].pinned_idx);
            }
            break;
        case PM_ACT_SUBDOCK_EDIT:
            if (tidx >= 0 && tidx < dk->group_count && dk->groups[tidx].is_subdock) {
                edit_group(dk, dk->groups[tidx].subdock_id);
            }
            break;
        case PM_ACT_SUB_EDIT:
            edit_group(dk, dk->menu_sub_id);
            break;
        case PM_ACT_SUB_CLOSE:
            close_subdock(dk);
            break;
        case PM_ACT_SUB_LAUNCH: {
            McSubDock *sd = find_subdock(dk, dk->menu_sub_id);
            if (sd && tidx >= 0 && tidx < sd->count) {
                char path_copy[160];
                rt_strncpy(path_copy, sd->items[tidx], sizeof(path_copy));
                close_subdock(dk);
                item_launch(path_copy);
            }
            break;
        }
        case PM_ACT_SUB_REMOVE: {
            McSubDock *sd = find_subdock(dk, dk->menu_sub_id);
            if (sd && tidx >= 0 && tidx < sd->count) {
                int k;
                for (k = tidx; k + 1 < sd->count; k++) {
                    rt_strncpy(sd->items[k], sd->items[k + 1], sizeof(sd->items[0]));
                }
                sd->count--;
                pinned_save(dk);
                resize_and_render_subdock(dk);
            }
            break;
        }
        case PM_ACT_CX_SHOW:
            if (tidx >= 0 && tidx < dk->group_count && CxBase) {
                McDockGroup *g = &dk->groups[tidx];
                if (g->is_commodity && g->cx_name[0]) {
                    mc_BrokerCommand((CONST_STRPTR)g->cx_name, CXCMD_APPEAR);
                    Delay(2);
                    dock_refresh_if_changed(dk, TRUE);
                }
            }
            break;
        case PM_ACT_CX_HIDE:
            if (tidx >= 0 && tidx < dk->group_count && CxBase) {
                McDockGroup *g = &dk->groups[tidx];
                if (g->is_commodity && g->cx_name[0]) {
                    mc_BrokerCommand((CONST_STRPTR)g->cx_name, CXCMD_DISAPPEAR);
                    Delay(2);
                    dock_refresh_if_changed(dk, TRUE);
                }
            }
            break;
        case PM_ACT_CX_TOGGLE:
            if (tidx >= 0 && tidx < dk->group_count && CxBase) {
                McDockGroup *g = &dk->groups[tidx];
                if (g->is_commodity && g->cx_name[0]) {
                    mc_BrokerCommand((CONST_STRPTR)g->cx_name,
                                     g->cx_active ? CXCMD_DISABLE : CXCMD_ENABLE);
                    Delay(2);
                    dock_refresh_if_changed(dk, TRUE);
                }
            }
            break;
    }
    return TRUE;
}

static int subdock_hit(const McDock *dk, WORD mx, WORD my) {
    int i;
    for (i = 0; i < dk->num_shits; i++) {
        if (mx >= dk->shits[i].x0 && mx <= dk->shits[i].x1 &&
            my >= dk->shits[i].y0 && my <= dk->shits[i].y1) return dk->shits[i].sub_idx;
    }
    return -1;
}

static void subdock_menu_xy(McDock *dk, WORD mx, WORD my) {
    subdock_menu_at(dk, subdock_hit(dk, mx, my), mx, my);
}

void dock_handle_subdock_events(McDock *dk) {
    struct IntuiMessage *im;
    if (!dk->sub_open || !dk->sub_win) return;

    while (dk->sub_open && (im = (struct IntuiMessage *)GetMsg(dk->sub_win->UserPort)) != NULL) {
        ULONG cls = im->Class;
        UWORD code = im->Code;
        WORD mx = im->MouseX;
        WORD my = im->MouseY;
        ReplyMsg((struct Message *)im);

        if (cls == IDCMP_REFRESHWINDOW) {
            BeginRefresh(dk->sub_win);
            if (!dk->sub_bf.ready || !dk->sub_bf.bm ||
                dk->sub_bf.w != (UWORD)dk->sub_win->Width ||
                dk->sub_bf.h != (UWORD)dk->sub_win->Height) {
                render_subdock(dk);
            }
            EndRefresh(dk->sub_win, TRUE);
        } else if (cls == IDCMP_NEWSIZE) {
            render_subdock(dk);
        } else if (cls == IDCMP_RAWKEY && code == 0x45) {
            close_subdock(dk);
            return;
        } else if (cls == IDCMP_MOUSEBUTTONS) {
            int hit = subdock_hit(dk, mx, my);
            if (code == SELECTDOWN && hit >= 0) {
                McSubDock *sd = find_subdock(dk, dk->sub_open_id);
                if (sd && hit < sd->count) {
                    char path_copy[160];
                    rt_strncpy(path_copy, sd->items[hit], sizeof(path_copy));
                    close_subdock(dk);
                    item_launch(path_copy);
                    return;
                }
            } else if (code == MENUDOWN) {
                subdock_menu_at(dk, hit, mx, my);
            }
        }
    }
}

static void resize_and_render_subdock(McDock *dk) {
    McSubDock *sd;
    WORD sx, sy, sw, sh;
    if (!dk->sub_open || !dk->sub_win || !dk->scr) return;
    sd = find_subdock(dk, dk->sub_open_id);
    if (!sd) return;
    compute_subdock_geometry(dk, sd, dk->sub_anchor_x, dk->sub_anchor_y, &sx, &sy, &sw, &sh);
    if (sw != dk->sub_win->Width || sh != dk->sub_win->Height ||
        sx != dk->sub_win->LeftEdge || sy != dk->sub_win->TopEdge) {
        if (uses_rtg_rgb_compositor(dk)) {
            UBYTE sid = sd->id;
            WORD ax = dk->sub_anchor_x;
            WORD ay = dk->sub_anchor_y;
            close_subdock(dk);
            open_subdock_at(dk, sid, ax, ay);
            return;
        }
        ChangeWindowBox(dk->sub_win, sx, sy, sw, sh);
    }
    render_subdock(dk);
}

/* The user's own icons that are saved but not drawn, for want of room. */
static int hidden_pins(const McDock *dk) {
    int i, k, n = 0;
    if (!dk->is_open || !dk->win || dk->folded) return 0;
    for (i = 0; i < dk->group_count; i++) {
        if (!dk->groups[i].is_pinned || dk->groups[i].is_separator) continue;
        for (k = 0; k < dk->num_dhits; k++) {
            if (dk->dhits[k].kind == DHIT_WIN_ITEM && dk->dhits[k].index == i) break;
        }
        if (k == dk->num_dhits) n++;
    }
    return n;
}

static void tell(McStrId text, int a, int b, int c) {
    struct EasyStruct es;
    char nb[3][12];
    ULONG args[3];

    rt_fmt_s32(nb[0], a);
    rt_fmt_s32(nb[1], b);
    rt_fmt_s32(nb[2], c);
    args[0] = (ULONG)nb[0];
    args[1] = (ULONG)nb[1];
    args[2] = (ULONG)nb[2];
    es.es_StructSize = sizeof(es);
    es.es_Flags = 0;
    es.es_Title = (UBYTE *)"Amigravity";
    es.es_TextFormat = (UBYTE *)mc_str(text);
    es.es_GadgetFormat = (UBYTE *)mc_str(MC_MSG_BTN_OK);
    mc_easy_request(&es, args);
}

/* After adding: says what found no place. */
static void tell_no_room(const McDock *dk, int added, int refused, int limit, int hidden_before) {
    int hidden = hidden_pins(dk);
    if (refused > 0) tell(MC_MSG_DROP_FULL, added, added + refused, limit);
    else if (hidden > hidden_before) tell(MC_MSG_DROP_HIDDEN, hidden, 0, 0);
}

/* An icon that is there already needs no room. */
static BOOL pinned_has(const McDock *dk, const char *raw_path) {
    char clean[160];
    ULONG len;
    int i;
    rt_strncpy(clean, raw_path, sizeof(clean));
    len = rt_strlen(clean);
    if (len > 5 && rt_stricmp(clean + len - 5, ".info") == 0) clean[len - 5] = '\0';
    for (i = 0; i < dk->pinned_count; i++) {
        if (!dk->pinned[i].is_mc_icon && !dk->pinned[i].is_subdock &&
            rt_stricmp(dk->pinned[i].path, clean) == 0) return TRUE;
    }
    return FALSE;
}

static BOOL subdock_has(const McSubDock *sd, const char *raw_path) {
    char clean[160];
    ULONG len;
    int i;
    rt_strncpy(clean, raw_path, sizeof(clean));
    len = rt_strlen(clean);
    if (len > 5 && rt_stricmp(clean + len - 5, ".info") == 0) clean[len - 5] = '\0';
    for (i = 0; i < sd->count; i++) {
        if (rt_stricmp(sd->items[i], clean) == 0) return TRUE;
    }
    return FALSE;
}

/* "Add program": pick it, then its settings, among them what a dropped file does. */
static void add_program(McDock *dk) {
    char picked[160];
    McPinnedApp tmp;
    int hidden = hidden_pins(dk);

    if (!dk->scr) return;
    if (dk->pinned_count >= MC_MAX_PINNED) {
        tell(MC_MSG_DROP_FULL, 0, 1, MC_MAX_PINNED);
        return;
    }
    if (!prefs_mui_pick_file(dk->scr, mc_str(MC_MSG_REQ_PIN_PROGRAM),
                             "SYS:", TRUE, NULL, picked, sizeof(picked))) return;
    memset(&tmp, 0, sizeof(tmp));
    rt_strncpy(tmp.path, picked, sizeof(tmp.path));
    if (!pinned_has(dk, picked)) {
        int before = dk->pinned_count;
        name_item(&tmp);
        if (!prefs_mui_app_exists() &&
            !prefs_mui_edit_item(dk->scr, tmp.name, picked, sizeof(picked), &tmp.x)) return;
        pinned_add_internal(dk, picked);
        if (dk->pinned_count == before + 1) dk->pinned[before].x = tmp.x;
    }
    pinned_save(dk);
    dock_items_changed(dk);
    tell_no_room(dk, 1, 0, MC_MAX_PINNED, hidden);
}

void dock_handle_app_messages(McDock *dk) {
    struct AppMessage *am;
    BOOL changed = FALSE;
    BOOL sub_changed = FALSE;
    int added = 0, refused = 0, limit = MC_MAX_PINNED;
    int hidden = hidden_pins(dk);

    if (!dk->app_port) return;

    while ((am = (struct AppMessage *)GetMsg(dk->app_port)) != NULL) {
        if (am->am_Type == AMTYPE_APPWINDOW && am->am_NumArgs > 0) {
            McSubDock *sd = NULL;
            LONG i;
            int insert_at = dk->pinned_count;

            if (am->am_ID == 1 && dk->is_open && dk->win) {
                WORD dummy_pos = 0;
                insert_at = calc_drop_slot(dk, am->am_MouseX, am->am_MouseY, &dummy_pos);
            }
            if (dk->drop_mark_idx >= 0 || dk->drop_mark_drawn || dk->drop_mark_dirty) {
                dk->drop_mark_idx = -1;
                dk->drop_mark_drawn = FALSE;
                if (dk->is_open) render_dock(dk);
            }

            if (am->am_ID == 1) {
                const McPinnedApp *p = item_at(dk, am->am_MouseX, am->am_MouseY);
                /* a plugin takes the icons itself or not at all */
                McDockPlug *pl = (p && p->is_plugin) ? dplug_get(&dk->plugs, p->path) : NULL;
                if (dplug_takes(pl)) {
                    dplug_drop(pl, am->am_ArgList, am->am_NumArgs);
                    ReplyMsg((struct Message *)am);
                    continue;
                }
                if (p && !p->is_plugin && p->x.drop_mode != MC_DROP_ADD) {
                    item_drop(p->path, &p->x, am->am_ArgList, am->am_NumArgs);
                    ReplyMsg((struct Message *)am);
                    continue;
                }
            }

            if (am->am_ID == 2 && dk->sub_open) {
                UBYTE sid = am->am_UserData ? (UBYTE)am->am_UserData : dk->sub_open_id;
                sd = find_subdock(dk, sid);
            } else if (am->am_ID == 1) {
                const DockHit *hb = find_dhit(dk, am->am_MouseX, am->am_MouseY);
                if (hb && hb->kind == DHIT_WIN_ITEM &&
                    hb->index >= 0 && hb->index < dk->group_count &&
                    dk->groups[hb->index].is_subdock) {
                    sd = find_subdock(dk, dk->groups[hb->index].subdock_id);
                }
            }

            for (i = 0; i < am->am_NumArgs; i++) {
                struct WBArg *arg = &am->am_ArgList[i];
                if (arg->wa_Lock != 0) {
                    char path[160];
                    if (NameFromLock(arg->wa_Lock, (STRPTR)path, sizeof(path))) {
                        if (arg->wa_Name && arg->wa_Name[0]) {
                            AddPart((STRPTR)path, (CONST_STRPTR)arg->wa_Name, sizeof(path));
                        }
                        if (sd) {
                            if (subdock_add_item(sd, path)) {
                                sub_changed = TRUE;
                                added++;
                            } else if (!subdock_has(sd, path)) {
                                refused++;
                                limit = MC_MAX_SUB_ITEMS;
                            }
                        } else {
                            if (pinned_insert_at(dk, path, insert_at)) {
                                insert_at++;
                                added++;
                            } else if (!pinned_has(dk, path)) {
                                refused++;
                            }
                            changed = TRUE;
                        }
                    }
                }
            }
        }
        ReplyMsg((struct Message *)am);
    }

    if (changed || sub_changed) {
        pinned_save(dk);
        if (changed && !dk->is_open && dk->cfg->dock_enabled) {
            /* dropped on the edge strip: show the Dock with the new item */
            dk->slide_next = TRUE;
            dock_open(dk);
        } else if (changed && dk->is_open) {
            dock_items_changed(dk);
        }
        if (sub_changed && dk->sub_open) {
            resize_and_render_subdock(dk);
        }
    }
    if (added || refused) tell_no_room(dk, added, refused, limit, hidden);
}
