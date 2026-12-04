; An example port's src/port/port_entry.i (PORT.md): the assembler side of the port
; interface; rt_entry.s includes it first. Only macros: no symbol is defined here, so the
; tree's object keeps its own symbols in its own order.

; Build variants: the port's Makefiles define PORT_REPLAY for the diagnostic replay image.
	ifd	PORT_REPLAY
RT_REPLAY	macro
	endm
	endif

; The options rt_entry.s compiles, one empty macro for each that port_config.h sets to 1
; (RT_EMS, RT_DEV_OPL_TIMERS, RT_DEV_DSP, RT_IRQ1_GUEST, RT_OPL_ADLIB, RT_VIDEO_PLANAR,
; RT_POINTER_SPRITE); scripts/lint_dos_runtime.py checks that the two agree.
RT_DEV_OPL_TIMERS	macro
	endm
RT_IRQ1_GUEST	macro
	endm
RT_OPL_ADLIB	macro
	endm

; The private guest stack of interrupt handlers (port_config.h RT_IRQ_SS, RT_IRQ_SP;
; PLACEHOLDER).
PORT_IRQ_STACK	macro
IRQ_SS	equ	$b000
IRQ_SP	equ	$8000
	endm

; High-level entries: none.
PORT_HLE_XDEF	macro
	endm
PORT_HLE_XREF	macro
	endm
PORT_HLE_CODE	macro
	endm
