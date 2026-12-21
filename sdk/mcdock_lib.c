/* Common Exec library housekeeping shared by all *.mcdock plugins. */
#include "mcdock.h"

#include <exec/execbase.h>
#include <exec/libraries.h>
#include <exec/nodes.h>
#include <proto/exec.h>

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
