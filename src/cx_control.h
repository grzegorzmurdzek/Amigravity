#ifndef MC_CX_CONTROL_H
#define MC_CX_CONTROL_H

#include <exec/types.h>
#include <exec/nodes.h>
#include <exec/lists.h>
#include <exec/tasks.h>
#include <exec/ports.h>
#include <libraries/commodities.h>

extern struct Library *CxBase;

#ifndef COF_ACTIVE
#define COF_ACTIVE 2
#endif

typedef struct McBrokerCopy {
    struct Node     bc_Node;
    char            bc_Name[CBD_NAMELEN];
    char            bc_Title[CBD_TITLELEN];
    char            bc_Descr[CBD_DESCRLEN];
    struct Task    *bc_Task;
    struct MsgPort *bc_Port;
    UWORD           bc_Dummy;
    ULONG           bc_Flags;
} McBrokerCopy;

static __inline__ LONG mc_CopyBrokerList(struct List *blist) {
    register ULONG _res __asm__("d0");
    register ULONG _r_a0 __asm__("a0") = (ULONG)blist;
    __asm__ __volatile__(
        "move.l %%a6,-(%%sp)\n\t"
        "move.l %2,%%a6\n\t"
        "jsr -186(%%a6)\n\t"
        "move.l (%%sp)+,%%a6"
        : "=r"(_res), "+r"(_r_a0)
        : "r"(CxBase)
        : "d1", "a1", "cc", "memory");
    return (LONG)_res;
}

static __inline__ VOID mc_FreeBrokerList(struct List *blist) {
    register ULONG _r_a0 __asm__("a0") = (ULONG)blist;
    __asm__ __volatile__(
        "move.l %%a6,-(%%sp)\n\t"
        "move.l %1,%%a6\n\t"
        "jsr -192(%%a6)\n\t"
        "move.l (%%sp)+,%%a6"
        : "+r"(_r_a0)
        : "r"(CxBase)
        : "d0", "d1", "a1", "cc", "memory");
}

static __inline__ LONG mc_BrokerCommand(CONST_STRPTR name, LONG cmd) {
    register ULONG _r_a0 __asm__("a0") = (ULONG)name;
    register ULONG _r_d0 __asm__("d0") = (ULONG)cmd;
    __asm__ __volatile__(
        "move.l %%a6,-(%%sp)\n\t"
        "move.l %2,%%a6\n\t"
        "jsr -198(%%a6)\n\t"
        "move.l (%%sp)+,%%a6"
        : "+r"(_r_a0), "+r"(_r_d0)
        : "r"(CxBase)
        : "d1", "a1", "cc", "memory");
    return (LONG)_r_d0;
}

#endif
