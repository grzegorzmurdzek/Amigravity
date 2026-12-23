/* Common Exec library housekeeping shared by all *.mcdock plugins. */
#include "mcdock.h"

#include <exec/execbase.h>
#include <exec/libraries.h>
#include <exec/nodes.h>
#include <libraries/locale.h>
#include <proto/exec.h>
#include <proto/locale.h>

struct ExecBase *SysBase;
static ULONG g_seglist;

static void free_base(struct Library *lib) {
    FreeMem((UBYTE *)lib - lib->lib_NegSize, (ULONG)lib->lib_NegSize + lib->lib_PosSize);
}

ULONG mcdock_libcore_init(struct Library *lib, ULONG seglist, struct ExecBase *sys) {
    SysBase = sys;
    g_seglist = seglist;
    lib->lib_Node.ln_Type = NT_LIBRARY;
    lib->lib_Node.ln_Name = (char *)mcdock_name;
    lib->lib_Flags = LIBF_SUMUSED | LIBF_CHANGED;
    lib->lib_Version = 1;
    lib->lib_Revision = 0;
    lib->lib_IdString = (APTR)mcdock_id;
    if (!mcdock_lib_init()) {
        free_base(lib);
        return 0;
    }
    return (ULONG)lib;
}

ULONG mcdock_libcore_open(struct Library *lib) {
    lib->lib_OpenCnt++;
    lib->lib_Flags &= (UBYTE)~LIBF_DELEXP;
    return (ULONG)lib;
}

ULONG mcdock_libcore_expunge(struct Library *lib) {
    if (lib->lib_OpenCnt) {
        lib->lib_Flags |= LIBF_DELEXP;
        return 0;
    }
    Remove(&lib->lib_Node);
    mcdock_lib_exit();
    free_base(lib);
    return g_seglist;
}

ULONG mcdock_libcore_close(struct Library *lib) {
    if (lib->lib_OpenCnt) lib->lib_OpenCnt--;
    if (!lib->lib_OpenCnt && (lib->lib_Flags & LIBF_DELEXP)) {
        return mcdock_libcore_expunge(lib);
    }
    return 0;
}

struct LocaleBase *LocaleBase;

BOOL mcdock_polish(void) {
    struct Locale *loc;
    BOOL pl = FALSE;

    LocaleBase = (struct LocaleBase *)OpenLibrary((CONST_STRPTR)"locale.library", 38);
    if (!LocaleBase) return FALSE;
    loc = OpenLocale(NULL);
    if (loc) {
        const char *l = (const char *)loc->loc_PrefLanguages[0];
        pl = (BOOL)(l && (l[0] | 32) == 'p' && (l[1] | 32) == 'o' && (l[2] | 32) == 'l');
        CloseLocale(loc);
    }
    CloseLibrary((struct Library *)LocaleBase);
    LocaleBase = NULL;
    return pl;
}

/* GCC may call these on its own. */
__attribute__((optimize("no-tree-loop-distribute-patterns")))
void *memset(void *d, int c, unsigned long n) {
    UBYTE *p = d;
    while (n--) *p++ = (UBYTE)c;
    return d;
}

__attribute__((optimize("no-tree-loop-distribute-patterns")))
void *memcpy(void *d, const void *s, unsigned long n) {
    UBYTE *p = d;
    const UBYTE *q = s;
    while (n--) *p++ = *q++;
    return d;
}
