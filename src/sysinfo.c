/* What a report about a problem needs: this Amiga, the libraries in use, the
 * settings that matter for speed and the times measured. In English, always: it is
 * read by others than the one who sends it. */
#include "sysinfo.h"
#include "amiga_rt.h"
#include "perf.h"
#include "version.h"

#include <devices/clipboard.h>
#include <exec/execbase.h>
#include <exec/memory.h>
#include <graphics/gfx.h>
#include <graphics/gfxbase.h>
#include <intuition/screens.h>
#include <proto/exec.h>
#include <proto/graphics.h>
#include <proto/intuition.h>

extern struct ExecBase *SysBase;
extern struct GfxBase *GfxBase;

static char g_text[SYSINFO_MAX];

static void str(const char *s) {
    rt_strcat_safe(g_text, s, sizeof(g_text));
}

static void num(const char *before, ULONG v) {
    char nb[12];
    rt_fmt_u32(nb, v);
    str(before);
    str(nb);
}

/* Only what is in memory: nothing gets loaded for the list. */
static BOOL lib_version(const char *name, UWORD *ver, UWORD *rev) {
    struct Library *lib;
    Forbid();
    lib = (struct Library *)FindName(&SysBase->LibList, (CONST_STRPTR)name);
    if (lib) {
        *ver = lib->lib_Version;
        *rev = lib->lib_Revision;
    }
    Permit();
    return (BOOL)(lib != NULL);
}

static void memory(const char *name, ULONG type) {
    num(name, AvailMem(type) >> 10);
    num(" of ", AvailMem(type | MEMF_TOTAL) >> 10);
    str(" KB free\n");
}

const char *sysinfo_text(const McConfig *cfg) {
    static const char *const libs[] = {
        "exec.library", "dos.library", "intuition.library", "graphics.library", "layers.library",
        "workbench.library", "icon.library", "commodities.library", "utility.library",
        "locale.library", "asl.library", "datatypes.library", "rexxsyslib.library",
        "muimaster.library", "cybergraphics.library", "Picasso96API.library", "rtg.library",
        "68040.library", "68060.library", "dopus5.library", NULL
    };
    static const char *const vis[4] = { "normal", "raise at edge", "on top", "auto-hide" };
    static const char *const slide[4] = { "slow", "normal", "fast", "none" };
    UWORD fl = SysBase->AttnFlags, ver, rev;
    UBYTE chips = GfxBase->ChipRevBits0;
    struct Screen *scr;
    struct Library *wb;
    int i, col = 0;

    g_text[0] = '\0';
    str("Amigravity " MC_VERSION " (" MC_DATE ")\n");
    num("CPU: 680", (fl & 0x80) ? 60 : (fl & AFF_68040) ? 40 : (fl & AFF_68030) ? 30 : 20);
    str((fl & AFF_FPU40) ? ", FPU" : (fl & AFF_68882) ? ", 68882" : (fl & AFF_68881) ? ", 68881" : ", no FPU");
    str((chips & 0x0C) == 0x0C ? "  Chipset: AGA\n" : (chips & 0x03) ? "  Chipset: ECS\n" : "  Chipset: OCS\n");
    num("Kickstart: ", SysBase->LibNode.lib_Version);
    num(".", SysBase->SoftVer);
    wb = OpenLibrary((CONST_STRPTR)"version.library", 0);   /* it holds nothing but this number */
    if (wb) {
        num("  Workbench: ", wb->lib_Version);
        num(".", wb->lib_Revision);
        CloseLibrary(wb);
    }
    str("\n");
    memory("Chip: ", MEMF_CHIP);
    memory("Fast: ", MEMF_FAST);

    scr = LockPubScreen(NULL);
    if (scr) {
        struct BitMap *bm = scr->RastPort.BitMap;
        num("Screen: ", (ULONG)scr->Width);
        num("x", (ULONG)scr->Height);
        num("x", GetBitMapAttr(bm, BMA_DEPTH));
        str((GetBitMapAttr(bm, BMA_FLAGS) & BMF_STANDARD) ? ", Amiga chipset\n" : ", graphics card\n");
        UnlockPubScreen(NULL, scr);
    }

    str("\nLibraries in memory:\n");
    for (i = 0; libs[i]; i++) {
        if (!lib_version(libs[i], &ver, &rev)) continue;
        if (col) str((col & 1) ? ", " : ",\n");
        str(libs[i]);
        num(" ", ver);
        num(".", rev);
        col++;
    }

    str("\n\nSettings:\n");
    str(cfg->dock_style == MC_DOCK_MACOS ? "Dock with icons" : "Taskbar");
    num(", icons ", cfg->dock_icon_size);
    num(", background type ", cfg->dock_bg_mode);
    num(", opacity ", cfg->dock_bg_opacity);
    num(", menus ", cfg->menu_opacity);
    str("\nVisibility: ");
    str(vis[cfg->dock_visibility & 3]);
    str(", animation: ");
    str(slide[cfg->dock_slide & 3]);
    str(cfg->fast_draw ? "\nFast drawing: on" : perf_quick() ? "\nFast drawing: by itself" : "\nFast drawing: off");
    str("\n\nTimes in ms:\n");
    perf_times(g_text, sizeof(g_text));
    return g_text;
}

/* One FORM FTXT with one CHRS, written at once. */
BOOL sysinfo_copy(const char *text) {
    struct IOClipReq io;
    struct MsgPort *port;
    ULONG len = rt_strlen(text), size = 20 + len + (len & 1);
    ULONG *buf;
    BOOL ok = FALSE;

    buf = (ULONG *)AllocVec(size, MEMF_PUBLIC | MEMF_CLEAR);
    if (!buf) return FALSE;
    buf[0] = 0x464F524DUL;   /* FORM */
    buf[1] = size - 8;
    buf[2] = 0x46545854UL;   /* FTXT */
    buf[3] = 0x43485253UL;   /* CHRS */
    buf[4] = len;
    CopyMem((APTR)text, buf + 5, len);

    port = rt_create_port();
    if (port) {
        memset(&io, 0, sizeof(io));
        io.io_Message.mn_Node.ln_Type = NT_REPLYMSG;
        io.io_Message.mn_ReplyPort = port;
        io.io_Message.mn_Length = sizeof(io);
        if (OpenDevice((CONST_STRPTR)"clipboard.device", PRIMARY_CLIP, (struct IORequest *)&io, 0) == 0) {
            io.io_Command = CMD_WRITE;
            io.io_Data = (STRPTR)buf;
            io.io_Length = size;
            io.io_Offset = 0;
            io.io_ClipID = 0;
            ok = (BOOL)(DoIO((struct IORequest *)&io) == 0 && io.io_Actual == size);
            io.io_Command = CMD_UPDATE;
            if (DoIO((struct IORequest *)&io) != 0) ok = FALSE;
            CloseDevice((struct IORequest *)&io);
        }
        rt_delete_port(port);
    }
    FreeVec(buf);
    return ok;
}
