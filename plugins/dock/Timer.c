/* Timer.mcdock: counts minutes/seconds down in the icon, announces milestones with
 * optional Amiga IFF 8SVX voice clips (Plugins/Timer_<voice>.voice, or a drawer
 * Plugins/TimerSounds/<voice>/), or rings with a synthesized bell. A click starts the time used last, another one stops it.
 * At the end it can start a program, file or Shell command. Or it counts up as a
 * stopwatch. Needs API 3. */
#include "mcdock_call.h"
#include "mcdock_proc.h"
#include "mcdock_type.h"

#include <devices/audio.h>
#include <devices/timer.h>
#include <exec/memory.h>
#include <libraries/asl.h>
#include <libraries/mui.h>
#include <proto/asl.h>
#include <proto/dos.h>
#include <proto/exec.h>
#include <proto/intuition.h>
#include <proto/muimaster.h>

struct Device *TimerBase;
struct Library *AslBase;
#define ReadEClock(ev) lib_call(TimerBase, -60, (ULONG)(ev), 0, 0, 0, 0)

const char mcdock_name[] = "Timer.mcdock";
const char mcdock_id[] = "Timer.mcdock 1.1 (26.12.2026)\r\n";

#define VAR_NAME       "Amigravity.timer"
#define VOICE_VAR      "Amigravity.timer.voice"
#define RUN_VAR        "Amigravity.timer.run"
#define RUN_MAX        160
#define PLUG_DIR       "Plugins"
#define SOUND_DIR      "TimerSounds"       /* in PLUG_DIR: voices of the user */
#define PRESETS        6
#define MAX_VOICES     16
#define VOICE_NAME_LEN 32

static const UWORD preset[PRESETS] = { 1, 2, 3, 5, 10, 15 };

typedef struct VoiceInfo {
    char dir[VOICE_NAME_LEN];    /* folder name, "beep" for built-in bell */
    char label[VOICE_NAME_LEN];  /* display label */
    BOOL is_pl;                  /* TRUE: clip_pl names, FALSE: clip_en names */
    BOOL is_beep;
    BOOL is_bank;                /* one file, Timer_<dir>.voice */
} VoiceInfo;

/* sin * 256, 48 steps to a turn */
static const WORD sine[48] = {
    0,33,66,98,128,156,181,203,222,237,247,254,256,254,247,237,222,203,181,156,128,98,66,33,
    0,-33,-66,-98,-128,-156,-181,-203,-222,-237,-247,-254,-256,-254,-247,-237,-222,-203,-181,-156,-128,-98,-66,-33
};

#define WATCH_MAX 599900L        /* 99:59, no more fits in the icon */

/* Cue bit indices */
enum {
    CUE_10M = 0, CUE_2M30, CUE_2M, CUE_1M, CUE_30S,
    CUE_10, CUE_9, CUE_8, CUE_7, CUE_6,
    CUE_5, CUE_4, CUE_3, CUE_2, CUE_1,
    CUE_COUNT
};
static const LONG cue_sec[CUE_COUNT] = {
    600, 150, 120, 60, 30,
    10, 9, 8, 7, 6, 5, 4, 3, 2, 1
};

/* Clip slots per voice */
enum {
    CL_ATTENTION = 0, CL_10MIN, CL_2MIN, CL_AND30S, CL_1MIN, CL_30SEC,
    CL_10, CL_09, CL_08, CL_07, CL_06, CL_05, CL_04, CL_03, CL_02, CL_01,
    CL_DONE, CL_COUNT
};

static const char *const clip_pl[CL_COUNT] = {
    "01_uwaga.8svx", "02_10_minut.8svx", "03_2_minuty.8svx", "04_i_30_sekund.8svx",
    "05_1_minuta.8svx", "06_30_sekund.8svx",
    "07_10.8svx", "08_09.8svx", "09_08.8svx", "10_07.8svx", "11_06.8svx",
    "12_05.8svx", "13_04.8svx", "14_03.8svx", "15_02.8svx", "16_01.8svx",
    "17_koniec_odliczania.8svx"
};

static const char *const clip_en[CL_COUNT] = {
    "01_attention.8svx", "02_10_minutes.8svx", "03_2_minutes.8svx", "04_and_30_seconds.8svx",
    "05_1_minute.8svx", "06_30_seconds.8svx",
    "07_10.8svx", "08_09.8svx", "09_08.8svx", "10_07.8svx", "11_06.8svx",
    "12_05.8svx", "13_04.8svx", "14_03.8svx", "15_02.8svx", "16_01.8svx",
    "17_countdown_complete.8svx"
};

enum { JOB_RING, JOB_ASK, JOB_RUN, JOB_CUE, JOB_VOICE };

typedef struct Timer {
    McProc proc;                 /* for the windows the user asked for */
    McProc sound;                /* the clips and the bell */
    McProc note;                 /* "time is up" */
    UWORD job;                   /* of proc */
    UWORD sound_job;             /* JOB_CUE or JOB_RING */
    BOOL end_sound, end_note;    /* what the end still owes, until its process is free */
    LONG ended_sec;              /* the duration that ended */
    volatile LONG asked_sec;     /* total seconds chosen in "Another time..." */
    volatile LONG picked_voice;  /* >= 0 when chosen in voice picker, -1 otherwise */
    LONG def_sec;                /* saved default duration in seconds */
    UWORD voice;
    BOOL on;
    LONG left, total;            /* 1/100 s */
    ULONG last;                  /* of the E clock */
    LONG drawn;
    ULONG cues_done;             /* bitmask of CUE_* already fired */
    UBYTE cue_clips[4];          /* pending clips for JOB_CUE */
    UBYTE cue_n;
    BOOL watch;                  /* the stopwatch */
    LONG passed;                 /* its time in 1/100 s, at most WATCH_MAX */
    BOOL open;                   /* the Dock is to start g_run */
} Timer;

static BOOL g_polish;
static char g_run[RUN_MAX];      /* what the end starts, the same for all */
static char g_plug_root[220];
static char g_sound_root[220];
static VoiceInfo g_voices[MAX_VOICES];
static int g_voice_count;
static struct FileRequester *volatile g_asl;
static struct timerequest g_req;
static ULONG g_ticks;            /* of the E clock in 1/100 s */

static BOOL file_exists(const char *path) {
    BPTR l = Lock((CONST_STRPTR)path, ACCESS_READ);
    if (!l) return FALSE;
    UnLock(l);
    return TRUE;
}

static BOOL voice_dir_is_pl(const char *dir_name) {
    char p[256];
    if (!g_sound_root[0]) return FALSE;
    p[0] = '\0';
    mp_add(p, g_sound_root, sizeof(p));
    if (!AddPart((STRPTR)p, (CONST_STRPTR)dir_name, sizeof(p))) return FALSE;
    if (!AddPart((STRPTR)p, (CONST_STRPTR)clip_pl[0], sizeof(p))) return FALSE;
    return file_exists(p);
}

static VoiceInfo g_scan[MAX_VOICES];
static int g_scan_count;

static void add_voice(const char *dir, const char *label, BOOL is_pl, BOOL is_beep) {
    VoiceInfo *vi;
    int i;
    if (g_scan_count >= MAX_VOICES) return;
    for (i = 0; i < g_scan_count; i++) {
        if (!is_beep && !g_scan[i].is_beep && mp_same(g_scan[i].dir, dir)) return;
        if (is_beep && g_scan[i].is_beep) return;
    }
    vi = &g_scan[g_scan_count++];
    vi->dir[0] = '\0';
    vi->label[0] = '\0';
    mp_add(vi->dir, dir, sizeof(vi->dir));
    mp_add(vi->label, label, sizeof(vi->label));
    vi->is_pl = is_pl;
    vi->is_beep = is_beep;
    vi->is_bank = FALSE;
}

/* A voice that comes with the plugin is one file in Plugins, so an update made by the
 * program brings it too: "TVB1", CL_COUNT lengths, then that many IFF files. */
#define BANK_ID    0x54564231UL
#define BANK_HEAD  (4 + CL_COUNT * 4)

static BOOL bank_path(const char *dir, char *out, ULONG size) {
    char name[VOICE_NAME_LEN + 16];
    if (!g_plug_root[0]) return FALSE;
    name[0] = '\0';
    mp_add(name, "Timer_", sizeof(name));
    mp_add(name, dir, sizeof(name));
    mp_add(name, ".voice", sizeof(name));
    out[0] = '\0';
    mp_add(out, g_plug_root, size);
    return (BOOL)(AddPart((STRPTR)out, (CONST_STRPTR)name, size) != 0);
}

static void add_bank(const char *dir, const char *label, BOOL is_pl) {
    char p[256];
    int n = g_scan_count;
    if (!bank_path(dir, p, sizeof(p)) || !file_exists(p)) return;
    add_voice(dir, label, is_pl, FALSE);
    if (g_scan_count > n) g_scan[n].is_bank = TRUE;
}

static void scan_voices(void) {
    struct FileInfoBlock *fib;
    BPTR lock;

    g_scan_count = 0;
    add_bank("pl_erinome",   "Erinome (PL)", TRUE);
    add_bank("pl_charon",    "Charon (PL)",  TRUE);
    add_bank("en_erinome",   "Erinome (EN)", FALSE);

    if (g_sound_root[0]) {
        lock = Lock((CONST_STRPTR)g_sound_root, ACCESS_READ);
        fib = (struct FileInfoBlock *)AllocDosObject(DOS_FIB, NULL);
        if (lock && fib && Examine(lock, fib)) {
            while (g_scan_count < MAX_VOICES - 1 && ExNext(lock, fib)) {
                const char *name = (const char *)fib->fib_FileName;
                if (fib->fib_DirEntryType > 0 && name[0] && name[0] != '.') {
                    add_voice(name, name, voice_dir_is_pl(name), FALSE);
                }
            }
        }
        if (fib) FreeDosObject(DOS_FIB, fib);
        if (lock) UnLock(lock);
    }

    add_voice("beep", g_polish ? "Tylko dzwonek" : "Beep only", FALSE, TRUE);

    Forbid();
    memcpy(g_voices, g_scan, sizeof(g_voices));
    g_voice_count = g_scan_count;
    Permit();
}

static UWORD load_voice(void) {
    char v[VOICE_NAME_LEN];
    int i;
    if (mp_load(VOICE_VAR, v, sizeof(v))) {
        for (i = 0; i < g_voice_count; i++) {
            if (mp_same(v, g_voices[i].dir)) return (UWORD)i;
        }
    }
    for (i = 0; i < g_voice_count; i++) {        /* the first one in the user's language */
        if (!g_voices[i].is_beep && !g_voices[i].is_pl == !g_polish) return (UWORD)i;
    }
    return 0;
}

static void save_voice(UWORD idx) {
    if (idx < g_voice_count) mp_save(VOICE_VAR, g_voices[idx].dir);
}

ULONG mcdock_lib_init(void) {
    struct EClockVal ev;
    if (!mp_libs_open()) return 0;
    if (OpenDevice((CONST_STRPTR)TIMERNAME, UNIT_ECLOCK, &g_req.tr_node, 0) != 0) {
        mp_libs_close();
        return 0;
    }
    TimerBase = g_req.tr_node.io_Device;
    g_ticks = ReadEClock(&ev) / 100;
    g_polish = mcdock_polish();
    mp_load(RUN_VAR, g_run, sizeof(g_run));
    return 1;
}

void mcdock_lib_exit(void) {
    if (TimerBase) CloseDevice(&g_req.tr_node);
    TimerBase = NULL;
    mp_libs_close();
}

static ULONG now(void) {
    struct EClockVal ev;
    ReadEClock(&ev);
    return ev.ev_lo;
}

static void init_sound_root(void) {
    BPTR dir = GetProgramDir();
    g_sound_root[0] = '\0';
    if (dir && NameFromLock(dir, (STRPTR)g_plug_root, sizeof(g_plug_root)) &&
        AddPart((STRPTR)g_plug_root, (CONST_STRPTR)PLUG_DIR, sizeof(g_plug_root))) {
        mp_add(g_sound_root, g_plug_root, sizeof(g_sound_root));
        if (!AddPart((STRPTR)g_sound_root, (CONST_STRPTR)SOUND_DIR, sizeof(g_sound_root)))
            g_sound_root[0] = '\0';
    } else {
        g_plug_root[0] = '\0';
    }
}

/* Parse saved duration:
 *   "5"     -> 300 s (minutes)
 *   "5s"    -> 300 s, stopwatch mode
 *   "30sec" -> 30 s (seconds) */
static void load_duration(Timer *t) {
    char v[16];
    LONG n = 0, i;
    t->def_sec = 5 * 60;
    t->watch = FALSE;
    if (!mp_load(VAR_NAME, v, sizeof(v))) return;
    for (i = 0; v[i] >= '0' && v[i] <= '9'; i++) n = n * 10 + v[i] - '0';
    if (n <= 0) return;
    if (v[i] == 's' && v[i + 1] == 'e' && v[i + 2] == 'c') {
        t->def_sec = n <= 180 * 60 ? n : 30;
    } else {
        t->def_sec = (n >= 1 && n <= 180 ? n : 5) * 60;
        t->watch = (BOOL)(v[i] == 's' && v[i + 1] == '\0');
    }
}

ULONG mcdock_create(void) {
    Timer *t = AllocVec(sizeof(Timer), MEMF_PUBLIC | MEMF_CLEAR);
    if (!t) return 0;
    if (!g_sound_root[0]) init_sound_root();
    if (!g_voice_count) scan_voices();
    load_duration(t);
    t->voice = load_voice();
    t->picked_voice = -1;
    return (ULONG)t;
}

void mcdock_dispose(ULONG inst) {
    Timer *t = (Timer *)inst;
    if (t->proc.alive) {
        Forbid();
        t->proc.quit = TRUE;
        if (t->job == JOB_RUN && g_asl && AslBase->lib_Version >= 45) AbortAslRequest(g_asl);
        mp_signal(&t->proc, SIGBREAKF_CTRL_C);
        Permit();
        while (t->proc.alive) Delay(2);
    }
    mp_stop(&t->sound);
    mp_stop(&t->note);
    FreeVec(t);
}

/* ---- 8SVX audio playback (in worker process) ----------------------------- */

static ULONG be32(const UBYTE *p) {
    return ((ULONG)p[0] << 24) | ((ULONG)p[1] << 16) | ((ULONG)p[2] << 8) | (ULONG)p[3];
}

static UWORD be16(const UBYTE *p) {
    return (UWORD)(((UWORD)p[0] << 8) | (UWORD)p[1]);
}

/* Reads the IFF that starts here and closes the file. */
static BYTE *load_8svx(BPTR fh, ULONG *out_len, UWORD *out_rate) {
    UBYTE hdr[12], chunk[8];
    UWORD rate = 16000;
    BYTE *data = NULL;
    ULONG len = 0;

    if (!fh) return NULL;
    if (Read(fh, hdr, 12) != 12 ||
        hdr[0] != 'F' || hdr[1] != 'O' || hdr[2] != 'R' || hdr[3] != 'M' ||
        hdr[8] != '8' || hdr[9] != 'S' || hdr[10] != 'V' || hdr[11] != 'X') {
        Close(fh);
        return NULL;
    }
    while (Read(fh, chunk, 8) == 8) {
        ULONG csz = be32(chunk + 4);
        ULONG skip = csz + (csz & 1);
        if (chunk[0] == 'V' && chunk[1] == 'H' && chunk[2] == 'D' && chunk[3] == 'R' && csz >= 20) {
            UBYTE vhdr[20];
            if (Read(fh, vhdr, 20) == 20) {
                UWORD sr = be16(vhdr + 12);
                if (sr >= 4000 && sr <= 44100) rate = sr;
            }
            if (skip > 20) Seek(fh, (LONG)(skip - 20), OFFSET_CURRENT);
        } else if (chunk[0] == 'B' && chunk[1] == 'O' && chunk[2] == 'D' && chunk[3] == 'Y') {
            if (csz == 0 || csz > 131070) break;   /* Paula single-transfer limit */
            data = (BYTE *)AllocVec(csz, MEMF_CHIP | MEMF_PUBLIC);
            if (!data) break;
            if ((ULONG)Read(fh, data, (LONG)csz) != csz) {
                FreeVec(data);
                data = NULL;
                break;
            }
            len = csz;
            break;
        } else {
            Seek(fh, (LONG)skip, OFFSET_CURRENT);
        }
    }
    Close(fh);
    if (!data) return NULL;
    *out_len = len;
    *out_rate = rate;
    return data;
}

/* The file with a clip, at the start of its IFF. A drawer has one file per clip. */
static BPTR open_clip(UWORD voice, UBYTE clip) {
    char path[256];
    UBYTE head[BANK_HEAD];
    ULONG skip = 0;
    BPTR fh;
    UBYTE i;

    if (voice >= g_voice_count || g_voices[voice].is_beep || clip >= CL_COUNT) return 0;
    if (g_voices[voice].is_bank) {
        if (!bank_path(g_voices[voice].dir, path, sizeof(path))) return 0;
        fh = Open((CONST_STRPTR)path, MODE_OLDFILE);
        if (!fh) return 0;
        if (Read(fh, head, BANK_HEAD) != BANK_HEAD || be32(head) != BANK_ID) {
            Close(fh);
            return 0;
        }
        for (i = 0; i < clip; i++) skip += be32(head + 4 + i * 4);
        Seek(fh, (LONG)skip, OFFSET_CURRENT);
        return fh;
    }
    if (!g_sound_root[0]) return 0;
    path[0] = '\0';
    mp_add(path, g_sound_root, sizeof(path));
    if (!AddPart((STRPTR)path, (CONST_STRPTR)g_voices[voice].dir, sizeof(path))) return 0;
    if (!AddPart((STRPTR)path, (CONST_STRPTR)(g_voices[voice].is_pl ? clip_pl : clip_en)[clip], sizeof(path))) return 0;
    return Open((CONST_STRPTR)path, MODE_OLDFILE);
}

static BOOL play_clips(McProc *p, UWORD voice, const UBYTE *clips, UBYTE count) {
    static const UBYTE channels[4] = { 1, 2, 4, 8 };
    struct MsgPort *port;
    struct IOAudio *io;
    BOOL open = FALSE, played_any = FALSE;
    UBYTE i;

    if (voice >= g_voice_count || g_voices[voice].is_beep || count == 0) return FALSE;
    port = CreateMsgPort();
    io = port ? (struct IOAudio *)CreateIORequest(port, sizeof(struct IOAudio)) : NULL;
    if (io) {
        io->ioa_Request.io_Message.mn_Node.ln_Pri = 60;
        io->ioa_Data = (UBYTE *)channels;
        io->ioa_Length = sizeof(channels);
        open = (BOOL)(OpenDevice((CONST_STRPTR)AUDIONAME, 0, (struct IORequest *)io, 0) == 0);
    }
    for (i = 0; open && i < count && !p->quit; i++) {
        ULONG len = 0, wait_max, n;
        UWORD rate = 16000;
        BYTE *pcm;

        pcm = load_8svx(open_clip(voice, clips[i]), &len, &rate);
        if (!pcm) continue;

        io->ioa_Request.io_Command = CMD_WRITE;
        io->ioa_Request.io_Flags = ADIOF_PERVOL;
        io->ioa_Data = (UBYTE *)pcm;
        io->ioa_Length = len;
        io->ioa_Period = (UWORD)(3546895UL / (ULONG)rate);  /* PAL clock */
        io->ioa_Volume = 64;
        io->ioa_Cycles = 1;

        {
            register struct IOAudio *a1 __asm__("a1") = io;
            register struct Device *dev __asm__("a0") = io->ioa_Request.io_Device;
            __asm__ volatile ("move.l %%a6,-(%%sp)\n\tmove.l %%a0,%%a6\n\tjsr -30(%%a6)\n\tmove.l (%%sp)+,%%a6"
                              : "+a" (a1), "+a" (dev) : : "d0", "d1", "cc", "memory");
        }
        wait_max = (len * 25UL) / (ULONG)rate + 25UL;
        for (n = 0; n < wait_max && !CheckIO((struct IORequest *)io) && !p->quit; n++) Delay(2);
        if (!CheckIO((struct IORequest *)io)) AbortIO((struct IORequest *)io);
        WaitIO((struct IORequest *)io);
        FreeVec(pcm);
        played_any = TRUE;
    }
    if (open) CloseDevice((struct IORequest *)io);
    if (io) DeleteIORequest((struct IORequest *)io);
    if (port) DeleteMsgPort(port);
    return played_any;
}

/* Three times two short notes, on any channel that is free. */
static void ring(McProc *p) {
    static const UBYTE channels[4] = { 1, 2, 4, 8 };
    struct MsgPort *port = CreateMsgPort();
    struct IOAudio *io = port ? (struct IOAudio *)CreateIORequest(port, sizeof(struct IOAudio)) : NULL;
    BYTE *wave = AllocVec(32, MEMF_CHIP | MEMF_PUBLIC);
    BOOL open = FALSE;
    int i, n;

    if (io && wave) {
        for (i = 0; i < 32; i++) wave[i] = (BYTE)(sine[(i * 3 / 2) % 48] * 100 / 256);
        io->ioa_Request.io_Message.mn_Node.ln_Pri = 60;
        io->ioa_Data = (UBYTE *)channels;
        io->ioa_Length = sizeof(channels);
        open = (BOOL)(OpenDevice((CONST_STRPTR)AUDIONAME, 0, (struct IORequest *)io, 0) == 0);
    }
    for (i = 0; open && i < 6 && !p->quit; i++) {
        io->ioa_Request.io_Command = CMD_WRITE;
        io->ioa_Request.io_Flags = ADIOF_PERVOL;
        io->ioa_Data = (UBYTE *)wave;
        io->ioa_Length = 32;
        io->ioa_Period = (UWORD)((i & 1) ? 84 * 2 : 106 * 2);     /* for 32 bytes a wave */
        io->ioa_Volume = 48;
        io->ioa_Cycles = 90;
        {
            register struct IOAudio *a1 __asm__("a1") = io;
            register struct Device *dev __asm__("a0") = io->ioa_Request.io_Device;
            __asm__ volatile ("move.l %%a6,-(%%sp)\n\tmove.l %%a0,%%a6\n\tjsr -30(%%a6)\n\tmove.l (%%sp)+,%%a6"
                              : "+a" (a1), "+a" (dev) : : "d0", "d1", "cc", "memory");
        }
        for (n = 0; n < 25 && !CheckIO((struct IORequest *)io); n++) Delay(2);
        if (n == 25) {
            AbortIO((struct IORequest *)io);
            i = 6;
        }
        WaitIO((struct IORequest *)io);
        Delay((i & 1) ? 12 : 2);
    }
    if (open) CloseDevice((struct IORequest *)io);
    else DisplayBeep(NULL);
    if (wave) FreeVec(wave);
    if (io) DeleteIORequest((struct IORequest *)io);
    if (port) DeleteMsgPort(port);
}

/* ---- Text & MUI helpers (worker process) --------------------------------- */

static void minutes_text(char *to, LONG n, ULONG size) {
    mp_add_num(to, n, size);
    mp_add(to, " min", size);
}

static void duration_text(char *to, LONG secs, ULONG size) {
    if (secs >= 60 && (secs % 60) == 0) {
        minutes_text(to, secs / 60, size);
    } else if (secs >= 60) {
        mp_add_num(to, secs / 60, size);
        mp_add(to, " min ", size);
        mp_add_num(to, secs % 60, size);
        mp_add(to, " s", size);
    } else {
        mp_add_num(to, secs, size);
        mp_add(to, " s", size);
    }
}

static BOOL pick_file(McProc *p, struct Window *win, char *line) {
    char drawer[RUN_MAX];
    struct FileRequester *fr;
    struct TagItem t[6];
    LONG i, cut = 0;
    BOOL ok = FALSE;

    drawer[0] = '\0';
    mp_add(drawer, line, sizeof(drawer));
    for (i = 0; drawer[i] && drawer[i] != ' '; i++) if (drawer[i] == ':' || drawer[i] == '/') cut = i + 1;
    drawer[cut] = '\0';
    if (!cut) mp_add(drawer, "SYS:", sizeof(drawer));
    AslBase = OpenLibrary((CONST_STRPTR)"asl.library", 38);
    if (!AslBase) return FALSE;
    t[0].ti_Tag = ASLFR_TitleText;     t[0].ti_Data = (ULONG)(g_polish ? "Na koniec uruchom" : "Start at the end");
    t[1].ti_Tag = ASLFR_InitialDrawer; t[1].ti_Data = (ULONG)drawer;
    t[2].ti_Tag = ASLFR_RejectIcons;   t[2].ti_Data = TRUE;
    t[3].ti_Tag = win ? ASLFR_Window : TAG_IGNORE; t[3].ti_Data = (ULONG)win;
    t[4].ti_Tag = TAG_DONE;            t[4].ti_Data = 0;
    fr = AllocAslRequest(ASL_FileRequest, t);
    if (fr) {
        g_asl = fr;
        ok = (BOOL)(!p->quit && AslRequest(fr, NULL));
        g_asl = NULL;
        if (ok && !p->quit && fr->fr_File && fr->fr_File[0]) {
            drawer[0] = '\0';
            mp_add(drawer, (const char *)fr->fr_Drawer, sizeof(drawer));
            ok = (BOOL)(AddPart((STRPTR)drawer, (CONST_STRPTR)fr->fr_File, sizeof(drawer)) != 0);
            if (ok) { line[0] = '\0'; mp_add(line, drawer, RUN_MAX); }
        } else ok = FALSE;
        FreeAslRequest(fr);
    }
    CloseLibrary(AslBase);
    AslBase = NULL;
    return ok;
}

static APTR text_button(const char *name) {
    ULONG arg[1];
    APTR b;
    arg[0] = (ULONG)name;
    b = MUI_MakeObjectA(MUIO_Button, arg);
    if (b) mp_set(b, MUIA_CycleChain, 1);
    return b;
}

static APTR group(BOOL horiz, BOOL same, APTR a, APTR b, APTR c) {
    struct TagItem t[6];
    t[0].ti_Tag = MUIA_Group_Horiz;    t[0].ti_Data = horiz;
    t[1].ti_Tag = MUIA_Group_SameSize; t[1].ti_Data = same;
    t[2].ti_Tag = MUIA_Group_Child;    t[2].ti_Data = (ULONG)a;
    t[3].ti_Tag = MUIA_Group_Child;    t[3].ti_Data = (ULONG)b;
    t[4].ti_Tag = c ? MUIA_Group_Child : TAG_IGNORE; t[4].ti_Data = (ULONG)c;
    t[5].ti_Tag = TAG_DONE;            t[5].ti_Data = 0;
    return MUI_NewObjectA(MUIC_Group, t);
}

static APTR make_label(const char *text) {
    struct TagItem t[2];
    t[0].ti_Tag = MUIA_Text_Contents; t[0].ti_Data = (ULONG)text;
    t[1].ti_Tag = TAG_DONE;           t[1].ti_Data = 0;
    return MUI_NewObjectA(MUIC_Text, t);
}

static APTR make_slider(LONG minv, LONG maxv, LONG val) {
    struct TagItem t[6];
    t[0].ti_Tag = MUIA_Numeric_Min;   t[0].ti_Data = (ULONG)minv;
    t[1].ti_Tag = MUIA_Numeric_Max;   t[1].ti_Data = (ULONG)maxv;
    t[2].ti_Tag = MUIA_Numeric_Value; t[2].ti_Data = (ULONG)val;
    t[3].ti_Tag = MUIA_CycleChain;    t[3].ti_Data = 1;
    t[4].ti_Tag = TAG_DONE;           t[4].ti_Data = 0;
    return MUI_NewObjectA(MUIC_Slider, t);
}

static BOOL time_window(McProc *p, LONG def_sec, LONG *out_sec) {
    struct TagItem t[8];
    APTR txt, quick_row, b15, b30, min_sl, sec_sl, min_row, sec_row;
    APTR yes, no, root, win, app;
    ULONG sigs = 0;
    BOOL done = FALSE, ok = FALSE;

    t[0].ti_Tag = MUIA_Text_Contents;
    t[0].ti_Data = (ULONG)(g_polish ? "Ustaw czas odliczania:" : "Set countdown time:");
    t[1].ti_Tag = MUIA_Text_PreParse; t[1].ti_Data = (ULONG)"\033c";
    t[2].ti_Tag = TAG_DONE;           t[2].ti_Data = 0;
    txt = MUI_NewObjectA(MUIC_Text, t);

    b15 = text_button("15 s");
    b30 = text_button("30 s");
    quick_row = group(TRUE, TRUE, b15, b30, NULL);

    min_sl = make_slider(0, 180, def_sec / 60);
    sec_sl = make_slider(0, 59, def_sec % 60);
    min_row = group(TRUE, FALSE, make_label(g_polish ? "Minuty:" : "Minutes:"), min_sl, NULL);
    sec_row = group(TRUE, FALSE, make_label(g_polish ? "Sekundy:" : "Seconds:"), sec_sl, NULL);

    yes = text_button("_Start");
    no = text_button(g_polish ? "_Anuluj" : "_Cancel");

    t[0].ti_Tag = MUIA_Group_Horiz; t[0].ti_Data = FALSE;
    t[1].ti_Tag = MUIA_Group_Child; t[1].ti_Data = (ULONG)txt;
    t[2].ti_Tag = MUIA_Group_Child; t[2].ti_Data = (ULONG)quick_row;
    t[3].ti_Tag = MUIA_Group_Child; t[3].ti_Data = (ULONG)min_row;
    t[4].ti_Tag = MUIA_Group_Child; t[4].ti_Data = (ULONG)sec_row;
    t[5].ti_Tag = MUIA_Group_Child; t[5].ti_Data = (ULONG)group(TRUE, TRUE, yes, no, NULL);
    t[6].ti_Tag = TAG_DONE;         t[6].ti_Data = 0;
    root = MUI_NewObjectA(MUIC_Group, t);

    t[0].ti_Tag = MUIA_Window_Title;      t[0].ti_Data = (ULONG)(g_polish ? "Inny czas" : "Another time");
    t[1].ti_Tag = MUIA_Window_RootObject; t[1].ti_Data = (ULONG)root;
    t[2].ti_Tag = MUIA_Window_Width;      t[2].ti_Data = 300;
    t[3].ti_Tag = TAG_DONE;               t[3].ti_Data = 0;
    win = MUI_NewObjectA(MUIC_Window, t);

    t[0].ti_Tag = MUIA_Application_Title;          t[0].ti_Data = (ULONG)"Amigravity plugin";
    t[1].ti_Tag = MUIA_Application_Base;           t[1].ti_Data = (ULONG)"AMIGRAVITY";
    t[2].ti_Tag = MUIA_Application_UseCommodities; t[2].ti_Data = FALSE;
    t[3].ti_Tag = MUIA_Application_Window;         t[3].ti_Data = (ULONG)win;
    t[4].ti_Tag = TAG_DONE;                        t[4].ti_Data = 0;
    app = MUI_NewObjectA(MUIC_Application, t);
    if (!app) return FALSE;

    mp_notify(b15, MUIA_Pressed, FALSE, app, 15);
    mp_notify(b30, MUIA_Pressed, FALSE, app, 30);
    mp_notify(yes, MUIA_Pressed, FALSE, app, 1);
    mp_notify(no, MUIA_Pressed, FALSE, app, 2);
    mp_notify(win, MUIA_Window_CloseRequest, TRUE, app, 2);
    mp_set(win, MUIA_Window_Open, TRUE);
    if (!mp_get(win, MUIA_Window_Open)) {
        mp_dispose(p, app);
        return FALSE;
    }
    while (!done && !p->quit) {
        struct MUIP_Application_NewInput ni;
        LONG id;
        ni.MethodID = MUIM_Application_NewInput;
        ni.signal = (LONGBITS *)&sigs;
        id = (LONG)mp_method(app, &ni);
        if (id == 15 || id == 30) {
            *out_sec = id;
            ok = done = TRUE;
        } else if (id == 1) {
            LONG m = (LONG)mp_get(min_sl, MUIA_Numeric_Value);
            LONG s = (LONG)mp_get(sec_sl, MUIA_Numeric_Value);
            if (m * 60 + s >= 1) {
                *out_sec = m * 60 + s;
                ok = done = TRUE;
            }
        } else if (id == 2 || id == MUIV_Application_ReturnID_Quit) {
            done = TRUE;
        } else if (sigs && !id) {
            sigs = Wait(sigs | SIGBREAKF_CTRL_C);
        }
    }
    mp_set(win, MUIA_Window_Open, FALSE);
    mp_dispose(p, app);
    return ok;
}

static BOOL voice_window(McProc *p, UWORD cur_voice, UWORD *out_voice) {
    struct TagItem t[8];
    const char *entries[MAX_VOICES + 1];
    APTR txt, cyc, test_btn, yes, no, root, win, app;
    ULONG sigs = 0;
    int i;
    BOOL done = FALSE, ok = FALSE;

    for (i = 0; i < g_voice_count; i++) entries[i] = g_voices[i].label;
    entries[g_voice_count] = NULL;

    t[0].ti_Tag = MUIA_Text_Contents;
    t[0].ti_Data = (ULONG)(g_polish ? "Wybierz g\263os odliczania:" : "Choose countdown voice:");
    t[1].ti_Tag = MUIA_Text_PreParse; t[1].ti_Data = (ULONG)"\033c";
    t[2].ti_Tag = TAG_DONE;           t[2].ti_Data = 0;
    txt = MUI_NewObjectA(MUIC_Text, t);

    t[0].ti_Tag = MUIA_Cycle_Entries; t[0].ti_Data = (ULONG)entries;
    t[1].ti_Tag = MUIA_Cycle_Active;  t[1].ti_Data = (ULONG)cur_voice;
    t[2].ti_Tag = MUIA_CycleChain;    t[2].ti_Data = 1;
    t[3].ti_Tag = TAG_DONE;           t[3].ti_Data = 0;
    cyc = MUI_NewObjectA(MUIC_Cycle, t);

    test_btn = text_button(g_polish ? "_Testuj g\263os" : "_Test voice");
    yes = text_button("_OK");
    no = text_button(g_polish ? "_Anuluj" : "_Cancel");

    t[0].ti_Tag = MUIA_Group_Horiz; t[0].ti_Data = FALSE;
    t[1].ti_Tag = MUIA_Group_Child; t[1].ti_Data = (ULONG)txt;
    t[2].ti_Tag = MUIA_Group_Child; t[2].ti_Data = (ULONG)cyc;
    t[3].ti_Tag = MUIA_Group_Child; t[3].ti_Data = (ULONG)test_btn;
    t[4].ti_Tag = MUIA_Group_Child; t[4].ti_Data = (ULONG)group(TRUE, TRUE, yes, no, NULL);
    t[5].ti_Tag = TAG_DONE;         t[5].ti_Data = 0;
    root = MUI_NewObjectA(MUIC_Group, t);

    t[0].ti_Tag = MUIA_Window_Title;      t[0].ti_Data = (ULONG)(g_polish ? "G\263os odliczania" : "Countdown voice");
    t[1].ti_Tag = MUIA_Window_RootObject; t[1].ti_Data = (ULONG)root;
    t[2].ti_Tag = MUIA_Window_Width;      t[2].ti_Data = 300;
    t[3].ti_Tag = TAG_DONE;               t[3].ti_Data = 0;
    win = MUI_NewObjectA(MUIC_Window, t);

    t[0].ti_Tag = MUIA_Application_Title;          t[0].ti_Data = (ULONG)"Amigravity plugin";
    t[1].ti_Tag = MUIA_Application_Base;           t[1].ti_Data = (ULONG)"AMIGRAVITY";
    t[2].ti_Tag = MUIA_Application_UseCommodities; t[2].ti_Data = FALSE;
    t[3].ti_Tag = MUIA_Application_Window;         t[3].ti_Data = (ULONG)win;
    t[4].ti_Tag = TAG_DONE;                        t[4].ti_Data = 0;
    app = MUI_NewObjectA(MUIC_Application, t);
    if (!app) return FALSE;

    mp_notify(test_btn, MUIA_Pressed, FALSE, app, 3);
    mp_notify(yes, MUIA_Pressed, FALSE, app, 1);
    mp_notify(no, MUIA_Pressed, FALSE, app, 2);
    mp_notify(win, MUIA_Window_CloseRequest, TRUE, app, 2);
    mp_set(win, MUIA_Window_Open, TRUE);
    if (!mp_get(win, MUIA_Window_Open)) {
        mp_dispose(p, app);
        return FALSE;
    }
    while (!done && !p->quit) {
        struct MUIP_Application_NewInput ni;
        LONG id;
        ni.MethodID = MUIM_Application_NewInput;
        ni.signal = (LONGBITS *)&sigs;
        id = (LONG)mp_method(app, &ni);
        if (id == 3) {
            UWORD sel = (UWORD)mp_get(cyc, MUIA_Cycle_Active);
            UBYTE sample[2] = { CL_ATTENTION, CL_30SEC };
            mp_set(app, MUIA_Application_Sleep, TRUE);
            if (!play_clips(p, sel, sample, 2)) ring(p);
            mp_set(app, MUIA_Application_Sleep, FALSE);
        } else if (id == 1) {
            *out_voice = (UWORD)mp_get(cyc, MUIA_Cycle_Active);
            ok = done = TRUE;
        } else if (id == 2 || id == MUIV_Application_ReturnID_Quit) {
            done = TRUE;
        } else if (sigs && !id) {
            sigs = Wait(sigs | SIGBREAKF_CTRL_C);
        }
    }
    mp_set(win, MUIA_Window_Open, FALSE);
    mp_dispose(p, app);
    return ok;
}

static BOOL line_window(McProc *p, char *line, BOOL *ok) {
    struct TagItem t[7];
    APTR txt, str, pick, yes, no, row, win, app;
    ULONG sigs = 0;
    BOOL done = FALSE;

    t[0].ti_Tag = MUIA_Text_Contents;
    t[0].ti_Data = (ULONG)(g_polish ? "Co uruchomi\346, gdy minie czas?\nProgram, plik albo polecenie Shella.\nPuste = tylko g\263os/dzwonek i okno."
                                    : "What to start when the time is up?\nA program, a file or a Shell command.\nEmpty = only voice/bell and window.");
    t[1].ti_Tag = MUIA_Frame;         t[1].ti_Data = MUIV_Frame_Text;
    t[2].ti_Tag = MUIA_Background;    t[2].ti_Data = MUII_TextBack;
    t[3].ti_Tag = MUIA_Text_PreParse; t[3].ti_Data = (ULONG)"\033c";
    t[4].ti_Tag = TAG_DONE;           t[4].ti_Data = 0;
    txt = MUI_NewObjectA(MUIC_Text, t);
    t[0].ti_Tag = MUIA_Frame;           t[0].ti_Data = MUIV_Frame_String;
    t[1].ti_Tag = MUIA_String_MaxLen;   t[1].ti_Data = RUN_MAX - 1;
    t[2].ti_Tag = MUIA_String_Contents; t[2].ti_Data = (ULONG)line;
    t[3].ti_Tag = MUIA_CycleChain;      t[3].ti_Data = 1;
    t[4].ti_Tag = TAG_DONE;             t[4].ti_Data = 0;
    str = MUI_NewObjectA(MUIC_String, t);
    pick = text_button("...");
    if (pick) mp_set(pick, MUIA_Weight, 0);
    yes = text_button("_OK");
    no = text_button(g_polish ? "_Anuluj" : "_Cancel");
    row = group(FALSE, FALSE, txt, group(TRUE, FALSE, str, pick, NULL), group(TRUE, TRUE, yes, no, NULL));

    t[0].ti_Tag = MUIA_Window_Title;      t[0].ti_Data = (ULONG)(g_polish ? "Minutnik" : "Timer");
    t[1].ti_Tag = MUIA_Window_RootObject; t[1].ti_Data = (ULONG)row;
    t[2].ti_Tag = MUIA_Window_Width;      t[2].ti_Data = 360;
    t[3].ti_Tag = TAG_DONE;               t[3].ti_Data = 0;
    win = MUI_NewObjectA(MUIC_Window, t);
    t[0].ti_Tag = MUIA_Application_Title;  t[0].ti_Data = (ULONG)"Amigravity plugin";
    t[1].ti_Tag = MUIA_Application_Base;   t[1].ti_Data = (ULONG)"AMIGRAVITY";
    t[2].ti_Tag = MUIA_Application_UseCommodities; t[2].ti_Data = FALSE;
    t[3].ti_Tag = MUIA_Application_Window; t[3].ti_Data = (ULONG)win;
    t[4].ti_Tag = TAG_DONE;                t[4].ti_Data = 0;
    app = MUI_NewObjectA(MUIC_Application, t);
    if (!app) return FALSE;

    mp_notify(yes, MUIA_Pressed, FALSE, app, 1);
    mp_notify(no, MUIA_Pressed, FALSE, app, 2);
    mp_notify(pick, MUIA_Pressed, FALSE, app, 3);
    mp_notify(win, MUIA_Window_CloseRequest, TRUE, app, 2);
    mp_set(win, MUIA_Window_ActiveObject, (ULONG)str);
    mp_set(win, MUIA_Window_Open, TRUE);
    if (!mp_get(win, MUIA_Window_Open)) {
        mp_dispose(p, app);
        return FALSE;
    }
    while (!done && !p->quit) {
        struct MUIP_Application_NewInput ni;
        LONG id;
        ni.MethodID = MUIM_Application_NewInput;
        ni.signal = (LONGBITS *)&sigs;
        id = (LONG)mp_method(app, &ni);
        if (id == 1 || id == 3) {
            const char *cur = (const char *)mp_get(str, MUIA_String_Contents);
            line[0] = '\0';
            if (cur) mp_add(line, cur, RUN_MAX);
        }
        if (id == 1) *ok = done = TRUE;
        else if (id == 2 || id == MUIV_Application_ReturnID_Quit) done = TRUE;
        else if (id == 3) {
            mp_set(app, MUIA_Application_Sleep, TRUE);
            if (pick_file(p, (struct Window *)mp_get(win, MUIA_Window_Window), line)) {
                mp_set(str, MUIA_String_Contents, (ULONG)line);
            }
            mp_set(app, MUIA_Application_Sleep, FALSE);
        } else if (sigs && !id) sigs = Wait(sigs | SIGBREAKF_CTRL_C);
    }
    mp_set(win, MUIA_Window_Open, FALSE);
    mp_dispose(p, app);
    return TRUE;
}

static void ask_run(McProc *p) {
    struct Library *mui = OpenLibrary((CONST_STRPTR)"muimaster.library", 19);
    char line[RUN_MAX];
    BOOL ok = FALSE, shown = FALSE;

    line[0] = '\0';
    mp_add(line, g_run, sizeof(line));
    if (mui) {
        MUIMasterBase = mui;
        shown = line_window(p, line, &ok);
        CloseLibrary(mui);
    }
    if (!shown && !p->quit) ok = pick_file(p, NULL, line);
    if (!ok) return;
    Forbid();
    g_run[0] = '\0';
    mp_add(g_run, line, sizeof(g_run));
    Permit();
    if (line[0]) mp_save(RUN_VAR, line);
    else DeleteVar((CONST_STRPTR)RUN_VAR, GVF_GLOBAL_ONLY | GVF_SAVE_VAR);
}

static void run(McProc *p) {
    Timer *t = (Timer *)p->data;
    const char *title = g_polish ? "Minutnik" : "Timer";

    if (t->job == JOB_RUN) {
        ask_run(p);
    } else if (t->job == JOB_VOICE) {
        struct Library *mui = OpenLibrary((CONST_STRPTR)"muimaster.library", 19);
        UWORD chosen = t->voice;
        BOOL ok = FALSE;
        scan_voices();
        if (mui) {
            MUIMasterBase = mui;
            ok = voice_window(p, t->voice, &chosen);
            CloseLibrary(mui);
        }
        if (ok && chosen < g_voice_count) {
            t->picked_voice = (LONG)chosen;
            save_voice(chosen);
        }
    } else if (t->job == JOB_ASK) {
        struct Library *mui = OpenLibrary((CONST_STRPTR)"muimaster.library", 19);
        LONG out_sec = 0;
        BOOL shown = FALSE;
        if (mui) {
            MUIMasterBase = mui;
            shown = time_window(p, t->def_sec, &out_sec);
            CloseLibrary(mui);
        }
        if (shown && out_sec > 0) {
            t->asked_sec = out_sec;
        } else if (!mui && !p->quit) {
            McAskNumber n;
            n.min = 1; n.max = 180; n.value = (t->def_sec + 59) / 60;
            if (mp_ask(p, title, g_polish ? "Ile minut odliczy\346?" : "How many minutes?",
                       g_polish ? "_Start|_Anuluj" : "_Start|_Cancel", &n) == 1) {
                t->asked_sec = n.value * 60;
            }
        }
    }
}

static void sound_run(McProc *p) {
    Timer *t = (Timer *)p->data;
    UBYTE done_clip = CL_DONE;

    if (t->sound_job == JOB_CUE) play_clips(p, t->voice, t->cue_clips, t->cue_n);
    else if (!play_clips(p, t->voice, &done_clip, 1) && !p->quit) ring(p);
}

static void note_run(McProc *p) {
    Timer *t = (Timer *)p->data;
    char text[64];

    text[0] = '\0';
    mp_add(text, g_polish ? "Czas min\261\263: " : "Time is up: ", sizeof(text));
    duration_text(text, t->ended_sec, sizeof(text));
    mp_ask(p, g_polish ? "Minutnik" : "Timer", text, "_OK", NULL);
}

/* Starts what the end still owes. A clip still playing, or the window of the last end
 * still open, only puts it off. TRUE: something still waits. */
static BOOL finish(Timer *t, struct Screen *screen) {
    if (t->end_sound && !t->sound.alive) {
        t->end_sound = FALSE;
        t->sound_job = JOB_RING;
        if (!mp_start(&t->sound, sound_run, t) && screen) DisplayBeep(screen);
    }
    if (t->end_note && !t->note.alive) {
        t->end_note = FALSE;
        mp_start(&t->note, note_run, t);
    }
    return (BOOL)(t->end_sound || t->end_note);
}

/* ---- Dock side ----------------------------------------------------------- */

static void save(const Timer *t) {
    char v[16];
    v[0] = '\0';
    if (t->watch) {
        mp_add_num(v, (t->def_sec + 59) / 60, sizeof(v));
        mp_add(v, "s", sizeof(v));
    } else if (t->def_sec >= 60 && (t->def_sec % 60) == 0) {
        mp_add_num(v, t->def_sec / 60, sizeof(v));
    } else {
        mp_add_num(v, t->def_sec, sizeof(v));
        mp_add(v, "sec", sizeof(v));
    }
    mp_save(VAR_NAME, v);
}

static void clock_text(char *to, LONG seconds, ULONG size) {
    mp_add_num(to, seconds / 60, size);
    mp_add(to, seconds % 60 < 10 ? ":0" : ":", size);
    mp_add_num(to, seconds % 60, size);
}

static void watch_start(Timer *t) {
    t->passed = 0;
    t->last = now();
    t->drawn = -1;
    t->on = TRUE;
}

static void start_sec(Timer *t, LONG seconds) {
    LONG i;
    if (seconds < 1) seconds = 1;
    t->def_sec = seconds;
    t->left = t->total = seconds * 100;
    t->last = now();
    t->drawn = -1;
    t->on = TRUE;
    t->watch = FALSE;
    t->cues_done = 0;
    t->end_sound = FALSE;        /* the sound of the last end is not wanted any more */
    for (i = 0; i < CUE_COUNT; i++) {
        if (cue_sec[i] * 100 > t->total) t->cues_done |= (1UL << i);
    }
    save(t);
}

static void trigger_cue(Timer *t, int cue) {
    if (t->voice >= g_voice_count || g_voices[t->voice].is_beep || t->sound.alive) return;
    t->cue_n = 0;
    switch (cue) {
        case CUE_10M:
            t->cue_clips[t->cue_n++] = CL_ATTENTION;
            t->cue_clips[t->cue_n++] = CL_10MIN;
            break;
        case CUE_2M30:
            t->cue_clips[t->cue_n++] = CL_ATTENTION;
            t->cue_clips[t->cue_n++] = CL_2MIN;
            t->cue_clips[t->cue_n++] = CL_AND30S;
            break;
        case CUE_2M:
            t->cue_clips[t->cue_n++] = CL_ATTENTION;
            t->cue_clips[t->cue_n++] = CL_2MIN;
            break;
        case CUE_1M:
            t->cue_clips[t->cue_n++] = CL_ATTENTION;
            t->cue_clips[t->cue_n++] = CL_1MIN;
            break;
        case CUE_30S:
            t->cue_clips[t->cue_n++] = CL_ATTENTION;
            t->cue_clips[t->cue_n++] = CL_30SEC;
            break;
        default:
            if (cue >= CUE_10 && cue <= CUE_1) {
                t->cue_clips[t->cue_n++] = (UBYTE)(CL_10 + (cue - CUE_10));
            }
            break;
    }
    if (t->cue_n > 0) {
        t->sound_job = JOB_CUE;
        mp_start(&t->sound, sound_run, t);
    }
}

ULONG mcdock_live(ULONG inst, struct McDockFrame *f) {
    Timer *t = (Timer *)inst;
    LONG n, seen, sec, i;
    BOOL owed = finish(t, f->screen);

    if (t->picked_voice >= 0) {
        t->voice = (UWORD)t->picked_voice;
        t->picked_voice = -1;
        return MCDOCK_LIVE_REDRAW | (t->on || owed ? 200 : 0);
    }
    if (t->asked_sec) {
        n = t->asked_sec;
        t->asked_sec = 0;
        start_sec(t, n);
        return MCDOCK_LIVE_REDRAW | 200;
    }
    if (!t->on) {
        return (owed || (t->proc.alive && (t->job == JOB_ASK || t->job == JOB_VOICE))) ? 200 : 0;
    }
    n = (LONG)((now() - t->last) / g_ticks);
    t->last += (ULONG)n * g_ticks;
    if (t->watch) {
        t->passed += n;
        if (t->passed >= WATCH_MAX) {
            t->passed = WATCH_MAX;
            t->on = FALSE;
            return MCDOCK_LIVE_REDRAW;
        }
        if (t->passed / 100 == t->drawn) return 200;
        t->drawn = t->passed / 100;
        return MCDOCK_LIVE_REDRAW | 200;
    }
    t->left -= n;
    if (t->left <= 0) {
        t->on = FALSE;
        t->left = 0;
        t->open = TRUE;
        t->ended_sec = t->def_sec;
        t->end_sound = t->end_note = TRUE;
        return MCDOCK_LIVE_REDRAW | (finish(t, f->screen) ? 200 : 0);
    }

    sec = (t->left + 99) / 100;
    for (i = 0; i < CUE_COUNT; i++) {
        ULONG bit = 1UL << i;
        if (!(t->cues_done & bit) && sec <= cue_sec[i]) {
            t->cues_done |= bit;
            trigger_cue(t, (int)i);
            break;
        }
    }

    seen = t->left > 6000 ? 1000 + (t->left + 5999) / 6000 * 100 + t->left * 48 / t->total : sec;
    if (seen == t->drawn) return 200;
    t->drawn = seen;
    return MCDOCK_LIVE_REDRAW | 200;
}

void mcdock_draw(ULONG inst, struct McDockCanvas *c) {
    Timer *t = (Timer *)inst;
    char v[12];
    LONG sec = t->passed / 100;
    int i, upto = t->watch ? (int)(sec % 60 * 48 / 60) : t->on ? (int)((t->left * 48 + t->total - 1) / t->total) : 48;
    ULONG argb = !t->on ? 0xFF8C98AA : t->watch ? 0xFF4FA3E0 : t->left <= 6000 ? 0xFFF0A030 : 0xFF57B95F;

    md_line(c, 128, 14, 128, 40, 34, 0xFF8C98AA);
    md_circle(c, 128, 140, 110, 0x50000000);
    md_circle(c, 128, 136, 110, 0xFFD5DBE5);
    md_circle(c, 128, 136, 100, 0xFF23262E);
    for (i = 0; i < upto; i++) {
        int k = (i + 1) % 48;
        md_line(c, 128 + sine[i] * 82 / 256, 136 - sine[(i + 12) % 48] * 82 / 256,
                128 + sine[k] * 82 / 256, 136 - sine[(k + 12) % 48] * 82 / 256, 18, argb);
    }
    v[0] = '\0';
    if (t->watch) {
        if (sec < 60) mp_add_num(v, sec, sizeof(v));
        else clock_text(v, sec, sizeof(v));
        mt_text(c, 128, 136, sec < 60 ? 72 : sec < 600 ? 40 : 32, v, t->on ? 0xFFFFFFFF : 0xFFC8D0DC);
        return;
    }
    if (!t->on) {
        if (t->def_sec < 60) {
            mp_add_num(v, t->def_sec, sizeof(v));
            mp_add(v, "s", sizeof(v));
            mt_text(c, 128, 136, 52, v, 0xFFC8D0DC);
        } else if ((t->def_sec % 60) == 0) {
            mp_add_num(v, t->def_sec / 60, sizeof(v));
            mt_text(c, 128, 136, v[2] ? 50 : 72, v, 0xFFC8D0DC);
        } else {
            clock_text(v, t->def_sec, sizeof(v));
            mt_text(c, 128, 136, 40, v, 0xFFC8D0DC);
        }
        return;
    }
    mp_add_num(v, t->left > 6000 ? (t->left + 5999) / 6000 : (t->left + 99) / 100, sizeof(v));
    mt_text(c, 128, 136, v[2] ? 50 : 72, v, 0xFFFFFFFF);
}

ULONG mcdock_tick(ULONG inst) { return 0; }
ULONG mcdock_drop(ULONG inst, const struct McDockDrop *d) { return 0; }
ULONG mcdock_open(ULONG inst, char *buf, ULONG size) {
    Timer *t = (Timer *)inst;
    if (!t->open) return 0;
    t->open = FALSE;
    Forbid();
    mp_add(buf, g_run, size);
    Permit();
    return (ULONG)(buf[0] != 0);
}

ULONG mcdock_click(ULONG inst) {
    Timer *t = (Timer *)inst;
    if (t->on) t->on = FALSE;
    else if (t->watch) watch_start(t);
    else start_sec(t, t->def_sec);
    return MCDOCK_CLICK_REDRAW;
}

void mcdock_menu(ULONG inst, struct McDockMenu *m) {
    Timer *t = (Timer *)inst;
    const char *vname = (t->voice < g_voice_count) ? g_voices[t->voice].label : "?";
    int i;
    for (i = 0; i < PRESETS; i++) minutes_text(m->item[i].label, preset[i], sizeof(m->item[i].label));
    mp_add(m->item[i].label, g_polish ? "Inny czas..." : "Another time...", sizeof(m->item[i].label));
    i++;
    mp_add(m->item[i].label, g_polish ? "G\263os: " : "Voice: ", sizeof(m->item[i].label));
    mp_add(m->item[i].label, vname, sizeof(m->item[i].label));
    mp_add(m->item[i].label, "...", sizeof(m->item[i].label));
    i++;
    mp_add(m->item[i].label, g_polish ? "Na koniec uruchom..." : "Start at the end...", sizeof(m->item[i].label));
    m->item[i].check = TRUE;
    m->item[i].checked = (BOOL)(g_run[0] != 0);
    i++;
    mp_add(m->item[i].label, g_polish ? "Stoper" : "Stopwatch", sizeof(m->item[i].label));
    m->item[i].check = TRUE;
    m->item[i].checked = t->watch;
    m->count = PRESETS + 4;   /* 6 + 4 = 10 == MCDOCK_MENU_MAX */
}

void mcdock_pick(ULONG inst, ULONG entry) {
    Timer *t = (Timer *)inst;
    if (entry < PRESETS) {
        start_sec(t, (LONG)preset[entry] * 60);
    } else if (entry == PRESETS + 3) {
        t->watch = (BOOL)!t->watch;
        t->on = FALSE;
        t->passed = 0;
        save(t);
        if (t->watch) watch_start(t);
    } else if (!t->proc.alive) {
        if (entry == PRESETS) t->job = JOB_ASK;
        else if (entry == PRESETS + 1) t->job = JOB_VOICE;
        else t->job = JOB_RUN;
        mp_start(&t->proc, run, t);
    }
}

void mcdock_text(ULONG inst, char *buf, ULONG size) {
    Timer *t = (Timer *)inst;
    const char *vname = (t->voice < g_voice_count) ? g_voices[t->voice].label : "?";
    buf[0] = '\0';
    if (t->watch) {
        mp_add(buf, g_polish ? "Stoper: " : "Stopwatch: ", size);
        if (t->on || t->passed) {
            clock_text(buf, t->passed / 100, size);
            mp_add(buf, ", ", size);
        }
        mp_add(buf, t->on ? (g_polish ? "kliknij, aby zatrzyma\346" : "click to stop")
                          : (g_polish ? "kliknij, aby zacz\261\346 od zera" : "click to start from zero"), size);
        return;
    }
    if (t->on) {
        LONG s = (t->left + 99) / 100;
        mp_add(buf, g_polish ? "Zosta\263o " : "Left: ", size);
        clock_text(buf, s, size);
        mp_add(buf, " [", size);
        mp_add(buf, vname, size);
        mp_add(buf, "]", size);
    } else {
        mp_add(buf, g_polish ? "Minutnik: " : "Timer: ", size);
        duration_text(buf, t->def_sec, size);
        mp_add(buf, " [", size);
        mp_add(buf, vname, size);
        mp_add(buf, "]", size);
    }
}
