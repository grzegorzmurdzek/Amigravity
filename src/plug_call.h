#ifndef MC_PLUG_CALL_H
#define MC_PLUG_CALL_H

#include <exec/types.h>
#include <exec/libraries.h>

/* Calls a plugin library's vector at -lvo with the library base in A6. */
static inline ULONG plug_call(struct Library *lib, LONG lvo, ULONG arg_a0, ULONG arg_a1, ULONG arg_d0) {
    register ULONG d0 __asm__("d0") = arg_d0;
    register ULONG a0 __asm__("a0") = arg_a0;
    register ULONG a1 __asm__("a1") = arg_a1;
    register UBYTE *a2 __asm__("a2") = (UBYTE *)lib - lvo;
    __asm__ volatile ("move.l %%a6,-(%%sp)\n\t"
                      "move.l %[base],%%a6\n\t"
                      "jsr (%%a2)\n\t"
                      "move.l (%%sp)+,%%a6"
                      : "+d" (d0), "+a" (a0), "+a" (a1)
                      : "a" (a2), [base] "r" (lib)
                      : "d1", "cc", "memory");
    return d0;
}

#endif
