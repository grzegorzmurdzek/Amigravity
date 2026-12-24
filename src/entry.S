	.section .text.entry, "ax", @progbits
	.global _start
	.extern amiga_main
/* The Dock needs more than the shell's default 4K: run on our own stack. */
	.set STACK_BYTES, 32768
_start:
	movem.l	%d2/%a2/%a6,-(%sp)
	move.l	4.w,%a6
	move.l	#STACK_BYTES,%d0
	moveq	#1,%d1			/* MEMF_PUBLIC */
	jsr	-684(%a6)			/* AllocVec */
	tst.l	%d0
	jeq	1f				/* no memory: stay on the caller's stack */
	lea	swap_struct,%a0
	move.l	%d0,(%a0)			/* stk_Lower */
	add.l	#STACK_BYTES,%d0
	move.l	%d0,4(%a0)			/* stk_Upper */
	move.l	%d0,8(%a0)			/* stk_Pointer */
	jsr	-732(%a6)			/* StackSwap: the struct now holds the old one */
	jsr	amiga_main
	move.l	%d0,%d2
	move.l	4.w,%a6
	lea	swap_struct,%a0
	jsr	-732(%a6)			/* back to the caller's stack */
	lea	swap_struct,%a0
	move.l	(%a0),%a1
	jsr	-690(%a6)			/* FreeVec */
	move.l	%d2,%d0
	movem.l	(%sp)+,%d2/%a2/%a6
	rts
1:	jsr	amiga_main
	movem.l	(%sp)+,%d2/%a2/%a6
	rts

	.section .bss
	.even
swap_struct:
	.space	12

	.section .text
	.global mc_backfill_entry
	.extern mc_backfill_c
/* AmigaOS Layer BackFill Hook: A0=Hook, A2=RastPort, A1=BackFillMsg.
 * Preserve A2 and A6 (-ffixed-a6) across the C call. */
mc_backfill_entry:
	movem.l	%a2/%a6,-(%sp)
	move.l	%a1,-(%sp)
	move.l	%a2,-(%sp)
	move.l	%a0,-(%sp)
	jsr	mc_backfill_c
	lea	12(%sp),%sp
	movem.l	(%sp)+,%a2/%a6
	rts

	.global mc_wb_sc_entry
	.extern mc_wb_sc_c
/* AmigaOS Workbench SetupCleanup Hook (V45): A0=Hook, A2=reserved, A1=SetupCleanupHookMsg.
 * Preserve A2 and A6 (-ffixed-a6) across the C call. Returns LONG in D0. */
mc_wb_sc_entry:
	movem.l	%a2/%a6,-(%sp)
	move.l	%a1,-(%sp)
	move.l	%a2,-(%sp)
	move.l	%a0,-(%sp)
	jsr	mc_wb_sc_c
	lea	12(%sp),%sp
	movem.l	(%sp)+,%a2/%a6
	rts

	.global mc_pick_entry

/* The list of our own cycle button opens (prefs_mui.c): hook in a0. */
mc_pick_entry:
	movem.l	%a2/%a6,-(%sp)
	move.l	%a0,-(%sp)
	jsr	mc_pick_open
	addq.l	#4,%sp
	movem.l	(%sp)+,%a2/%a6
	rts

	.global mc_lib_call
/* LONG mc_lib_call(base, offset, d0, d1, d2, d3, a0, a1, a2, a3): for libraries
 * whose base belongs to one process only (bsdsocket.library). */
mc_lib_call:
	movem.l	%d2-%d3/%a2-%a3/%a5-%a6,-(%sp)
	move.l	28(%sp),%a6
	move.l	32(%sp),%a5
	add.l	%a6,%a5
	movem.l	36(%sp),%d0-%d3/%a0-%a3
	jsr	(%a5)
	movem.l	(%sp)+,%d2-%d3/%a2-%a3/%a5-%a6
	rts
