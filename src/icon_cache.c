#include "icon_cache.h"
#include "gfx_scale.h"
#include "amiga_rt.h"

#include <proto/exec.h>
#include <proto/dos.h>
#include <proto/graphics.h>
#include <proto/intuition.h>
#include <proto/icon.h>
#include <dos/dosextens.h>
#include <workbench/icon.h>
#include <workbench/workbench.h>
#include <utility/tagitem.h>
#include <utility/hooks.h>
#include <intuition/classes.h>
#include <proto/datatypes.h>
#include <proto/utility.h>
#include <datatypes/datatypes.h>
#include <datatypes/datatypesclass.h>
#include <datatypes/pictureclass.h>

extern struct ExecBase *SysBase;
extern struct GfxBase *GfxBase;
extern struct Library *IconBase;
extern struct Library *DataTypesBase;
extern struct Library *UtilityBase;

#define MAX_ICON_CACHE 64

typedef struct IconCacheSlot {
    BOOL used;
    char key[160];
    char resolved_path[160];
    struct Screen *scr;
    ULONG bg_pen;
    UWORD large_sz;
    struct BitMap *bm_large;
    struct BitMap *bm_small;
    struct BitMap *mask_large;
    struct BitMap *mask_small;
    UBYTE *rgba_large;
    UBYTE *rgba_small;
    BOOL has_icon;
    ULONG stamp;
} IconCacheSlot;

static IconCacheSlot g_icache[MAX_ICON_CACHE];
static ULONG g_istamp = 1;
static BOOL g_selected = FALSE;

static BOOL g_picture = FALSE;

void icon_cache_set_selected(BOOL selected) {
    g_selected = selected;
}

void icon_cache_set_picture(BOOL allow) {
    g_picture = allow;
}

static ULONG g_age;

ULONG icon_cache_age(void) {
    return g_age;
}

static void free_slot(IconCacheSlot *s) {
    g_age++;
    if (s->bm_large) {
        WaitBlit();
        FreeBitMap(s->bm_large);
        s->bm_large = NULL;
    }
    if (s->bm_small) {
        WaitBlit();
        FreeBitMap(s->bm_small);
        s->bm_small = NULL;
    }
    if (s->mask_large) {
        WaitBlit();
        FreeBitMap(s->mask_large);
        s->mask_large = NULL;
    }
    if (s->mask_small) {
        WaitBlit();
        FreeBitMap(s->mask_small);
        s->mask_small = NULL;
    }
    if (s->rgba_large) {
        FreeVec(s->rgba_large);
        s->rgba_large = NULL;
    }
    if (s->rgba_small) {
        FreeVec(s->rgba_small);
        s->rgba_small = NULL;
    }
    memset(s, 0, sizeof(*s));
}

void icon_cache_init(void) {
    memset(g_icache, 0, sizeof(g_icache));
    g_istamp = 1;
}

void icon_cache_shutdown(void) {
    icon_cache_clear();
}

void icon_cache_clear(void) {
    int i;
    for (i = 0; i < MAX_ICON_CACHE; i++) {
        if (g_icache[i].used) {
            free_slot(&g_icache[i]);
        }
    }
}

static struct DiskObject *try_load_icon_rec(const char *path, struct Screen *scr,
                                            char *out_path, ULONG out_len) {
    char clean[160];
    ULONG len;
    struct DiskObject *dobj;
    if (!IconBase || !path || !path[0]) return NULL;
    rt_strncpy(clean, path, sizeof(clean));
    len = rt_strlen(clean);
    if (len > 5 && rt_stricmp(clean + len - 5, ".info") == 0) {
        clean[len - 5] = '\0';
    }
    if (clean[0] == '\0') return NULL;

    if (IconBase->lib_Version >= 44) {
        struct TagItem tags[5];
        tags[0].ti_Tag  = ICONGETA_Screen;               tags[0].ti_Data = (ULONG)scr;
        tags[1].ti_Tag  = ICONGETA_FailIfUnavailable;    tags[1].ti_Data = TRUE;
        tags[2].ti_Tag  = ICONGETA_GetPaletteMappedIcon; tags[2].ti_Data = TRUE;
        tags[3].ti_Tag  = ICONGETA_GenerateImageMasks;   tags[3].ti_Data = TRUE;
        tags[4].ti_Tag  = TAG_DONE;                      tags[4].ti_Data = 0;
        dobj = GetIconTagList((CONST_STRPTR)clean, tags);
    } else {
        dobj = GetDiskObject((STRPTR)clean);
    }
    if (dobj && out_path && out_len > 0) {
        rt_strncpy(out_path, clean, out_len);
    }
    return dobj;
}

/* A file or drawer without its own .info: icon.library (v44+) hands out the default icon
 * for its type, which with DefIcons running is the type-specific one (def_jpg, ...). */
static struct DiskObject *try_load_default_icon(const char *path, struct Screen *scr) {
    struct TagItem tags[5];
    if (!IconBase || IconBase->lib_Version < 44 || !path || !path[0]) return NULL;
    tags[0].ti_Tag  = ICONGETA_Screen;               tags[0].ti_Data = (ULONG)scr;
    tags[1].ti_Tag  = ICONGETA_FailIfUnavailable;    tags[1].ti_Data = FALSE;
    tags[2].ti_Tag  = ICONGETA_GetPaletteMappedIcon; tags[2].ti_Data = TRUE;
    tags[3].ti_Tag  = ICONGETA_GenerateImageMasks;   tags[3].ti_Data = TRUE;
    tags[4].ti_Tag  = TAG_DONE;                      tags[4].ti_Data = 0;
    return GetIconTagList((CONST_STRPTR)path, tags);
}

static struct DiskObject *try_load_icon(const char *path, struct Screen *scr) {
    return try_load_icon_rec(path, scr, NULL, 0);
}

static void extract_clean_drawer_name(const char *title, char *out, ULONG max_len) {
    ULONG i = 0;
    if (!title) { out[0] = '\0'; return; }
    while (title[i] && i + 1 < max_len) {
        if (title[i] == ' ' && title[i + 1] == ' ') break;
        if (title[i] == '%') break;
        if (title[i] == '\t') break;
        out[i] = title[i];
        i++;
    }
    while (i > 0 && out[i - 1] == ' ') i--;
    out[i] = '\0';
}

static void extract_first_token(const char *s, char *out, ULONG max_len) {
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

static const char *path_basename(const char *p) {
    const char *last = p;
    if (!p) return "";
    while (*p) {
        if (*p == '/' || *p == ':') last = p + 1;
        p++;
    }
    return last;
}

static struct DiskObject *scan_volume_subdirs(const char *vol, const char *name, struct Screen *scr,
                                                char *out_path, ULONG out_len) {
    BPTR vlock;
    struct FileInfoBlock *fib;
    struct DiskObject *found = NULL;
    int scanned = 0;

    vlock = Lock((CONST_STRPTR)vol, ACCESS_READ);
    if (!vlock) return NULL;

    fib = (struct FileInfoBlock *)AllocDosObject(DOS_FIB, NULL);
    if (fib && Examine(vlock, fib)) {
        while (ExNext(vlock, fib) && scanned < 250) {
            scanned++;
            if (fib->fib_DirEntryType > 0) {
                char candidate[160];
                rt_strncpy(candidate, vol, sizeof(candidate));
                rt_strcat_safe(candidate, (const char *)fib->fib_FileName, sizeof(candidate));
                rt_strcat_safe(candidate, "/", sizeof(candidate));
                rt_strcat_safe(candidate, name, sizeof(candidate));
                found = try_load_icon_rec(candidate, scr, out_path, out_len);
                if (found) break;
            }
        }
    }
    if (fib) FreeDosObject(DOS_FIB, fib);
    UnLock(vlock);
    return found;
}

static struct DiskObject *try_app_prefixes(const char *name, struct Screen *scr,
                                           char *out_path, ULONG out_len) {
    static const char *const prefixes[] = {
        "SYS:Tools/",
        "SYS:Tools/Commodities/",
        "SYS:Utilities/",
        "SYS:System/",
        "SYS:Prefs/",
        "SYS:WBStartup/",
        "SYS:",
        "Programy:",
        NULL
    };
    char buf[160];
    char sub[64];
    int i;
    struct DiskObject *dobj;

    if (!name || !name[0]) return NULL;

    for (i = 0; prefixes[i] != NULL; i++) {
        rt_strncpy(buf, prefixes[i], sizeof(buf));
        rt_strcat_safe(buf, name, sizeof(buf));
        dobj = try_load_icon_rec(buf, scr, out_path, out_len);
        if (dobj) return dobj;
    }

    /* Programy:<name>/<name> */
    rt_strncpy(buf, "Programy:", sizeof(buf));
    rt_strcat_safe(buf, name, sizeof(buf));
    rt_strcat_safe(buf, "/", sizeof(buf));
    rt_strcat_safe(buf, name, sizeof(buf));
    dobj = try_load_icon_rec(buf, scr, out_path, out_len);
    if (dobj) return dobj;

    /* Prefix before '-', '_', '.' (e.g., PPA-MUI -> Programy:PPA/PPA-MUI) */
    for (i = 0; name[i] && i + 1 < (int)sizeof(sub); i++) {
        if (name[i] == '-' || name[i] == '_' || name[i] == '.') break;
        sub[i] = name[i];
    }
    sub[i] = '\0';
    if (sub[0] && rt_stricmp(sub, name) != 0) {
        rt_strncpy(buf, "Programy:", sizeof(buf));
        rt_strcat_safe(buf, sub, sizeof(buf));
        rt_strcat_safe(buf, "/", sizeof(buf));
        rt_strcat_safe(buf, name, sizeof(buf));
        dobj = try_load_icon_rec(buf, scr, out_path, out_len);
        if (dobj) return dobj;
    }

    /* Scan 1st-level subdirectories in Programy: and SYS: */
    dobj = scan_volume_subdirs("Programy:", name, scr, out_path, out_len);
    if (dobj) return dobj;
    return scan_volume_subdirs("SYS:", name, scr, out_path, out_len);
}

static struct DiskObject *resolve_icon_for_entry(const McWindowEntry *e, struct Screen *scr,
                                                 char *out_path, ULONG out_len) {
    struct Process *me = (struct Process *)FindTask(NULL);
    APTR old_win_ptr = NULL;
    struct DiskObject *dobj = NULL;
    char tok[64];

    if (out_path && out_len > 0) out_path[0] = '\0';
    if (me) {
        old_win_ptr = me->pr_WindowPtr;
        me->pr_WindowPtr = (APTR)-1L; /* Suppress "Please insert volume" requesters */
    }

    /* Directory Opus 5 runs its windows in tasks of their own, named dopus_* */
    if (rt_strnicmp(e->task_name, "dopus_", 6) == 0) {
        if (rt_stricmp(e->task_name, "dopus_lister") == 0) {
            dobj = try_load_icon("DOpus5:Icons/Lister", scr);
            if (!dobj) dobj = try_load_icon("ENV:Sys/def_drawer", scr);
        } else {
            dobj = try_load_icon("DOpus5:DirectoryOpus", scr);
        }
    }

    if (!dobj && e->cmd_name[0]) {
        dobj = try_load_icon_rec(e->cmd_name, scr, out_path, out_len);
        if (!dobj) {
            dobj = try_app_prefixes(path_basename(e->cmd_name), scr, out_path, out_len);
        }
    }

    if (!dobj && e->is_wb_drawer) {
        char dname[64];
        extract_clean_drawer_name(e->title, dname, sizeof(dname));
        if (dname[0]) {
            char vbuf[80];
            rt_strncpy(vbuf, dname, sizeof(vbuf));
            rt_strcat_safe(vbuf, ":Disk", sizeof(vbuf));
            dobj = try_load_icon_rec(vbuf, scr, out_path, out_len);
            if (!dobj) dobj = try_app_prefixes(dname, scr, out_path, out_len);
        }
        if (!dobj) dobj = try_load_icon("ENV:Sys/def_drawer", scr);
    }

    if (!dobj) {
        extract_first_token(e->task_name, tok, sizeof(tok));
        if (tok[0] && rt_stricmp(tok, "AmigaTask") != 0 &&
            rt_stricmp(tok, "Background") != 0 &&
            rt_stricmp(tok, "Shell") != 0 &&
            rt_stricmp(tok, "CON") != 0) {
            dobj = try_app_prefixes(tok, scr, out_path, out_len);
        }
    }

    if (!dobj && e->win_scr_title[0]) {
        extract_first_token(e->win_scr_title, tok, sizeof(tok));
        if (tok[0]) {
            dobj = try_app_prefixes(tok, scr, out_path, out_len);
        }
    }

    if (!dobj) {
        extract_first_token(e->title, tok, sizeof(tok));
        if (tok[0]) {
            if (rt_stricmp(tok, "AmigaShell") == 0 || rt_stricmp(tok, "NewShell") == 0) {
                dobj = try_load_icon_rec("SYS:System/Shell", scr, out_path, out_len);
            } else {
                dobj = try_app_prefixes(tok, scr, out_path, out_len);
            }
        }
    }

    if (!dobj) {
        dobj = try_load_icon("ENV:Sys/def_tool", scr);
    }

    if (me) {
        me->pr_WindowPtr = old_win_ptr;
    }
    return dobj;
}

static BOOL has_second_image(struct DiskObject *dobj) {
    LONG real = 0;
    if (IconBase->lib_Version >= 44) {
        struct TagItem tags[2];
        tags[0].ti_Tag = ICONCTRLA_HasRealImage2; tags[0].ti_Data = (ULONG)&real;
        tags[1].ti_Tag = TAG_DONE;                tags[1].ti_Data = 0;
        IconControlA(dobj, tags);
        return real != 0;
    }
    return (dobj->do_Gadget.Flags & GFLG_GADGHIMAGE) && dobj->do_Gadget.SelectRender;
}

static void draw_dobj_into_rp(struct DiskObject *dobj, struct RastPort *rp,
                               struct DrawInfo *dri, WORD off_x, WORD off_y) {
    if (IconBase->lib_Version >= 44) {
        struct TagItem dtags[5];
        dtags[0].ti_Tag  = ICONDRAWA_DrawInfo;        dtags[0].ti_Data = (ULONG)dri;
        dtags[1].ti_Tag  = ICONDRAWA_Borderless;      dtags[1].ti_Data = TRUE;
        dtags[2].ti_Tag  = ICONDRAWA_Frameless;       dtags[2].ti_Data = TRUE;
        dtags[3].ti_Tag  = ICONDRAWA_EraseBackground; dtags[3].ti_Data = FALSE;
        dtags[4].ti_Tag  = TAG_DONE;                  dtags[4].ti_Data = 0;
        DrawIconStateA(rp, dobj, NULL, off_x, off_y,
                       (g_selected && has_second_image(dobj)) ? IDS_SELECTED : IDS_NORMAL, dtags);
    } else if (dobj->do_Gadget.GadgetRender) {
        DrawImage(rp, (struct Image *)((g_selected && has_second_image(dobj))
                                           ? dobj->do_Gadget.SelectRender
                                           : dobj->do_Gadget.GadgetRender), 0, 0);
    }
}

static void extract_planar_mask_bits(struct BitMap *bm0, struct BitMap *bm1,
                                     struct BitMap *mask_bm, WORD iw, WORD ih) {
    WORD y;
    UWORD col;
    UWORD nbytes = (UWORD)(((UWORD)iw + 7U) >> 3);
    if (!bm0 || !bm1 || !mask_bm) return;
    if (!bm0->Planes[0] || !bm1->Planes[0] || !mask_bm->Planes[0]) return;
    if (nbytes > bm0->BytesPerRow) nbytes = bm0->BytesPerRow;
    if (nbytes > bm1->BytesPerRow) nbytes = bm1->BytesPerRow;
    if (nbytes > mask_bm->BytesPerRow) nbytes = mask_bm->BytesPerRow;

    for (y = 0; y < ih; y++) {
        const UBYTE *p0 = (const UBYTE *)bm0->Planes[0] + (ULONG)y * (ULONG)bm0->BytesPerRow;
        const UBYTE *p1 = (const UBYTE *)bm1->Planes[0] + (ULONG)y * (ULONG)bm1->BytesPerRow;
        UBYTE *pm = (UBYTE *)mask_bm->Planes[0] + (ULONG)y * (ULONG)mask_bm->BytesPerRow;
        for (col = 0; col < nbytes; col++) {
            pm[col] = (UBYTE)~(p0[col] ^ p1[col]);
        }
    }
}

static struct BitMap *render_scaled_icon(struct DiskObject *dobj, struct Screen *scr,
                                         struct DrawInfo *dri, ULONG bg_pen, UWORD target_sz,
                                         struct BitMap **out_mask) {
    struct BitMap *friend_bm = scr->RastPort.BitMap;
    BOOL rtg = gfx_is_rtg_truecolor(friend_bm);
    UWORD depth = (UWORD)GetBitMapAttr(friend_bm, BMA_DEPTH);
    struct Rectangle rect;
    WORD iw = 0, ih = 0;
    WORD off_x = 0, off_y = 0;
    struct BitMap *src_bm = NULL;
    struct BitMap *dst_bm = NULL;
    struct BitMap *src_m0 = NULL, *src_m1 = NULL;
    struct BitMap *src_mask = NULL, *dst_mask = NULL;
    struct RastPort srp, drp;
    UWORD fit_w, fit_h;

    if (out_mask) *out_mask = NULL;
    if (depth == 0 || depth > 32) depth = friend_bm->Depth;

    if (IconBase->lib_Version >= 44) {
        struct TagItem rtags[4];
        rtags[0].ti_Tag  = ICONDRAWA_DrawInfo;   rtags[0].ti_Data = (ULONG)dri;
        rtags[1].ti_Tag  = ICONDRAWA_Borderless; rtags[1].ti_Data = TRUE;
        rtags[2].ti_Tag  = ICONDRAWA_Frameless;  rtags[2].ti_Data = TRUE;
        rtags[3].ti_Tag  = TAG_DONE;             rtags[3].ti_Data = 0;
        memset(&rect, 0, sizeof(rect));
        if (GetIconRectangleA(NULL, dobj, NULL, &rect, rtags)) {
            iw = (WORD)(rect.MaxX - rect.MinX + 1);
            ih = (WORD)(rect.MaxY - rect.MinY + 1);
            off_x = (WORD)(-rect.MinX);
            off_y = (WORD)(-rect.MinY);
        }
    }
    if (iw <= 0 || ih <= 0) {
        iw = dobj->do_Gadget.Width;
        ih = dobj->do_Gadget.Height;
        off_x = 0;
        off_y = 0;
    }
    if (iw < 8) iw = 8;
    if (ih < 8) ih = 8;
    if (iw > 128) iw = 128;
    if (ih > 128) ih = 128;

    if (rtg) {
        src_bm = AllocBitMap((UWORD)iw, (UWORD)ih, depth, BMF_MINPLANES | BMF_CLEAR, friend_bm);
        dst_bm = AllocBitMap(target_sz, target_sz, depth, BMF_MINPLANES | BMF_CLEAR, friend_bm);
    } else {
        /* Standard non-interleaved planar bitmaps ensure BltMaskBitMapRastPort compatibility */
        src_bm = AllocBitMap((UWORD)iw, (UWORD)ih, depth, BMF_STANDARD | BMF_CLEAR, NULL);
        dst_bm = AllocBitMap(target_sz, target_sz, depth, BMF_STANDARD | BMF_CLEAR, NULL);
    }
    if (!src_bm || !dst_bm) {
        if (src_bm) FreeBitMap(src_bm);
        if (dst_bm) FreeBitMap(dst_bm);
        return NULL;
    }

    InitRastPort(&srp);
    srp.BitMap = src_bm;
    SetRast(&srp, bg_pen);
    draw_dobj_into_rp(dobj, &srp, dri, off_x, off_y);
    WaitBlit();

    if (!rtg && out_mask) {
        src_m0   = AllocBitMap((UWORD)iw, (UWORD)ih, depth, BMF_STANDARD | BMF_CLEAR, NULL);
        src_m1   = AllocBitMap((UWORD)iw, (UWORD)ih, depth, BMF_STANDARD | BMF_CLEAR, NULL);
        src_mask = AllocBitMap((UWORD)iw, (UWORD)ih, 1, BMF_STANDARD | BMF_CLEAR, NULL);
        dst_mask = AllocBitMap(target_sz, target_sz, 1, BMF_STANDARD | BMF_CLEAR, NULL);
        if (src_m0 && src_m1 && src_mask && dst_mask) {
            struct RastPort r0, r1;
            InitRastPort(&r0); r0.BitMap = src_m0; SetRast(&r0, 0);
            InitRastPort(&r1); r1.BitMap = src_m1; SetRast(&r1, 1);
            draw_dobj_into_rp(dobj, &r0, dri, off_x, off_y);
            draw_dobj_into_rp(dobj, &r1, dri, off_x, off_y);
            WaitBlit();
            extract_planar_mask_bits(src_m0, src_m1, src_mask, iw, ih);
        } else {
            if (dst_mask) { FreeBitMap(dst_mask); dst_mask = NULL; }
        }
        if (src_m0) FreeBitMap(src_m0);
        if (src_m1) FreeBitMap(src_m1);
        if (!dst_mask && src_mask) { FreeBitMap(src_mask); src_mask = NULL; }
    }

    InitRastPort(&drp);
    drp.BitMap = dst_bm;
    SetRast(&drp, bg_pen);

    if (iw >= ih) {
        fit_w = target_sz;
        fit_h = (UWORD)(((ULONG)target_sz * (ULONG)ih) / (ULONG)iw);
    } else {
        fit_h = target_sz;
        fit_w = (UWORD)(((ULONG)target_sz * (ULONG)iw) / (ULONG)ih);
    }
    if (fit_w < 4) fit_w = 4;
    if (fit_h < 4) fit_h = 4;

    if (fit_w == target_sz && fit_h == target_sz) {
        gfx_scale_bitmap(src_bm, (UWORD)iw, (UWORD)ih, dst_bm, target_sz, target_sz);
        if (src_mask && dst_mask) {
            gfx_scale_bitmap(src_mask, (UWORD)iw, (UWORD)ih, dst_mask, target_sz, target_sz);
        }
    } else {
        struct BitMap *tmp = AllocBitMap(fit_w, fit_h, depth,
                                         rtg ? (BMF_MINPLANES | BMF_CLEAR) : (BMF_STANDARD | BMF_CLEAR),
                                         rtg ? friend_bm : NULL);
        WORD dx = (WORD)((target_sz - fit_w) / 2);
        WORD dy = (WORD)((target_sz - fit_h) / 2);
        if (tmp) {
            gfx_scale_bitmap(src_bm, (UWORD)iw, (UWORD)ih, tmp, fit_w, fit_h);
            BltBitMap(tmp, 0, 0, dst_bm, dx, dy, fit_w, fit_h, 0xC0, 0xFF, NULL);
            WaitBlit();
            FreeBitMap(tmp);
        }
        if (src_mask && dst_mask) {
            struct BitMap *tmp_m = AllocBitMap(fit_w, fit_h, 1, BMF_STANDARD | BMF_CLEAR, NULL);
            if (tmp_m) {
                gfx_scale_bitmap(src_mask, (UWORD)iw, (UWORD)ih, tmp_m, fit_w, fit_h);
                BltBitMap(tmp_m, 0, 0, dst_mask, dx, dy, fit_w, fit_h, 0xC0, 0xFF, NULL);
                WaitBlit();
                FreeBitMap(tmp_m);
            }
        }
    }

    WaitBlit();
    FreeBitMap(src_bm);
    if (src_mask) FreeBitMap(src_mask);
    if (out_mask) *out_mask = dst_mask;
    return dst_bm;
}

static void render_icon_rgba_pair(struct DiskObject *dobj, struct Screen *scr,
                                  struct DrawInfo *dri, IconCacheSlot *slot, UWORD large_sz) {
    struct BitMap *friend_bm = scr->RastPort.BitMap;
    UWORD depth = (UWORD)GetBitMapAttr(friend_bm, BMA_DEPTH);
    struct Rectangle rect;
    WORD iw = 0, ih = 0;
    WORD off_x = 0, off_y = 0;
    struct BitMap *bm_b = NULL;
    struct BitMap *bm_w = NULL;
    struct RastPort rp_b, rp_w;
    UBYTE *rgba_l = NULL;
    UBYTE *rgba_s = NULL;

    if (!gfx_is_rtg_truecolor(friend_bm)) return;
    if (depth == 0 || depth > 32) depth = friend_bm->Depth;
    if (large_sz < 16 || large_sz > 64) large_sz = MC_ICON_LARGE_SZ;

    if (IconBase->lib_Version >= 44) {
        struct TagItem rtags[4];
        rtags[0].ti_Tag  = ICONDRAWA_DrawInfo;   rtags[0].ti_Data = (ULONG)dri;
        rtags[1].ti_Tag  = ICONDRAWA_Borderless; rtags[1].ti_Data = TRUE;
        rtags[2].ti_Tag  = ICONDRAWA_Frameless;  rtags[2].ti_Data = TRUE;
        rtags[3].ti_Tag  = TAG_DONE;             rtags[3].ti_Data = 0;
        memset(&rect, 0, sizeof(rect));
        if (GetIconRectangleA(NULL, dobj, NULL, &rect, rtags)) {
            iw = (WORD)(rect.MaxX - rect.MinX + 1);
            ih = (WORD)(rect.MaxY - rect.MinY + 1);
            off_x = (WORD)(-rect.MinX);
            off_y = (WORD)(-rect.MinY);
        }
    }
    if (iw <= 0 || ih <= 0) {
        iw = dobj->do_Gadget.Width;
        ih = dobj->do_Gadget.Height;
        off_x = 0;
        off_y = 0;
    }
    if (iw < 8) iw = 8;
    if (ih < 8) ih = 8;
    if (iw > 128) iw = 128;
    if (ih > 128) ih = 128;

    bm_b = AllocBitMap((UWORD)iw, (UWORD)ih, depth, BMF_MINPLANES | BMF_CLEAR, friend_bm);
    bm_w = AllocBitMap((UWORD)iw, (UWORD)ih, depth, BMF_MINPLANES | BMF_CLEAR, friend_bm);
    rgba_l = (UBYTE *)AllocVec((ULONG)large_sz * (ULONG)large_sz * 4UL, MEMF_PUBLIC);
    rgba_s = (UBYTE *)AllocVec((ULONG)MC_ICON_SMALL_SZ * (ULONG)MC_ICON_SMALL_SZ * 4UL, MEMF_PUBLIC);

    if (bm_b && bm_w && rgba_l && rgba_s &&
        gfx_fill_rgb_bitmap(bm_b, (UWORD)iw, (UWORD)ih, 0, 0, 0) &&
        gfx_fill_rgb_bitmap(bm_w, (UWORD)iw, (UWORD)ih, 255, 255, 255)) {

        InitRastPort(&rp_b); rp_b.BitMap = bm_b;
        InitRastPort(&rp_w); rp_w.BitMap = bm_w;

        draw_dobj_into_rp(dobj, &rp_b, dri, off_x, off_y);
        draw_dobj_into_rp(dobj, &rp_w, dri, off_x, off_y);
        WaitBlit();

        if (gfx_build_rgba_from_bw(bm_b, bm_w, (UWORD)iw, (UWORD)ih,
                                   rgba_l, large_sz, large_sz) &&
            gfx_build_rgba_from_bw(bm_b, bm_w, (UWORD)iw, (UWORD)ih,
                                   rgba_s, MC_ICON_SMALL_SZ, MC_ICON_SMALL_SZ)) {
            slot->rgba_large = rgba_l;
            slot->rgba_small = rgba_s;
            rgba_l = NULL;
            rgba_s = NULL;
        }
    }

    if (rgba_l) FreeVec(rgba_l);
    if (rgba_s) FreeVec(rgba_s);
    if (bm_b) { WaitBlit(); FreeBitMap(bm_b); }
    if (bm_w) { WaitBlit(); FreeBitMap(bm_w); }
}

/* ---- the user's own picture as an icon --------------------------------- */

#define PIC_MAX_SIDE 4096

static Object *open_picture(const char *path, struct Screen *scr, BOOL remap,
                            struct BitMapHeader **bmh) {
    struct TagItem tags[6];
    struct gpLayout gpl;
    struct TagItem gtags[2];
    Object *dto;

    if (!DataTypesBase) DataTypesBase = OpenLibrary((CONST_STRPTR)"datatypes.library", 39);
    if (!DataTypesBase || !UtilityBase) return NULL;
    tags[0].ti_Tag = DTA_SourceType;  tags[0].ti_Data = DTST_FILE;
    tags[1].ti_Tag = DTA_GroupID;     tags[1].ti_Data = GID_PICTURE;
    tags[2].ti_Tag = PDTA_Remap;      tags[2].ti_Data = remap;
    tags[3].ti_Tag = PDTA_Screen;     tags[3].ti_Data = (ULONG)scr;
    tags[4].ti_Tag = PDTA_DestMode;   tags[4].ti_Data = remap ? 0 : PMODE_V43;
    tags[5].ti_Tag = TAG_DONE;        tags[5].ti_Data = 0;
    dto = NewDTObjectA((APTR)path, tags);
    if (!dto) return NULL;
    gpl.MethodID = DTM_PROCLAYOUT;
    gpl.gpl_GInfo = NULL;
    gpl.gpl_Initial = 1;
    DoDTMethodA(dto, NULL, NULL, (Msg)&gpl);
    *bmh = NULL;
    gtags[0].ti_Tag = PDTA_BitMapHeader; gtags[0].ti_Data = (ULONG)bmh;
    gtags[1].ti_Tag = TAG_DONE;          gtags[1].ti_Data = 0;
    GetDTAttrsA(dto, gtags);
    if (!*bmh || !(*bmh)->bmh_Width || !(*bmh)->bmh_Height ||
        (*bmh)->bmh_Width > PIC_MAX_SIDE || (*bmh)->bmh_Height > PIC_MAX_SIDE) {
        DisposeDTObject(dto);
        return NULL;
    }
    return dto;
}

/* JPEG leaves a plain background slightly uneven, above all next to the shapes. */
#define BG_TOLERANCE 20

static BOOL like_background(ULONG p, ULONG key) {
    int shift;

    if ((p >> 24) != (key >> 24)) return FALSE;   /* also: already cleared */
    for (shift = 0; shift < 24; shift += 8) {
        LONG d = (LONG)((p >> shift) & 0xFF) - (LONG)((key >> shift) & 0xFF);
        if (d > BG_TOLERANCE || d < -BG_TOLERANCE) return FALSE;
    }
    return TRUE;
}

/* A picture without an alpha channel on a plain background: what is connected to
 * the border in the colour of the four corners becomes see-through. */
static void clear_background(UBYTE *argb, UWORD w, UWORD h) {
    ULONG *px = (ULONG *)argb;
    ULONG key = px[0];
    ULONG last = (ULONG)(h - 1) * w;
    LONG x, y, pass;
    BOOL changed = TRUE;

    if (!like_background(px[w - 1], key) || !like_background(px[last], key) ||
        !like_background(px[last + w - 1], key)) return;
    for (x = 0; x < w; x++) {
        if (like_background(px[x], key)) px[x] = 0;
        if (like_background(px[last + x], key)) px[last + x] = 0;
    }
    for (y = 0; y < h; y++) {
        if (like_background(px[(ULONG)y * w], key)) px[(ULONG)y * w] = 0;
        if (like_background(px[(ULONG)y * w + w - 1], key)) px[(ULONG)y * w + w - 1] = 0;
    }
    for (pass = 0; changed && pass < 8; pass++) {
        changed = FALSE;
        for (y = 1; y < h - 1; y++) {
            ULONG *row = px + (ULONG)y * w;
            for (x = 1; x < w - 1; x++) {
                if ((!row[x - 1] || !row[x - (LONG)w]) && like_background(row[x], key)) {
                    row[x] = 0;
                    changed = TRUE;
                }
            }
        }
        for (y = h - 2; y > 0; y--) {
            ULONG *row = px + (ULONG)y * w;
            for (x = w - 2; x > 0; x--) {
                if ((!row[x + 1] || !row[x + w]) && like_background(row[x], key)) {
                    row[x] = 0;
                    changed = TRUE;
                }
            }
        }
    }
}

static UBYTE *read_argb(const char *path, struct Screen *scr, UWORD *out_w, UWORD *out_h) {
    struct BitMapHeader *bmh;
    struct pdtBlitPixelArray msg;
    Object *dto = open_picture(path, scr, FALSE, &bmh);
    UBYTE *argb;
    UWORD w, h;
    ULONG n, k;
    BOOL alpha, any = FALSE;

    if (!dto) return NULL;
    w = bmh->bmh_Width;
    h = bmh->bmh_Height;
    n = (ULONG)w * h;
    alpha = (bmh->bmh_Masking == mskHasAlpha);
    argb = (UBYTE *)AllocVec(n * 4UL, MEMF_ANY);
    if (argb) {
        msg.MethodID = PDTM_READPIXELARRAY;
        msg.pbpa_PixelData = argb;
        msg.pbpa_PixelFormat = PBPAFMT_ARGB;
        msg.pbpa_PixelArrayMod = (ULONG)w * 4UL;
        msg.pbpa_Left = 0;
        msg.pbpa_Top = 0;
        msg.pbpa_Width = w;
        msg.pbpa_Height = h;
        /* Not DoDTMethodA(): like DoGadgetMethodA() it stores a GadgetInfo pointer in
         * the second longword of the message, which here is the pixel buffer. */
        if (!CallHookPkt(&OCLASS(dto)->cl_Dispatcher, dto, &msg)) {
            FreeVec(argb);
            argb = NULL;
        }
    }
    DisposeDTObject(dto);
    if (!argb) return NULL;
    if (alpha) {
        for (k = 0; k < n && !any; k++) any = (argb[k * 4] != 0);
    }
    if (!any) {
        for (k = 0; k < n; k++) argb[k * 4] = 255;
        clear_background(argb, w, h);
    }
    *out_w = w;
    *out_h = h;
    return argb;
}

static void fit_box(UWORD w, UWORD h, UWORD sz, UWORD *fw, UWORD *fh) {
    if (w >= h) {
        *fw = sz;
        *fh = (UWORD)(((ULONG)sz * h) / w);
    } else {
        *fh = sz;
        *fw = (UWORD)(((ULONG)sz * w) / h);
    }
    if (!*fw) *fw = 1;
    if (!*fh) *fh = 1;
}

/* Area average into a sz x sz premultiplied RGBA square, the picture centred. */
static UBYTE *scale_to_rgba(const UBYTE *argb, UWORD w, UWORD h, UWORD sz) {
    UBYTE *out = (UBYTE *)AllocVec((ULONG)sz * sz * 4UL, MEMF_PUBLIC | MEMF_CLEAR);
    UWORD fw, fh, dx, dy;

    if (!out) return NULL;
    fit_box(w, h, sz, &fw, &fh);
    for (dy = 0; dy < fh; dy++) {
        ULONG y0 = (ULONG)dy * h / fh, y1 = (ULONG)(dy + 1) * h / fh, x, y;
        UBYTE *d = out + ((ULONG)((sz - fh) / 2 + dy) * sz + (sz - fw) / 2) * 4UL;
        if (y1 <= y0) y1 = y0 + 1;
        for (dx = 0; dx < fw; dx++, d += 4) {
            ULONG x0 = (ULONG)dx * w / fw, x1 = (ULONG)(dx + 1) * w / fw;
            ULONG r = 0, g = 0, b = 0, a = 0, count;
            if (x1 <= x0) x1 = x0 + 1;
            count = (x1 - x0) * (y1 - y0);
            for (y = y0; y < y1; y++) {
                const UBYTE *s = argb + (y * w + x0) * 4UL;
                for (x = x0; x < x1; x++, s += 4) {
                    ULONG sa = s[0];
                    a += sa;
                    r += s[1] * sa;
                    g += s[2] * sa;
                    b += s[3] * sa;
                }
            }
            d[0] = (UBYTE)rt_div255(r / count);
            d[1] = (UBYTE)rt_div255(g / count);
            d[2] = (UBYTE)rt_div255(b / count);
            d[3] = (UBYTE)(a / count);
        }
    }
    return out;
}

/* The opaque form, for what does not blend: the picture over the background pen. */
static struct BitMap *flatten_rgba(const UBYTE *rgba, UWORD sz, struct Screen *scr,
                                   ULONG bg_pen) {
    struct BitMap *friend_bm = scr->RastPort.BitMap;
    UBYTE *rgb = (UBYTE *)AllocVec((ULONG)sz * sz * 3UL, MEMF_PUBLIC);
    struct BitMap *bm = AllocBitMap(sz, sz, GetBitMapAttr(friend_bm, BMA_DEPTH),
                                    BMF_MINPLANES | BMF_CLEAR, friend_bm);
    ULONG bg[3], k;

    if (rgb && bm) {
        struct RastPort rp;
        GetRGB32(scr->ViewPort.ColorMap, bg_pen, 1, bg);
        for (k = 0; k < (ULONG)sz * sz; k++) {
            const UBYTE *s = rgba + k * 4UL;
            UBYTE *d = rgb + k * 3UL;
            ULONG inv = 255UL - s[3];
            int c;
            for (c = 0; c < 3; c++) {
                ULONG v = s[c] + rt_div255((bg[c] >> 24) * inv);
                d[c] = (UBYTE)(v > 255UL ? 255UL : v);
            }
        }
        InitRastPort(&rp);
        rp.BitMap = bm;
        gfx_write_rgb(rgb, (UWORD)(sz * 3), &rp, 0, 0, sz, sz);
    }
    if (rgb) FreeVec(rgb);
    return bm;
}

/* Planar screens: remapped to the screen's pens, the whole picture rectangle opaque. */
static struct BitMap *planar_picture(struct BitMap *src, UWORD w, UWORD h, struct Screen *scr,
                                     ULONG bg_pen, UWORD sz, struct BitMap **out_mask) {
    UWORD depth = (UWORD)GetBitMapAttr(scr->RastPort.BitMap, BMA_DEPTH);
    struct BitMap *dst = AllocBitMap(sz, sz, depth, BMF_STANDARD | BMF_CLEAR, NULL);
    struct BitMap *mask = AllocBitMap(sz, sz, 1, BMF_STANDARD | BMF_CLEAR, NULL);
    struct BitMap *tmp;
    UWORD fw, fh;

    fit_box(w, h, sz, &fw, &fh);
    tmp = AllocBitMap(fw, fh, depth, BMF_STANDARD | BMF_CLEAR, NULL);
    if (dst && mask && tmp) {
        struct RastPort rp;
        UWORD ox = (UWORD)((sz - fw) / 2), oy = (UWORD)((sz - fh) / 2);
        InitRastPort(&rp);
        rp.BitMap = dst;
        SetRast(&rp, bg_pen);
        gfx_scale_bitmap(src, w, h, tmp, fw, fh);
        BltBitMap(tmp, 0, 0, dst, ox, oy, fw, fh, 0xC0, 0xFF, NULL);
        rp.BitMap = mask;
        SetAPen(&rp, 1);
        RectFill(&rp, ox, oy, ox + fw - 1, oy + fh - 1);
    }
    WaitBlit();
    if (tmp) FreeBitMap(tmp);
    *out_mask = mask;
    return dst;
}

/* FALSE if the file is not a picture; the icon is then looked up as usual. */
static BOOL load_picture(const char *path, struct Screen *scr, ULONG bg_pen,
                         UWORD large_sz, IconCacheSlot *slot) {
    ULONG len = rt_strlen(path);

    if (len >= 5 && rt_stricmp(path + len - 5, ".info") == 0) return FALSE;

    if (gfx_is_rtg_truecolor(scr->RastPort.BitMap)) {
        UWORD w = 0, h = 0;
        UBYTE *argb = read_argb(path, scr, &w, &h);
        if (!argb) return FALSE;
        slot->rgba_large = scale_to_rgba(argb, w, h, large_sz);
        slot->rgba_small = scale_to_rgba(argb, w, h, MC_ICON_SMALL_SZ);
        FreeVec(argb);
        if (slot->rgba_large) slot->bm_large = flatten_rgba(slot->rgba_large, large_sz, scr, bg_pen);
        if (slot->rgba_small) slot->bm_small = flatten_rgba(slot->rgba_small, MC_ICON_SMALL_SZ, scr, bg_pen);
    } else {
        struct BitMapHeader *bmh;
        struct BitMap *pic = NULL;
        struct TagItem gtags[2];
        Object *dto = open_picture(path, scr, TRUE, &bmh);
        if (!dto) return FALSE;
        gtags[0].ti_Tag = PDTA_DestBitMap; gtags[0].ti_Data = (ULONG)&pic;
        gtags[1].ti_Tag = TAG_DONE;        gtags[1].ti_Data = 0;
        GetDTAttrsA(dto, gtags);
        if (!pic) {
            gtags[0].ti_Tag = PDTA_BitMap;
            GetDTAttrsA(dto, gtags);
        }
        if (pic) {
            slot->bm_large = planar_picture(pic, bmh->bmh_Width, bmh->bmh_Height, scr, bg_pen,
                                            large_sz, &slot->mask_large);
            slot->bm_small = planar_picture(pic, bmh->bmh_Width, bmh->bmh_Height, scr, bg_pen,
                                            MC_ICON_SMALL_SZ, &slot->mask_small);
        }
        DisposeDTObject(dto);
    }
    slot->has_icon = (slot->bm_large != NULL || slot->bm_small != NULL);
    return slot->has_icon;
}

static void build_cache_key(const McWindowEntry *e, char *key, ULONG max_len) {
    if (rt_strnicmp(e->task_name, "dopus_", 6) == 0) {
        /* one icon for all listers, whatever their titles say */
        rt_strncpy(key, "DOPUS:", max_len);
        rt_strcat_safe(key, e->task_name, max_len);
    } else if (e->is_wb_drawer) {
        char dname[64];
        extract_clean_drawer_name(e->title, dname, sizeof(dname));
        rt_strncpy(key, "WB:", max_len);
        rt_strcat_safe(key, dname, max_len);
    } else if (e->cmd_name[0]) {
        rt_strncpy(key, "CMD:", max_len);
        rt_strcat_safe(key, e->cmd_name, max_len);
    } else {
        char tok[48];
        if (e->win_scr_title[0]) {
            extract_first_token(e->win_scr_title, tok, sizeof(tok));
        } else {
            extract_first_token(e->title, tok, sizeof(tok));
        }
        rt_strncpy(key, "APP:", max_len);
        rt_strcat_safe(key, e->task_name, max_len);
        rt_strcat_safe(key, "|", max_len);
        rt_strcat_safe(key, tok, max_len);
    }
}

static IconCacheSlot *alloc_slot_for_key(const char *key, struct Screen *scr,
                                         ULONG bg_pen, UWORD large_sz, BOOL *hit) {
    int i;
    int free_idx = -1;
    int oldest_idx = 0;
    ULONG oldest_stamp = 0xFFFFFFFFUL;

    for (i = 0; i < MAX_ICON_CACHE; i++) {
        if (g_icache[i].used) {
            if (g_icache[i].scr == scr &&
                g_icache[i].bg_pen == bg_pen &&
                g_icache[i].large_sz == large_sz &&
                rt_strcmp(g_icache[i].key, key) == 0) {
                g_icache[i].stamp = g_istamp++;
                *hit = TRUE;
                return &g_icache[i];
            }
            if (g_icache[i].stamp < oldest_stamp) {
                oldest_stamp = g_icache[i].stamp;
                oldest_idx = i;
            }
        } else if (free_idx < 0) {
            free_idx = i;
        }
    }

    *hit = FALSE;
    if (free_idx >= 0) return &g_icache[free_idx];
    free_slot(&g_icache[oldest_idx]);
    return &g_icache[oldest_idx];
}

static void fill_out_from_slot(const IconCacheSlot *slot, McCachedIcon *out) {
    out->bm_large = slot->bm_large;
    out->bm_small = slot->bm_small;
    out->mask_large = slot->mask_large;
    out->mask_small = slot->mask_small;
    out->rgba_large = slot->rgba_large;
    out->rgba_small = slot->rgba_small;
    out->large_sz = slot->large_sz;
    out->has_icon = slot->has_icon;
    rt_strncpy(out->resolved_path, slot->resolved_path, sizeof(out->resolved_path));
}

void icon_cache_get_sized(const McWindowEntry *entry, struct Screen *scr,
                          struct DrawInfo *dri, ULONG bg_pen,
                          UWORD large_sz, McCachedIcon *out) {
    char key[160];
    BOOL hit = FALSE;
    IconCacheSlot *slot;
    struct DiskObject *dobj;

    memset(out, 0, sizeof(*out));
    if (!entry || !scr || !IconBase) return;
    if (large_sz < 16 || large_sz > 64) large_sz = MC_ICON_LARGE_SZ;

    build_cache_key(entry, key, sizeof(key));
    if (g_selected) rt_strcat_safe(key, "|SEL", sizeof(key));
    slot = alloc_slot_for_key(key, scr, bg_pen, large_sz, &hit);
    if (hit) {
        fill_out_from_slot(slot, out);
        return;
    }

    dobj = resolve_icon_for_entry(entry, scr, slot->resolved_path, sizeof(slot->resolved_path));
    slot->used = TRUE;
    rt_strncpy(slot->key, key, sizeof(slot->key));
    slot->scr = scr;
    slot->bg_pen = bg_pen;
    slot->large_sz = large_sz;
    slot->stamp = g_istamp++;

    if (dobj) {
        slot->bm_large = render_scaled_icon(dobj, scr, dri, bg_pen, large_sz, &slot->mask_large);
        slot->bm_small = render_scaled_icon(dobj, scr, dri, bg_pen, MC_ICON_SMALL_SZ, &slot->mask_small);
        render_icon_rgba_pair(dobj, scr, dri, slot, large_sz);
        slot->has_icon = (slot->bm_large != NULL || slot->bm_small != NULL);
        FreeDiskObject(dobj);
    }

    fill_out_from_slot(slot, out);
}

void icon_cache_get(const McWindowEntry *entry, struct Screen *scr,
                    struct DrawInfo *dri, ULONG bg_pen, McCachedIcon *out) {
    icon_cache_get_sized(entry, scr, dri, bg_pen, MC_ICON_LARGE_SZ, out);
}

void icon_cache_get_by_path_sized(const char *path, struct Screen *scr,
                                    struct DrawInfo *dri, ULONG bg_pen,
                                    UWORD large_sz, McCachedIcon *out) {
    char key[160];
    BOOL hit = FALSE;
    IconCacheSlot *slot;
    struct DiskObject *dobj = NULL;
    struct Process *me;
    APTR old_win_ptr = NULL;

    memset(out, 0, sizeof(*out));
    if (!path || !path[0] || !scr || !IconBase) return;
    if (large_sz < 8 || large_sz > 64) large_sz = MC_ICON_LARGE_SZ;

    rt_strncpy(key, g_picture ? "PIC:" : "PATH:", sizeof(key));
    rt_strcat_safe(key, path, sizeof(key));
    if (g_selected) rt_strcat_safe(key, "|SEL", sizeof(key));

    slot = alloc_slot_for_key(key, scr, bg_pen, large_sz, &hit);
    if (hit) {
        fill_out_from_slot(slot, out);
        return;
    }

    me = (struct Process *)FindTask(NULL);
    if (me) {
        old_win_ptr = me->pr_WindowPtr;
        me->pr_WindowPtr = (APTR)-1L;
    }
    if (g_picture && load_picture(path, scr, bg_pen, large_sz, slot)) {
        if (me) me->pr_WindowPtr = old_win_ptr;
        slot->used = TRUE;
        rt_strncpy(slot->key, key, sizeof(slot->key));
        rt_strncpy(slot->resolved_path, path, sizeof(slot->resolved_path));
        slot->scr = scr;
        slot->bg_pen = bg_pen;
        slot->large_sz = large_sz;
        slot->stamp = g_istamp++;
        fill_out_from_slot(slot, out);
        return;
    }
    /* A disk keeps its icon in Disk.info; asking for "Name:" itself gives a drawer. */
    if (path[rt_strlen(path) - 1] == ':' && rt_strnicmp(path, "SUBDOCK:", 8) != 0) {
        char vbuf[160];
        rt_strncpy(vbuf, path, sizeof(vbuf));
        rt_strcat_safe(vbuf, "Disk", sizeof(vbuf));
        dobj = try_load_icon_rec(vbuf, scr, NULL, 0);
        if (!dobj) dobj = try_load_icon("ENV:Sys/def_disk", scr);
        if (dobj) rt_strncpy(slot->resolved_path, path, sizeof(slot->resolved_path));
    }
    if (!dobj) {
        dobj = try_load_icon_rec(path, scr, slot->resolved_path, sizeof(slot->resolved_path));
    }
    if (!dobj && rt_strnicmp(path, "SUBDOCK:", 8) != 0) {
        dobj = try_load_default_icon(path, scr);
        if (dobj) rt_strncpy(slot->resolved_path, path, sizeof(slot->resolved_path));
    }
    if (!dobj) {
        dobj = try_load_icon("ENV:Sys/def_drawer", scr);
        if (!dobj || rt_strnicmp(path, "SUBDOCK:", 8) != 0) {
            if (dobj) { FreeDiskObject(dobj); dobj = NULL; }
            dobj = try_load_icon("ENV:Sys/def_tool", scr);
        }
        rt_strncpy(slot->resolved_path, path, sizeof(slot->resolved_path));
    }
    if (me) {
        me->pr_WindowPtr = old_win_ptr;
    }

    slot->used = TRUE;
    rt_strncpy(slot->key, key, sizeof(slot->key));
    slot->scr = scr;
    slot->bg_pen = bg_pen;
    slot->large_sz = large_sz;
    slot->stamp = g_istamp++;

    if (dobj) {
        slot->bm_large = render_scaled_icon(dobj, scr, dri, bg_pen, large_sz, &slot->mask_large);
        slot->bm_small = render_scaled_icon(dobj, scr, dri, bg_pen, MC_ICON_SMALL_SZ, &slot->mask_small);
        render_icon_rgba_pair(dobj, scr, dri, slot, large_sz);
        slot->has_icon = (slot->bm_large != NULL || slot->bm_small != NULL);
        FreeDiskObject(dobj);
    }

    fill_out_from_slot(slot, out);
}

void icon_cache_get_by_path(const char *path, struct Screen *scr,
                            struct DrawInfo *dri, ULONG bg_pen, McCachedIcon *out) {
    icon_cache_get_by_path_sized(path, scr, dri, bg_pen, MC_ICON_LARGE_SZ, out);
}

UBYTE *icon_read_picture(const char *path, struct Screen *scr, UWORD *w, UWORD *h) {
    struct Process *me = (struct Process *)FindTask(NULL);
    APTR old_wp = me->pr_WindowPtr;
    UBYTE *argb;

    me->pr_WindowPtr = (APTR)-1L;
    argb = read_argb(path, scr, w, h);
    me->pr_WindowPtr = old_wp;
    return argb;
}

struct BitMap *icon_flatten_rgba(const UBYTE *rgba, UWORD sz, struct Screen *scr, ULONG bg_pen) {
    return flatten_rgba(rgba, sz, scr, bg_pen);
}
