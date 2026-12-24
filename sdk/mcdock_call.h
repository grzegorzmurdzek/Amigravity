#ifndef MCDOCK_CALL_H
#define MCDOCK_CALL_H
/* A library call by its offset, for libraries whose header the compiler does not take. */
#include <exec/types.h>

static inline ULONG lib_call(APTR base, LONG lvo, ULONG a0v, ULONG a1v, ULONG d0v, ULONG d1v, ULONG d2v) {
    register ULONG d0 __asm__("d0") = d0v;
    register ULONG d1 __asm__("d1") = d1v;
    register ULONG d2 __asm__("d2") = d2v;
    register ULONG a0 __asm__("a0") = a0v;
    register ULONG a1 __asm__("a1") = a1v;
    register ULONG a2 __asm__("a2") = (ULONG)base + (ULONG)lvo;
    register ULONG a3 __asm__("a3") = (ULONG)base;
    __asm__ __volatile__("move.l %%a6,-(%%sp)\n\tmove.l %%a3,%%a6\n\tjsr (%%a2)\n\tmove.l (%%sp)+,%%a6"
                         : "+r"(d0), "+r"(d1), "+r"(a0), "+r"(a1) : "r"(d2), "r"(a2), "r"(a3) : "cc", "memory");
    return d0;
}

#endif
