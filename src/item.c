/* Running what a Dock item is set to do. */
#include "item.h"
#include "app_ctl.h"
#include "amiga_rt.h"

#include <exec/memory.h>
#include <dos/dos.h>
#include <dos/dosextens.h>
#include <dos/dostags.h>
#include <workbench/workbench.h>
#include <workbench/icon.h>
#include <proto/exec.h>
#include <proto/dos.h>
#include <proto/wb.h>
#include <proto/icon.h>

extern struct Library *WorkbenchBase;
extern struct Library *IconBase;

#define LINE_MAX 1024
#define DROP_MAX 8    /* files taken from one drop */

/* No "Insert volume" requesters while we probe and launch. */
static APTR quiet_on(void) {
    struct Process *me = (struct Process *)FindTask(NULL);
    APTR old = me->pr_WindowPtr;
    me->pr_WindowPtr = (APTR)-1L;
    return old;
}

static void quiet_off(APTR old) {
    ((struct Process *)FindTask(NULL))->pr_WindowPtr = old;
}

static void run_shell(const char *line) {
    struct TagItem tags[6];
    BPTR in = Open((CONST_STRPTR)"NIL:", MODE_OLDFILE);
    /* a window appears only if the command has something to say */
    BPTR out = Open((CONST_STRPTR)"CON:0/40//200/Amigravity/AUTO/CLOSE/WAIT", MODE_NEWFILE);

    tags[0].ti_Tag = SYS_Asynch;    tags[0].ti_Data = TRUE;
    tags[1].ti_Tag = SYS_Input;     tags[1].ti_Data = (ULONG)in;
    tags[2].ti_Tag = SYS_Output;    tags[2].ti_Data = (ULONG)out;
    tags[3].ti_Tag = SYS_UserShell; tags[3].ti_Data = TRUE;
    tags[4].ti_Tag = NP_StackSize;  tags[4].ti_Data = 32768;
    tags[5].ti_Tag = TAG_DONE;      tags[5].ti_Data = 0;
    if (SystemTagList((CONST_STRPTR)line, tags) == -1) {
        if (in) Close(in);
        if (out) Close(out);
    }
}

static void add_quoted(char *line, const char *s);

static const char *item_basename(const char *p) {
    const char *b = p;
    if (!p) return "";
    while (*p) {
        if (*p == '/' || *p == ':') b = p + 1;
        p++;
    }
    return b;
}

/* True if the path refers to the system Shell/CLI project icon. */
static BOOL is_shell_tool(const char *tool) {
    const char *bn = item_basename(tool);
    return (BOOL)(rt_stricmp(bn, "CLI") == 0 ||
                  rt_stricmp(bn, "NewShell") == 0 ||
                  rt_stricmp(bn, "NewCLI") == 0 ||
                  rt_stricmp(bn, "Shell") == 0);
}

/* ---- Starting a program the way Workbench does ------------------------------ */

/* One started program. It hands the message back when it ends. The port has no
 * signal: item_reap() looks at it. */
typedef struct WbRun {
    struct WBStartup msg;
    struct WBArg arg[1 + DROP_MAX];      /* the program, then what it opens */
    char name[1 + DROP_MAX][108];
    BPTR cd;                  /* the current directory it starts in */
} WbRun;

static struct MsgPort *run_port;
static LONG run_count;

static void wb_free(WbRun *r) {
    int i;
    if (r->msg.sm_Segment) UnLoadSeg(r->msg.sm_Segment);
    for (i = 0; i <= DROP_MAX; i++) if (r->arg[i].wa_Lock) UnLock(r->arg[i].wa_Lock);
    if (r->cd) UnLock(r->cd);
    FreeVec(r);
}

/* Lets go of what the finished programs used. */
void item_reap(void) {
    WbRun *r;
    while (run_port && (r = (WbRun *)GetMsg(run_port)) != NULL) {
        run_count--;
        wb_free(r);
    }
}

/* At the end: a program that still runs keeps its message and the port. */
void item_cleanup(void) {
    item_reap();
    if (run_port && run_count == 0) {
        FreeVec(run_port);
        run_port = NULL;
    }
}

/* The drawer holding a file, or 0 if the file is not there. */
static BPTR drawer_of(const char *file) {
    BPTR lock = Lock((CONST_STRPTR)file, ACCESS_READ);
    BPTR dir;
    if (!lock) return 0;
    dir = ParentDir(lock);
    UnLock(lock);
    return dir;
}

/* Finds a default tool given by name only, as Workbench would. */
static BPTR find_tool(const char *tool, BPTR project_dir, char *full, ULONG len) {
    static const char *const dirs[] = {
        "C:", "SYS:Utilities", "SYS:Tools", "SYS:System", "SYS:"
    };
    BPTR old = CurrentDir(project_dir);
    BPTR dir = drawer_of(tool);
    ULONG i;

    CurrentDir(old);
    rt_strncpy(full, tool, len);
    for (i = 0; !dir && i < sizeof(dirs) / sizeof(dirs[0]); i++) {
        rt_strncpy(full, dirs[i], len);
        if (AddPart((STRPTR)full, (CONST_STRPTR)tool, len)) dir = drawer_of(full);
    }
    return dir;
}

/* Starts tool as Workbench would, so the program finds the tool types of its own
 * icon, or of the project's when there is one. The project itself need not exist,
 * only its icon: WHDLoad games are made like that. files: dropped on the program.
 * icon: the one the start comes from, for the stack and TOOLPRI. */
static BOOL wb_start(const char *tool, const char *project, const struct WBArg *files,
                     LONG count, const struct DiskObject *icon) {
    struct TagItem t[15];
    struct Process *pr;
    char full[256];
    WbRun *r;
    BPTR old;
    LONG i, n = 1, pri = 0, stack = icon->do_StackSize;
    CONST_STRPTR tt;

    item_reap();
    if (!run_port) {
        run_port = (struct MsgPort *)AllocVec(sizeof(*run_port), MEMF_PUBLIC | MEMF_CLEAR);
        if (!run_port) return FALSE;
        run_port->mp_Node.ln_Type = NT_MSGPORT;
        run_port->mp_Flags = PA_IGNORE;
        rt_newlist(&run_port->mp_MsgList);
    }
    r = (WbRun *)AllocVec(sizeof(*r), MEMF_PUBLIC | MEMF_CLEAR);
    if (!r) return FALSE;

    if (project) {
        /* the project's drawer */
        LONG len = (LONG)((const char *)PathPart((CONST_STRPTR)project) - project);
        if (len >= (LONG)sizeof(full)) len = sizeof(full) - 1;
        memcpy(full, project, (ULONG)len);
        full[len] = '\0';
        r->arg[1].wa_Lock = Lock((CONST_STRPTR)full, ACCESS_READ);
        if (r->arg[1].wa_Lock) r->arg[0].wa_Lock = find_tool(tool, r->arg[1].wa_Lock, full, sizeof(full));
        rt_strncpy(r->name[1], (const char *)FilePart((CONST_STRPTR)project), sizeof(r->name[1]));
        n = 2;
    } else {
        rt_strncpy(full, tool, sizeof(full));
        r->arg[0].wa_Lock = drawer_of(tool);
        for (i = 0; i < count && n <= DROP_MAX; i++) {
            if (!files[i].wa_Lock) continue;
            r->arg[n].wa_Lock = DupLock(files[i].wa_Lock);
            if (!r->arg[n].wa_Lock) continue;
            if (files[i].wa_Name) rt_strncpy(r->name[n], (const char *)files[i].wa_Name, sizeof(r->name[n]));
            n++;
        }
    }
    if (!r->arg[0].wa_Lock) {
        wb_free(r);
        return FALSE;
    }
    rt_strncpy(r->name[0], (const char *)FilePart((CONST_STRPTR)full), sizeof(r->name[0]));
    for (i = 0; i < n; i++) r->arg[i].wa_Name = (STRPTR)r->name[i];

    old = CurrentDir(r->arg[0].wa_Lock);
    r->msg.sm_Segment = LoadSeg((CONST_STRPTR)r->name[0]);
    CurrentDir(old);
    if (!r->msg.sm_Segment) {      /* a script, for one */
        wb_free(r);
        return FALSE;
    }

    if (stack < 8192) stack = 8192;
    if (icon->do_ToolTypes &&
        (tt = (CONST_STRPTR)FindToolType((CONST_STRPTR *)icon->do_ToolTypes, (CONST_STRPTR)"TOOLPRI")) != NULL) {
        if (StrToLong(tt, &pri) <= 0 || pri < -128 || pri > 127) pri = 0;
    }
    t[0].ti_Tag = NP_Seglist;     t[0].ti_Data = (ULONG)r->msg.sm_Segment;
    t[1].ti_Tag = NP_FreeSeglist; t[1].ti_Data = FALSE;
    t[2].ti_Tag = NP_Name;        t[2].ti_Data = (ULONG)r->name[0];
    t[3].ti_Tag = NP_StackSize;   t[3].ti_Data = (ULONG)stack;
    t[4].ti_Tag = NP_WindowPtr;   t[4].ti_Data = 0;    /* ours is silenced just now */
    t[5].ti_Tag = NP_HomeDir;     t[5].ti_Data = (ULONG)DupLock(r->arg[0].wa_Lock);
    t[6].ti_Tag = NP_CurrentDir;  t[6].ti_Data = (ULONG)(r->cd = DupLock(r->arg[project ? 1 : 0].wa_Lock));
    t[7].ti_Tag = NP_Priority;    t[7].ti_Data = (ULONG)pri;
    /* No files at all, as from Workbench. With the default NIL: ones the C startup
     * code of some programs closes them, then DOS does it again: alert 0700000E. */
    t[8].ti_Tag = NP_Input;        t[8].ti_Data = 0;
    t[9].ti_Tag = NP_CloseInput;   t[9].ti_Data = FALSE;
    t[10].ti_Tag = NP_Output;      t[10].ti_Data = 0;
    t[11].ti_Tag = NP_CloseOutput; t[11].ti_Data = FALSE;
    t[12].ti_Tag = NP_ConsoleTask; t[12].ti_Data = 0;   /* nor the console of our Shell */
    t[13].ti_Tag = NP_CopyVars;    t[13].ti_Data = FALSE;
    t[14].ti_Tag = TAG_DONE;       t[14].ti_Data = 0;
    pr = CreateNewProc(t);
    if (!pr) {
        if (t[5].ti_Data) UnLock((BPTR)t[5].ti_Data);
        wb_free(r);
        return FALSE;
    }
    /* DOS would free whatever directory the program is in when it ends. Many go to a
     * drawer from our message and stay there, so that lock would be freed twice and
     * crash us. wb_free() frees both. The program still waits for the message. */
    if (r->cd) pr->pr_Flags &= ~PRF_FREECURRDIR;
    r->msg.sm_Message.mn_Node.ln_Type = NT_MESSAGE;
    r->msg.sm_Message.mn_ReplyPort = run_port;
    r->msg.sm_Message.mn_Length = sizeof(struct WBStartup);
    r->msg.sm_Process = &pr->pr_MsgPort;
    r->msg.sm_NumArgs = n;
    r->msg.sm_ArgList = r->arg;
    run_count++;
    PutMsg(&pr->pr_MsgPort, &r->msg.sm_Message);
    return TRUE;
}

/* A program that has an icon, with the files dropped on it if any. Without an icon
 * there are no tool types: such a program is left to the Shell. */
static BOOL start_program(const char *path, const struct WBArg *files, LONG count) {
    struct DiskObject *dobj;
    BOOL ok = FALSE;

    if (!IconBase || (dobj = GetDiskObject((STRPTR)path)) == NULL) return FALSE;
    if (dobj->do_Type == WBTOOL) ok = wb_start(path, NULL, files, count, dobj);
    FreeDiskObject(dobj);
    return ok;
}

/* Fallback launcher for WBPROJECT icons (such as SYS:System/Shell) when
 * OpenWorkbenchObjectA() returns FALSE (e.g. under DOpus5 or older OS). */
static BOOL launch_project_icon(const char *path) {
    struct DiskObject *dobj;
    const char *def_tool;
    char line[LINE_MAX];
    BOOL handled = FALSE;

    if (IconBase && (dobj = GetDiskObject((STRPTR)path)) != NULL) {
        if (dobj->do_Type == WBPROJECT && dobj->do_DefaultTool && dobj->do_DefaultTool[0]) {
            def_tool = (const char *)dobj->do_DefaultTool;
            if (is_shell_tool(def_tool)) {
                CONST_STRPTR win_spec = NULL;
                CONST_STRPTR from_spec = NULL;
                if (dobj->do_ToolTypes) {
                    win_spec = FindToolType((CONST_STRPTR *)dobj->do_ToolTypes, (CONST_STRPTR)"WINDOW");
                    from_spec = FindToolType((CONST_STRPTR *)dobj->do_ToolTypes, (CONST_STRPTR)"FROM");
                }
                rt_strncpy(line, "NewShell", sizeof(line));
                if (win_spec && win_spec[0]) {
                    add_quoted(line, (const char *)win_spec);
                } else {
                    add_quoted(line, "CON:0/50/640/200/AmigaShell/CLOSE");
                }
                if (from_spec && from_spec[0]) {
                    rt_strcat_safe(line, " FROM", sizeof(line));
                    add_quoted(line, (const char *)from_spec);
                }
                run_shell(line);
                handled = TRUE;
            } else if (wb_start(def_tool, path, NULL, 0, dobj)) {
                handled = TRUE;
            } else {
                line[0] = '\0';
                add_quoted(line, def_tool);
                add_quoted(line, path);
                run_shell(line);
                handled = TRUE;
            }
        }
        FreeDiskObject(dobj);
    }

    if (!handled && rt_stricmp(path, "SYS:System/Shell") == 0) {
        run_shell("NewShell \"CON:0/50/640/200/AmigaShell/CLOSE\"");
        handled = TRUE;
    }
    return handled;
}

/* A drawer or disk while Directory Opus 5 stands in for Workbench: a lister. */
static BOOL open_lister(const char *path) {
    static struct FileInfoBlock fib __attribute__((aligned(4)));
    char full[256];
    char line[300];
    char port[8];
    BPTR lock = Lock((CONST_STRPTR)path, ACCESS_READ);
    BOOL drawer;
    int i;

    if (!lock) return FALSE;
    /* the full name: PROGDIR: and the like mean something else over there */
    drawer = (BOOL)(Examine(lock, &fib) && fib.fib_DirEntryType > 0 &&
                    NameFromLock(lock, (STRPTR)full, sizeof(full)));
    UnLock(lock);
    if (!drawer) return FALSE;

    /* no quotes: Opus takes the rest of the line, spaces too, as the name */
    rt_strncpy(line, "lister new ", sizeof(line));
    rt_strcat_safe(line, full, sizeof(line));
    rt_strncpy(port, "DOPUS.1", sizeof(port));
    for (i = 1; i <= 4; i++) {
        port[6] = (char)('0' + i);
        if (app_ctl_command(port, line)) return TRUE;
    }
    return FALSE;
}

void item_launch(const char *path) {
    APTR old;
    BOOL ok = FALSE;

    if (!path || !path[0]) return;
    old = quiet_on();
    if (WorkbenchBase && WorkbenchBase->lib_Version >= 44) {
        ok = OpenWorkbenchObjectA((CONST_STRPTR)path, NULL);
    }
    if (!ok) {
        if (!open_lister(path) && !start_program(path, NULL, 0) && !launch_project_icon(path)) {
            BPTR lock = Lock((CONST_STRPTR)path, ACCESS_READ);
            if (lock) {
                /* a volume, drawer or program name may hold spaces */
                char line[LINE_MAX];
                UnLock(lock);
                line[0] = '\0';
                add_quoted(line, path);
                run_shell(line);
            } else {
                run_shell(path);
            }
        }
    }
    quiet_off(old);
}

/* Appends s, quoted the AmigaDOS way, with a space in front. */
static void add_quoted(char *line, const char *s) {
    ULONG n = rt_strlen(line);

    if (n && line[n - 1] != ' ' && n + 1 < LINE_MAX) line[n++] = ' ';
    if (n + 2 >= LINE_MAX) return;
    line[n++] = '"';
    while (*s && n + 3 < LINE_MAX) {
        if (*s == '"' || *s == '*') line[n++] = '*';
        line[n++] = *s++;
    }
    line[n++] = '"';
    line[n] = '\0';
}

/* A program or a script, as opposed to a file some program shows. */
static BOOL is_runnable(const char *path, LONG protection) {
    BPTR fh;
    ULONG head = 0;
    if (protection & FIBF_SCRIPT) return TRUE;
    fh = Open((CONST_STRPTR)path, MODE_OLDFILE);
    if (!fh) return TRUE;
    if (Read(fh, &head, 4) != 4) head = 0;
    Close(fh);
    return (BOOL)(head == 0x000003F3UL);
}

void item_run(const char *cmd) {
    APTR old;
    BPTR lock;
    BOOL workbench = FALSE, exists = FALSE, shown = FALSE;

    if (!cmd || !cmd[0]) return;
    old = quiet_on();
    lock = Lock((CONST_STRPTR)cmd, ACCESS_READ);
    if (lock) {
        static struct FileInfoBlock fib __attribute__((aligned(4)));
        char info[180];
        BPTR il;

        exists = TRUE;
        if (Examine(lock, &fib)) {
            if (fib.fib_DirEntryType > 0) workbench = TRUE;
            else shown = (BOOL)!is_runnable(cmd, fib.fib_Protection);
        }
        UnLock(lock);
        rt_strncpy(info, cmd, sizeof(info));
        rt_strcat_safe(info, ".info", sizeof(info));
        il = Lock((CONST_STRPTR)info, ACCESS_READ);
        if (il) {
            UnLock(il);
            workbench = TRUE;
        }
    }
    quiet_off(old);

    if (workbench) {
        item_launch(cmd);
    } else if (exists) {
        /* no icon: a script or a program, or a file for MultiView (Workbench says it has
         * opened one and does nothing); the name may hold spaces */
        char line[LINE_MAX];
        line[0] = '\0';
        if (shown) rt_strncpy(line, "SYS:Utilities/MultiView", sizeof(line));
        add_quoted(line, cmd);
        old = quiet_on();
        run_shell(line);
        quiet_off(old);
    } else {
        old = quiet_on();
        run_shell(cmd);
        quiet_off(old);
    }
}

/* The full name of a dropped object. */
static BOOL arg_path(const struct WBArg *a, char *out, ULONG len) {
    if (!a->wa_Lock || !NameFromLock(a->wa_Lock, (STRPTR)out, (LONG)len)) return FALSE;
    if (a->wa_Name && a->wa_Name[0]) {
        return (BOOL)(AddPart((STRPTR)out, (CONST_STRPTR)a->wa_Name, len) != 0);
    }
    return TRUE;
}

/* Workbench's "open this with that program". */
static BOOL open_with(const char *program, const struct WBArg *args, LONG count) {
    struct TagItem tags[2 * DROP_MAX + 1];
    LONG i, n = 0;

    if (!WorkbenchBase || WorkbenchBase->lib_Version < 44) return FALSE;
    for (i = 0; i < count && i < DROP_MAX; i++) {
        if (!args[i].wa_Lock) continue;
        tags[n].ti_Tag = WBOPENA_ArgLock; tags[n++].ti_Data = (ULONG)args[i].wa_Lock;
        tags[n].ti_Tag = WBOPENA_ArgName;
        tags[n++].ti_Data = (ULONG)(args[i].wa_Name ? args[i].wa_Name : (STRPTR)"");
    }
    tags[n].ti_Tag = TAG_DONE;
    tags[n].ti_Data = 0;
    return (BOOL)(n && OpenWorkbenchObjectA((CONST_STRPTR)program, tags));
}

void item_drop(const char *program, const McItemExtra *x, const struct WBArg *args, LONG count) {
    static char line[LINE_MAX];
    static char files[LINE_MAX];
    char path[200];
    const char *cmd;
    const char *mark = NULL;
    APTR old;
    LONG i;

    old = quiet_on();
    if (x->drop_mode == MC_DROP_OPEN &&
        (open_with(program, args, count) || start_program(program, args, count))) {
        quiet_off(old);
        return;
    }

    files[0] = '\0';
    for (i = 0; i < count && i < DROP_MAX; i++) {
        if (arg_path(&args[i], path, sizeof(path))) add_quoted(files, path);
    }
    if (!files[0]) {
        quiet_off(old);
        return;
    }

    line[0] = '\0';
    if (x->drop_mode == MC_DROP_CMD && x->drop_cmd[0]) {
        cmd = x->drop_cmd;
        for (i = 0; cmd[i]; i++) {
            if (cmd[i] == '{' && cmd[i + 1] == '}') {
                mark = cmd + i;
                break;
            }
        }
        if (mark) {
            ULONG head = (ULONG)(mark - cmd);
            if (head >= LINE_MAX) head = LINE_MAX - 1;
            memcpy(line, cmd, head);
            line[head] = '\0';
            rt_strcat_safe(line, files, LINE_MAX);
            rt_strcat_safe(line, mark + 2, LINE_MAX);
        } else {
            rt_strncpy(line, cmd, LINE_MAX);
            rt_strcat_safe(line, " ", LINE_MAX);
            rt_strcat_safe(line, files, LINE_MAX);
        }
    } else {
        add_quoted(line, program);
        rt_strcat_safe(line, " ", LINE_MAX);
        rt_strcat_safe(line, files, LINE_MAX);
    }
    run_shell(line);
    quiet_off(old);
}
