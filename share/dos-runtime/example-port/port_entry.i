; An example port's src/port/port_entry.i (PORT.md): the assembler side of the port
; interface; rt_entry.s includes it first. Only macros: no symbol is defined here, so the
; tree's object keeps its own symbols in its own order.

; Build variants: the port's Makefiles define PORT_REPLAY for the diagnostic replay image.
	ifd	PORT_REPLAY
RT_REPLAY	macro
	endm
	endif

; The options rt_entry.s and audio/fm_effect_run.s compile, one empty macro for each that
; port_config.h sets to 1 (port.h lists them: RT_EMS, RT_DEV_DSP, RT_KEY_IDLE, RT_BENCH,
; RT_VRAM_WINDOW, ..., FM_EFFECT_FIXES); `python3 -m amigaxdev.dosrt lint PROJECT
; [--port DIR]` checks that the two agree.
RT_DEV_OPL_TIMERS	macro
	endm
RT_IRQ1_GUEST	macro
	endm
RT_OPL_ADLIB	macro
	endm
RT_KEY_IDLE	macro
	endm
RT_KEY_INT15	macro
	endm
RT_FAR_RETURN_REDIRECT	macro
	endm
RT_VRAM_STRAY_AT	macro
	endm
RT_BENCH	macro
	endm
FM_EFFECT_FIXES	macro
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
