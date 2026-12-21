/* Library header for *.mcdock plugins: ROMTag, vector table and register glue.
 * GCC's m68k calling convention preserves d2-d7/a2-a6, like AmigaOS, so each
 * vector only has to push its register arguments. The C side returns ULONG
 * (in d0), never pointers (which GCC would return in a0). */

	.section .text.entry, "ax", @progbits
	.global _start
_start:
	moveq	#-1,%d0			| run as a program: do nothing
	rts

romtag:
	.word	0x4AFC			| RTC_MATCHWORD
	.long	romtag
	.long	romtag_end
	.byte	0x80			| RTF_AUTOINIT
	.byte	1			| version
	.byte	9			| NT_LIBRARY
	.byte	0			| priority
	.long	mcdock_name
	.long	mcdock_id
	.long	init_table
romtag_end:

	.balign	4
init_table:
	.long	36			| sizeof(struct Library), rounded up
	.long	func_table
	.long	0
	.long	v_init

func_table:
	.long	v_open
	.long	v_close
	.long	v_expunge
	.long	v_null
	.long	v_query		| -30
	.long	v_create		| -36
	.long	v_dispose		| -42
	.long	v_draw		| -48
	.long	v_tick		| -54
	.long	v_click		| -60
	.long	v_text		| -66
	.long	-1

	.section .text
/* D0 = library base, A0 = seglist, A6 = SysBase */
v_init:
	move.l	%a6,-(%sp)
	move.l	%a0,-(%sp)
	move.l	%d0,-(%sp)
	jsr	mcdock_libcore_init
	lea	12(%sp),%sp
	rts
v_open:
	move.l	%a6,-(%sp)
	jsr	mcdock_libcore_open
	addq.l	#4,%sp
	rts
v_close:
	move.l	%a6,-(%sp)
	jsr	mcdock_libcore_close
	addq.l	#4,%sp
	rts
v_expunge:
	move.l	%a6,-(%sp)
	jsr	mcdock_libcore_expunge
	addq.l	#4,%sp
	rts
v_null:
	moveq	#0,%d0
	rts
v_query:
	moveq	#1,%d0			| MCDOCK_API_VERSION
	rts
v_create:
	jsr	mcdock_create
	rts
v_dispose:
	move.l	%a0,-(%sp)
	jsr	mcdock_dispose
	lea	4(%sp),%sp
	rts
v_draw:
	move.l	%a1,-(%sp)
	move.l	%a0,-(%sp)
	jsr	mcdock_draw
	lea	8(%sp),%sp
	rts
v_tick:
	move.l	%a0,-(%sp)
	jsr	mcdock_tick
	lea	4(%sp),%sp
	rts
v_click:
	move.l	%a0,-(%sp)
	jsr	mcdock_click
	lea	4(%sp),%sp
	rts
v_text:
	move.l	%d0,-(%sp)
	move.l	%a1,-(%sp)
	move.l	%a0,-(%sp)
	jsr	mcdock_text
	lea	12(%sp),%sp
	rts
