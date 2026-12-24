/* DigitalClock.mcdock: hours above, minutes below; or, chosen in the menu of the icon,
 * the time and the date written straight on the Dock, in a font of the system if one is
 * chosen. Only the letters it needs are kept, in a file next to the settings, so neither
 * the Dock nor the start of the Amiga has to wait for the font. Needs API 3. */
#include "mcdock_proc.h"
#include "mcdock_type.h"

#include <diskfont/diskfont.h>
#include <exec/memory.h>
#include <graphics/text.h>
#include <libraries/asl.h>
#include <proto/asl.h>
#include <proto/diskfont.h>
#include <proto/dos.h>
#include <proto/exec.h>
#include <proto/graphics.h>

const char mcdock_name[] = "DigitalClock.mcdock";
const char mcdock_id[] = "DigitalClock.mcdock 1.1 (24.12.2026)\r\n";

#define VAR_NAME "Amigravity.digitalclock"
#define FONT_VAR "Amigravity.digitalclock.font"

struct Library *AslBase, *DiskfontBase;
struct GfxBase *GfxBase;

typedef struct Digital {
    LONG minute, day;
    UWORD font;                  /* the g_change it was drawn with */
    BOOL plain;
} Digital;

static BOOL g_polish;
static MtFont *g_font;           /* NULL: the built-in letters */
static MtFont *volatile g_made;  /* from the process, for the Dock's task to take over */
static UWORD g_change;
static McProc g_proc;
static struct FontRequester *volatile g_req;

/* ---- a font of the system ------------------------------------------------ */

static MtFont *font_load(void) {
    BPTR fh = Open((CONST_STRPTR)"ENVARC:" FONT_VAR, MODE_OLDFILE);
    MtFont *f = NULL;
    LONG size, i;

    if (!fh) return NULL;
    Seek(fh, 0, OFFSET_END);
    size = Seek(fh, 0, OFFSET_BEGINNING);
    if (size > (LONG)sizeof(MtFont) && size < 200000 && (f = AllocVec(size, MEMF_PUBLIC)) != NULL) {
        BOOL ok = (BOOL)(Read(fh, f, size) == size && f->magic == MT_MAGIC && f->cap && f->height &&
                         f->height < 256 && f->bytes <= (ULONG)size - sizeof(MtFont));
        for (i = 0; ok && i < MT_COUNT; i++) {
            ok = (BOOL)(f->width[i] < 256 && f->off[i] <= f->bytes &&
                        ((ULONG)f->width[i] * f->height + 1) / 2 <= f->bytes - f->off[i]);
        }
        if (!ok) { FreeVec(f); f = NULL; }
    }
    Close(fh);
    return f;
}

static void font_save(const MtFont *f) {
    BPTR fh = Open((CONST_STRPTR)"ENVARC:" FONT_VAR, MODE_NEWFILE);
    LONG size = (LONG)(sizeof(MtFont) + f->bytes);
    BOOL ok;
    if (!fh) return;
    ok = (BOOL)(Write(fh, (APTR)f, size) == size);
    Close(fh);
    if (!ok) DeleteFile((CONST_STRPTR)"ENVARC:" FONT_VAR);
}

typedef struct Glyph {
    LONG at, bits, left, width;  /* where it is in the strike; left: free pixels before it */
} Glyph;

static void glyph(const struct TextFont *tf, UBYTE ch, Glyph *g) {
    LONG n = (ch >= tf->tf_LoChar && ch <= tf->tf_HiChar) ? ch - tf->tf_LoChar : tf->tf_HiChar - tf->tf_LoChar + 1;
    ULONG loc = ((const ULONG *)tf->tf_CharLoc)[n];
    LONG kern = tf->tf_CharKern ? ((const WORD *)tf->tf_CharKern)[n] : 0;
    LONG step = kern + (tf->tf_CharSpace ? ((const WORD *)tf->tf_CharSpace)[n] : (LONG)tf->tf_XSize);

    g->at = (LONG)(loc >> 16);
    g->bits = (LONG)(loc & 0xFFFF);
    g->left = kern > 0 ? kern : 0;
    g->width = step > g->left + g->bits ? step : g->left + g->bits;
    if (g->width < 1) g->width = 1;
}

static BOOL dot(const struct TextFont *tf, const Glyph *g, LONG x, LONG y) {
    LONG byte, i;
    UBYTE mask;
    x -= g->left;
    if (x < 0 || x >= g->bits || y >= tf->tf_YSize) return FALSE;
    x += g->at;
    byte = y * tf->tf_Modulo + (x >> 3);
    mask = (UBYTE)(0x80 >> (x & 7));
    if (tf->tf_Style & FSF_COLORFONT) {
        const struct ColorTextFont *cf = (const struct ColorTextFont *)tf;
        for (i = 0; i < 8; i++) {
            if (cf->ctf_CharData[i] && (((const UBYTE *)cf->ctf_CharData[i])[byte] & mask)) return TRUE;
        }
        return FALSE;
    }
    return (BOOL)((((const UBYTE *)tf->tf_CharData)[byte] & mask) != 0);
}

/* shrink: so many pixels of the font, each way, make one here, with soft edges. */
static MtFont *font_make(const struct TextFont *tf, LONG shrink) {
    LONG h = (tf->tf_YSize + shrink - 1) / shrink, i, x, y, u, v, top = -1, end = 0;
    ULONG bytes = 0;
    MtFont *f;
    Glyph g;

    if (h > 255) return NULL;
    for (i = 0; i < MT_COUNT; i++) {
        glyph(tf, mt_char(i), &g);
        x = (g.width + shrink - 1) / shrink;
        if (x > 255) return NULL;
        bytes += (ULONG)(x * h + 1) / 2;
    }
    f = AllocVec(sizeof(MtFont) + bytes, MEMF_PUBLIC | MEMF_CLEAR);
    if (!f) return NULL;
    f->magic = MT_MAGIC;
    f->bytes = bytes;
    f->height = (UWORD)h;
    bytes = 0;
    for (i = 0; i < MT_COUNT; i++) {
        LONG w, at = 0;
        glyph(tf, mt_char(i), &g);
        w = (g.width + shrink - 1) / shrink;
        f->width[i] = (UWORD)w;
        f->off[i] = bytes;
        for (y = 0; y < h; y++) {
            BOOL any = FALSE;
            for (x = 0; x < w; x++, at++) {
                LONG n = 0;
                for (v = 0; v < shrink; v++) {
                    for (u = 0; u < shrink; u++) n += dot(tf, &g, x * shrink + u, y * shrink + v);
                }
                if (!n) continue;
                any = TRUE;
                n = n * 15 / (shrink * shrink);
                f->data[bytes + (at >> 1)] |= (UBYTE)((at & 1) ? n : n << 4);
            }
            if (i == 0 && any) { if (top < 0) top = y; end = y + 1; }     /* the zero gives the size */
        }
        bytes += (ULONG)(w * h + 1) / 2;
    }
    if (top < 0) { FreeVec(f); return NULL; }
    f->cap = (UWORD)(end - top);
    f->base = (UWORD)end;
    return f;
}

/* An outline font can be had in any size, others only look right in their own. */
static BOOL is_outline(const char *name) {
    char path[80];
    UWORD id = 0;
    BPTR fh;
    path[0] = '\0';
    mp_add(path, "FONTS:", sizeof(path));
    mp_add(path, name, sizeof(path));
    fh = Open((CONST_STRPTR)path, MODE_OLDFILE);
    if (!fh) return FALSE;
    if (Read(fh, &id, 2) != 2) id = 0;
    Close(fh);
    return (BOOL)(id == OFCH_ID);
}

#define BIG 72

static MtFont *font_from(const char *name, UWORD ysize) {
    struct TextAttr ta;
    struct TextFont *tf;
    MtFont *f;
    BOOL outline = is_outline(name);
    UWORD height;

    ta.ta_Name = (STRPTR)name;
    ta.ta_YSize = outline ? BIG : ysize;
    ta.ta_Style = 0;
    ta.ta_Flags = outline ? FPF_DISKFONT : FPF_DISKFONT | FPF_ROMFONT | FPF_DESIGNED;   /* not a scaled one */
    tf = OpenDiskFont(&ta);
    if (!tf) return NULL;
    f = font_make(tf, (outline && tf->tf_YSize >= BIG / 2) ? 2 : 1);
    height = tf->tf_YSize;
    CloseFont(tf);
    if (!f) return NULL;
    mp_add(f->name, name, sizeof(f->name));
    f->ysize = outline ? ysize : height;
    return f;
}

static void choose(McProc *p) {
    struct TagItem t[5];
    struct FontRequester *fr;
    char name[64];
    UWORD ysize;

    name[0] = '\0';
    Forbid();                    /* the Dock's task may free it */
    mp_add(name, g_font ? g_font->name : "topaz.font", sizeof(name));
    ysize = g_font ? g_font->ysize : 8;
    Permit();
    AslBase = OpenLibrary((CONST_STRPTR)"asl.library", 38);
    DiskfontBase = OpenLibrary((CONST_STRPTR)"diskfont.library", 38);
    GfxBase = (struct GfxBase *)OpenLibrary((CONST_STRPTR)"graphics.library", 39);
    t[0].ti_Tag = ASLFO_TitleText;     t[0].ti_Data = (ULONG)(g_polish ? "Czcionka zegara" : "Font of the clock");
    t[1].ti_Tag = ASLFO_InitialName;   t[1].ti_Data = (ULONG)name;
    t[2].ti_Tag = ASLFO_InitialSize;   t[2].ti_Data = ysize;
    t[3].ti_Tag = ASLFO_MaxHeight;     t[3].ti_Data = 128;
    t[4].ti_Tag = TAG_DONE;            t[4].ti_Data = 0;
    if (AslBase && DiskfontBase && GfxBase && (fr = AllocAslRequest(ASL_FontRequest, t)) != NULL) {
        BOOL ok;
        g_req = fr;
        ok = (BOOL)(!p->quit && AslRequest(fr, NULL));
        g_req = NULL;
        if (ok && !p->quit && fr->fo_Attr.ta_Name && mp_len((const char *)fr->fo_Attr.ta_Name) < sizeof(name)) {
            MtFont *f, *old;
            name[0] = '\0';
            mp_add(name, (const char *)fr->fo_Attr.ta_Name, sizeof(name));
            ysize = fr->fo_Attr.ta_YSize;
            f = font_from(name, ysize);
            if (f) {
                font_save(f);
                Forbid();
                old = g_made;
                g_made = f;
                Permit();
                if (old) FreeVec(old);
            } else if (!p->quit) {
                mp_ask(p, g_polish ? "Zegar" : "Clock",
                       g_polish ? "Tej czcionki nie da si\352 u\277y\346 w zegarze."
                                : "This font cannot be used for the clock.", "_OK", NULL);
            }
        }
        FreeAslRequest(fr);
    }
    if (GfxBase) CloseLibrary((struct Library *)GfxBase);
    if (DiskfontBase) CloseLibrary(DiskfontBase);
    if (AslBase) CloseLibrary(AslBase);
    GfxBase = NULL; DiskfontBase = NULL; AslBase = NULL;
}

ULONG mcdock_lib_init(void) {
    g_polish = mcdock_polish();
    if (!mp_libs_open()) return FALSE;
    g_font = font_load();
    return TRUE;
}

void mcdock_lib_exit(void) {
    if (g_proc.alive) {
        Forbid();                /* before 45 the user has to close the requester */
        g_proc.quit = TRUE;
        if (g_req && AslBase->lib_Version >= 45) AbortAslRequest(g_req);
        Permit();
        mp_stop(&g_proc);
    }
    if (g_made) FreeVec(g_made);
    if (g_font) FreeVec(g_font);
    g_made = g_font = NULL;
    mp_libs_close();
}

static BOOL look(Digital *k) {
    struct DateStamp ds;
    DateStamp(&ds);
    if (ds.ds_Minute == k->minute && ds.ds_Days == k->day) return FALSE;
    k->minute = ds.ds_Minute;
    k->day = ds.ds_Days;
    return TRUE;
}

ULONG mcdock_create(void) {
    Digital *k = AllocVec(sizeof(Digital), MEMF_PUBLIC | MEMF_CLEAR);
    char v[8];
    if (!k) return 0;
    if (mp_load(VAR_NAME, v, sizeof(v))) k->plain = (BOOL)(v[0] == '1');
    look(k);
    return (ULONG)k;
}

void mcdock_dispose(ULONG inst) { FreeVec((APTR)inst); }
ULONG mcdock_tick(ULONG inst) {
    Digital *k = (Digital *)inst;
    BOOL again = look(k);
    if (g_made) {
        MtFont *old = g_font;
        Forbid();
        g_font = g_made;
        g_made = NULL;
        Permit();
        if (old) FreeVec(old);
        g_change++;
    }
    if (k->font != g_change) {
        k->font = g_change;
        if (k->plain) again = TRUE;
    }
    return again;
}
ULONG mcdock_click(ULONG inst) { return MCDOCK_CLICK_OPEN; }
ULONG mcdock_live(ULONG inst, struct McDockFrame *f) { return 0; }
ULONG mcdock_drop(ULONG inst, const struct McDockDrop *d) { return 0; }
ULONG mcdock_open(ULONG inst, char *buf, ULONG size) { return 0; }

static void clock_text(LONG minute, char *t) {
    t[0] = (char)('0' + minute / 600);
    t[1] = (char)('0' + minute / 60 % 10);
    t[2] = ':';
    t[3] = (char)('0' + minute % 60 / 10);
    t[4] = (char)('0' + minute % 10);
    t[5] = '\0';
}

/* Days since 1 January 1978 to "26 Oct". */
static void date_text(LONG days, char *t, ULONG size) {
    static const UBYTE len[12] = { 31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31 };
    static const char *const en[12] = { "Jan", "Feb", "Mar", "Apr", "May", "Jun",
                                        "Jul", "Aug", "Sep", "Oct", "Nov", "Dec" };
    static const char *const pl[12] = { "sty", "lut", "mar", "kwi", "maj", "cze",
                                        "lip", "sie", "wrz", "pa\274", "lis", "gru" };
    LONG y = 1978, m = 0;
    for (;;) {
        LONG n = 365 + ((y % 4 == 0 && y % 100 != 0) || y % 400 == 0);
        if (days < n) break;
        days -= n;
        y++;
    }
    for (;;) {
        LONG n = len[m] + (m == 1 && ((y % 4 == 0 && y % 100 != 0) || y % 400 == 0));
        if (days < n) break;
        days -= n;
        m++;
    }
    t[0] = '\0';
    mp_add_num(t, days + 1, size);
    mp_add(t, " ", size);
    mp_add(t, g_polish ? pl[m] : en[m], size);
}

void mcdock_text(ULONG inst, char *buf, ULONG size) {
    Digital *k = (Digital *)inst;
    char d[16];
    if (size < 24) return;
    clock_text(k->minute, buf);
    date_text(k->day, d, sizeof(d));
    mp_add(buf, ", ", size);
    mp_add(buf, d, size);
}

/* Smaller when a wide font would not fit. */
static void line(struct McDockCanvas *c, LONG y, LONG height, const char *t, ULONG argb) {
    LONG w = mt_width_in(g_font, t, height);
    if (g_font && w > 250) height = height * 250 / w;
    if ((c->ink & 0xFF00) > 0x9000) mt_text_in(g_font, c, 133, y + 5, height, t, 0xA0000000UL);   /* as the labels have it */
    mt_text_in(g_font, c, 128, y, height, t, argb);
}

void mcdock_draw(ULONG inst, struct McDockCanvas *c) {
    Digital *k = (Digital *)inst;
    char t[16];

    clock_text(k->minute, t);
    if (k->plain) {
        line(c, 90, 64, t, c->ink);
        date_text(k->day, t, sizeof(t));
        line(c, 180, 47, t, (c->ink & 0x00FFFFFFUL) | 0xD8000000UL);
        return;
    }
    md_round_rect(c, 8, 8, 248, 248, 44, 0xFF23262E);
    t[2] = '\0';
    md_text(c, 128, 76, 98, t, 0xFFFFFFFF);
    md_text(c, 128, 182, 98, t + 3, 0xFFFFB347);
}

void mcdock_menu(ULONG inst, struct McDockMenu *m) {
    mp_add(m->item[0].label, g_polish ? "Sama godzina i data" : "Time and date only", sizeof(m->item[0].label));
    m->item[0].check = TRUE;
    m->item[0].checked = ((Digital *)inst)->plain;
    m->count = 1;
    if (!((Digital *)inst)->plain) return;       /* the tile has digits of its own */
    mp_add(m->item[1].label, g_polish ? "Czcionka..." : "Font...", sizeof(m->item[1].label));
    mp_add(m->item[2].label, g_polish ? "Domy\266lna czcionka" : "Default font", sizeof(m->item[2].label));
    m->item[2].check = TRUE;
    m->item[2].checked = (BOOL)!g_font;
    m->count = 3;
}

void mcdock_pick(ULONG inst, ULONG entry) {
    Digital *k = (Digital *)inst;
    if (entry == 1) {
        mp_start(&g_proc, choose, NULL);         /* does nothing while the requester is open */
        return;
    }
    if (entry == 2) {
        if (g_font) FreeVec(g_font);
        g_font = NULL;
        g_change++;
        DeleteFile((CONST_STRPTR)"ENV:" FONT_VAR);
        DeleteFile((CONST_STRPTR)"ENVARC:" FONT_VAR);
        return;
    }
    k->plain = !k->plain;
    mp_save(VAR_NAME, k->plain ? "1" : "0");
}
