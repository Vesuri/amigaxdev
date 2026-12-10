; Runtime entries of the generated-code ABI: guest registers d0-d5/a4/a5 (SP/BP
; mirrored: offset ^ 7FFFh), segment bases a1-a3 = a6 - seg*16 - 7FFFh, guest RAM
; reversed below a6, d6/d7/a0 scratch. C (gcc, 68020 ABI) clobbers d0/d1/a0/a1 only.
; The port's options, private IRQ stack and high-level entries: port_entry.i (port.h).

	include	"port_entry.i"

; State block offsets (the translator's state equates)
G_IRQ	equ	9
G_ES	equ	5
G_SS	equ	3
G_DS	equ	1
	ifmacrod RT_VIDEO_PLANAR
G_DF	equ	12
	endif

; Helper conditions (macros: no symbol). IRQ7_ENTRY: the DSP's IRQ 7 runs from the
; platform's block timer (RT_DEV_DSP without RT_DSP_CARD, whose IRQ 7 is taken at poll
; points). IRQ_ENTRIES: another interrupt entry than IRQ0's shares irq_interrupt (the
; entry in a3). VIDEO_DEVICE: a video memory device behind A0000h (the planar VGA or the
; EGA) takes the device sites' entries.
	ifmacrod RT_DEV_DSP
	ifmacrond RT_DSP_CARD
IRQ7_ENTRY	macro
	endm
	endif
	endif
	ifmacrod IRQ7_ENTRY
IRQ_ENTRIES	macro
	endm
	endif
	ifmacrod RT_IRQ1_GUEST
	ifmacrond IRQ_ENTRIES
IRQ_ENTRIES	macro
	endm
	endif
	endif
	ifmacrod RT_VIDEO_PLANAR
VIDEO_DEVICE	macro
	endm
	endif
	ifmacrod RT_DEV_EGA
	ifmacrond VIDEO_DEVICE
VIDEO_DEVICE	macro
	endm
	endif
	endif

	xdef	rt_int
	xdef	rt_irq
	xdef	rt_irq_back
	ifmacrod RT_KEY_INT15
	xdef	rt_irq_done
	endif
	xdef	rt_irq_async
	xdef	rt_irq_async_back
	xdef	rt_irq_interrupt,rt_irq_interrupt_back
	ifmacrod IRQ7_ENTRY
	xdef	rt_irq7_interrupt
	endif
	ifmacrod RT_IRQ1_GUEST
	xdef	rt_irq1_interrupt
	endif
	xdef	rt_irq_abort
	xdef	rt_exit
	xdef	rt_exit_guest
	xdef	rt_bios_int08
	ifmacrod RT_KEY_INT15
	xdef	rt_bios_int15
	xdef	rt_key_hook,rt_key_hook_back
	endif
	ifmacrod RT_KEY_IDLE
	xdef	rt_idle,rt_idle_poll
	endif
	xdef	rt_fault
	xdef	rt_halt
	xdef	rt_trap
	PORT_HLE_XDEF
	xdef	rt_guest_call
	ifmacrod RT_POINTER_SPRITE
	xdef	rt_hle_pointer_tracked
	endif
	ifmacrod PORT_HLE_CALL_XDEF
	PORT_HLE_CALL_XDEF
	endif
	xdef	rt_in8
	xdef	rt_in16
	xdef	rt_out8
	xdef	rt_out16
	xdef	rt_ret_mismatch
	xdef	rt_ret_far_mismatch
	xdef	rt_dispatch_near
	xdef	rt_dispatch_far
	xdef	rt_stop_unknown
	ifmacrod PORT_HLE_LATE_XDEF
	PORT_HLE_LATE_XDEF
	endif
	xdef	rt_run_guest
	xdef	rt_call_guest_regs
	ifmacrod RT_VIDEO_PLANAR
	xdef	rt_ega_read8,rt_ega_read16,rt_ega_write8,rt_ega_write16,rt_ega_string
	endif
	xref	rt_ega_read_c
	xref	rt_ega_write_c
	xref	rt_ega_string_c
	xref	rt_vga_fast,rt_vga_fast_planes,rt_vga_planes,rt_vga_dirty,rt_vga_blocks
	xdef	rt_vram_mark
	ifmacrod RT_VRAM_WINDOW
	xdef	rt_vram_mark_short
	xdef	rt_vram_ds
	xdef	rt_vdrv_return
	endif
	ifmacrod RT_EMS
	ifmacrod RT_EMS_GUARDS
	xdef	rt_ems_es
	xdef	rt_ems_es_miss
	endif
	ifmacrond RT_EMS_MAP_COPY
	xdef	rt_ems_seg
	endif
	ifmacrod RT_EMS_GUARDS
	ifmacrond RT_EMS_MERGED_ALIASES
	xdef	rt_ems_restore
	endif
	xdef	rt_ems_ds
	xdef	rt_ems_ds_miss
	xdef	rt_ems_ds_leave
	endif
	endif
	ifmacrond RT_VRAM_WINDOW
	xdef	rt_vdrv_return
	endif
	ifmacrod RT_DEV_EGA
	xdef	rt_ega_read8,rt_ega_read16,rt_ega_write8,rt_ega_write16,rt_ega_string
	endif

	xref	rt_r
	xref	smc_expose
	xref	smc_seg_limit
	ifmacrod RT_SMC_WINDOW
	xref	smc_seg_lo
	endif
	xref	rt_guest
	ifmacrod RT_KEY_IDLE
	xref	rt_idle_cs,rt_idle_ip,rt_idle_posted
	endif
	xref	rt_entry_cs
	xref	rt_entry_ip
	xref	rt_deliver_cs
	xref	rt_deliver_ip
	xref	rt_deliver_code
	xref	rt_int_c
	ifmacrod RT_INT67_FAST
	xref	rt_int67_c,rt_bench
	endif
	xref	rt_irq_c
	xref	rt_bios_int08_c
	ifmacrod RT_KEY_INT15
	xref	rt_bios_int15_c
	xref	rt_key_hook_enter
	xref	rt_key_hook_leave
	endif
	xref	rt_fault_c
	xref	rt_halt_c
	xref	rt_trap_c
	xref	rt_port_in
	xref	rt_port_out
	xref	rt_lookup
	xref	rt_ret_mismatch_c
	xref	rt_stop_unknown_c
	xref	rt_vram_rows
	ifmacrond RT_EMS_MAP_COPY
	xref	rt_ems_segments
	endif
	ifmacrod RT_EMS_GUARDS
	xref	rt_ems_es_c
	ifmacrond RT_EMS_MERGED_ALIASES
	xref	rt_ems_restore_c
	endif
	xref	rt_ems_ds_c
	xref	rt_ems_ds_left
	xref	rt_ems_fast
	xref	rt_ems_cache_es
	xref	rt_ems_cache_ds
	endif
	xref	rt_vram_top
	xref	rt_vram_flight_top,rt_vram_flight_bottom
	xref	rt_vram_bottom
	ifmacrod RT_VRAM_WINDOW
	xref	rt_vram_ds_on
	xref	rt_vram_ds_falls
	endif
	xref	rt_vdrv_depth
	xref	rt_vram_stray
	xref	rt_video_publish
	xref	rt_opl
	xref	rt_opl_index
	xref	rt_opl_keyon
	xref	rt_opl_keyon_at,rt_irq0_runs
	ifmacrod RT_OPL_CAPTURE
	xref	rt_sfx_capturing
	xref	rt_sfx_write
	endif
	PORT_HLE_XREF
	xref	rt_pointer_ds
	xref	rt_pointer_tracked
	xref	rt_irq0_enter
	ifmacrod IRQ7_ENTRY
	xref	rt_irq7_enter
	endif
	ifmacrod RT_IRQ1_GUEST
	xref	rt_irq1_enter
	endif
	xref	rt_irq0_leave
	xref	rt_irq_saved
	xref	rt_irq0_running
	xref	rt_irq_mask
	xref	rt_opl_pair
	xref	rt_irq_interrupting

	ifmacrod RT_REPLAY
	xref rt_replay_enter,rt_replay_return,replay_idle
	endif

	section	.text,code

; guest registers -> rt_r (SP and BP as offsets)
save_regs:
	move.l	a0,-(a7)
	lea	rt_r,a0
	movem.w	d0-d5/a4-a5,(a0)
	eori.w	#$7fff,8(a0)
	eori.w	#$7fff,10(a0)
	movea.l	(a7)+,a0
	rts

; rt_r and the state-block segments -> guest registers (upper words
; undefined: sign-extended) and segment bases. A segment whose window
; reaches a self-modified region (below smc_seg_limit; RT_SMC_WINDOW: and from
; smc_seg_lo) drops the cell caches.
load_regs:
	lea	rt_r,a0
	movem.w	(a0),d0-d5/a4-a5
	eori.w	#$7fff,d4
	eori.w	#$7fff,d5
	moveq	#0,d7
	move.w	G_ES(a6),d7
	bsr.s	seg_check
	lsl.l	#4,d7
	lea	-$7fff(a6),a1
	suba.l	d7,a1
	moveq	#0,d7
	move.w	G_SS(a6),d7
	bsr.s	seg_check
	lsl.l	#4,d7
	lea	-$7fff(a6),a2
	suba.l	d7,a2
	moveq	#0,d7
	move.w	G_DS(a6),d7
	bsr.s	seg_check
	lsl.l	#4,d7
	lea	-$7fff(a6),a3
	suba.l	d7,a3
	rts
seg_check:
	cmp.w	smc_seg_limit,d7
	bcc.s	.ok
	ifmacrod RT_SMC_WINDOW
	cmp.w	smc_seg_lo,d7
	bcs.s	.ok
	endif
	jsr	smc_expose
.ok:	rts

; Software interrupt: d6 = CS << 16 | vector, d7 = next IP. A machine service
; runs in C; a vector the guest owns runs its handler on the frame C pushed.
rt_int:
	ifmacrod RT_REPLAY
	jsr rt_replay_enter
	endif
	ifmacrod RT_INT67_FAST
	cmpi.b	#$67,d6
	bne.s	.full
	PORT_INT67_VECTOR		; cmpi.l: IVT 67h (-$19f(a6)) the reference's driver
	bne.s	.full
	ifmacrod RT_BENCH
	tst.b	rt_bench
	beq.s	int67
	else
	bra.s	int67
	endif
.full:
	endif
	addq.b	#1,rt_irq_mask		; services hold the platform's tick (machine.c)
	bsr	save_regs
	move.l	d7,-(a7)
	move.l	d6,-(a7)
	jsr	rt_int_c
	addq.l	#8,a7
deliver_or_return:
	subq.b	#1,rt_irq_mask
	ifmacrod RT_INT67_FAST
deliver_or_return_all:
	endif
	move.l	d0,-(a7)
	bsr	load_regs
	move.l	(a7)+,d7
	ifmacrod RT_FAR_RETURN_REDIRECT
	bne.s	deliver_int
	else
	bne.s	deliver_guest
	endif
rt_exit:	; back to generated code (a host harness: service returns)
	ifmacrod RT_REPLAY
	jsr rt_replay_return
	endif
	rts
	ifmacrod RT_INT67_FAST
; INT 67h with the vector the reference's driver (machine.c rt_int67_c): the
; service changes AX, BX and DX only, unless keyboard interrupts ran at it
int67:
	addq.b	#1,rt_irq_mask
	bsr	save_regs
	move.l	a1,-(a7)		; ES's base (C may change d0-d1/a0-a1)
	move.l	d7,-(a7)
	move.l	d6,-(a7)
	jsr	rt_int67_c
	addq.l	#8,a7
	movea.l	(a7)+,a1
	subq.b	#1,rt_irq_mask
	tst.l	d0
	bne.s	.all
	lea	rt_r,a0
	movem.w	(a0),d0-d3		; AX CX DX BX (save_regs' order)
	moveq	#0,d7
	bra	rt_exit
.all:	moveq	#0,d0
	bra	deliver_or_return_all
	endif
	ifmacrod RT_FAR_RETURN_REDIRECT
deliver_int:	; a software interrupt's guest handler: its IRET may return elsewhere
	move.l	d7,-(a7)		; (an overlay manager's INT re-runs the stub entry,
	moveq	#0,d6			; or enters the overlay at a redirected return):
	move.w	rt_deliver_cs,d6	; then re-dispatched there
	moveq	#0,d7
	move.w	rt_deliver_ip,d7
	movea.l	rt_deliver_code,a0
	jsr	(a0)
	cmp.l	(a7)+,d7
	beq	rt_exit_guest
	addq.l	#4,a7			; the generated caller's return: the INT is done
	ifmacrod RT_REPLAY
	jsr rt_replay_return
	endif
	bra	rt_ret_far_mismatch
	endif
deliver_guest:	; d7 = CS << 16 | IP of the pushed frame; the handler's IRET pops it
	move.l	d7,-(a7)
	moveq	#0,d6
	move.w	rt_deliver_cs,d6
	moveq	#0,d7
	move.w	rt_deliver_ip,d7
	movea.l	rt_deliver_code,a0	; rt_lookup's far entry (deliver)
	jsr	(a0)
	cmp.l	(a7),d7
	ifmacrod RT_FAR_RETURN_REDIRECT
	bne	rt_ret_far_stop		; a hardware interrupt comes back where it struck
	else
	bne	rt_ret_far_mismatch	; the handler comes back where it struck
	endif
	addq.l	#4,a7
rt_exit_guest:
	ifmacrod RT_REPLAY
	jsr rt_replay_return
	endif
	rts

; Poll point with G_IRQ set: d6 = CS << 16 (| 1 at a loop head), d7 = its IP.
; Posted interrupts run in order: IRQ0's guest handler through rt_irq_async,
; another guest handler on the frame C pushed, then the next; BIOS handlers
; in C.
; rt_irq_c changes no guest register but SP (the frame it pushes) and no
; segment, so only C's d0/d1/a1 are kept around it and SP reloaded (rt_r
; stays current for a stop's register dump).
rt_irq:
	addq.b	#1,rt_irq_mask
	bsr	save_regs
	movem.l	d0-d1/a1,-(a7)
	move.l	d7,-(a7)
	move.l	d6,-(a7)
	jsr	rt_irq_c
	addq.l	#8,a7
	movea.l	d0,a0
	movem.l	(a7)+,d0-d1/a1
	cmpa.w	#0,a0
	beq.s	irq_done
	movem.l	d6-d7,-(a7)
	cmpa.w	#1,a0
	bne.s	.guest
	bsr	rt_irq_async
	bra.s	rt_irq_back
.guest:	subq.b	#1,rt_irq_mask
	move.w	rt_r+8,d4		; SP below the frame, mirrored
	eori.w	#$7fff,d4
	move.l	a0,d7
	bsr	deliver_guest		; the guest handler, IRET checked
rt_irq_back:				; back at the poll point (host run: next interrupt)
	movem.l	(a7)+,d6-d7
	tst.b	G_IRQ(a6)
	bne.s	rt_irq			; more posted at this poll point
	rts
irq_done:
	subq.b	#1,rt_irq_mask
	ifmacrod RT_KEY_INT15
rt_irq_done:				; BIOS handlers only (host run: a service in the
	endif				; keyboard intercept starts a new interval)
	rts

; IRQ0: the guest handler of IVT 08h on the private
; guest stack IRQ_SS:IRQ_SP (runtime.h RT_IRQ_SS/RT_IRQ_SP) below a frame whose
; CS:IP is the sentinel its IRET (or the BIOS chain's) must pop; the 68k
; registers, the state block and rt_r are saved around it and restored, so
; the interrupted stack is not touched. Sync mode: from rt_irq at a poll point
; (guest registers live, flags in the state block).
	PORT_IRQ_STACK
rt_irq_async:
	st	rt_irq0_running		; before anything is saved (the platform's tick)
	subq.b	#1,rt_irq_mask		; rt_irq's
	movem.l	d0-d7/a0-a5,-(a7)
	bsr	save_regs
	lea	rt_irq_saved,a0		; state block, then rt_r
	move.l	1(a6),(a0)+
	move.l	5(a6),(a0)+
	move.l	9(a6),(a0)+
	move.l	13(a6),(a0)+
	lea	rt_r,a1
	move.l	(a1)+,(a0)+
	move.l	(a1)+,(a0)+
	move.l	(a1)+,(a0)+
	move.l	(a1)+,(a0)+
	move.w	#IRQ_SS,G_SS(a6)	; the private stack
	move.w	#IRQ_SP,rt_r+8
	jsr	rt_irq0_enter		; frame, IF = TF = 0, the handler at rt_deliver_*
	bsr	load_regs
	move.l	#IRQ_SS<<16|IRQ_SP,d7	; the sentinel
	bsr	deliver_guest		; the guest handler, IRET checked
rt_irq_async_back:			; (host run: the handler returned)
irq_restore:
	lea	rt_irq_saved,a0
	move.l	(a0)+,1(a6)
	move.l	(a0)+,5(a6)
	move.l	(a0)+,9(a6)
	move.l	(a0)+,13(a6)
	lea	rt_r,a1
	move.l	(a0)+,(a1)+
	move.l	(a0)+,(a1)+
	move.l	(a0)+,(a1)+
	move.l	(a0)+,(a1)+
	jsr	rt_irq0_leave		; G_IRQ re-armed from what is posted
	movem.l	(a7)+,d0-d7/a0-a5
	rts

; Asynchronous IRQ0: the platform tick's interrupt runs the handler at once
; when rt_irq0_ready allows it, over whatever ran (generated code, a native
; row, the field task): no guest registers are live in 68k registers to save
; into rt_r, which is kept as it is; the handler reads interrupted registers
; only to save them (the translator's footprint proof). The SS base is the
; private stack's; the handler loads DS and ES before it uses them. C calling
; convention. rt_irq7_interrupt: the same for INT 0Fh, the DSP block's IRQ 7
; (RT_DEV_DSP: machine.c rt_irq7_ready, rt_irq7_enter), and rt_irq1_interrupt
; for INT 09h, the program's own keyboard handler (RT_IRQ1_GUEST:
; rt_irq1_ready, rt_irq1_enter); a3 holds the entry until it is called.
	ifmacrod RT_IRQ1_GUEST
rt_irq1_interrupt:
	movem.l	d2-d7/a2-a6,-(a7)
	lea	rt_irq1_enter,a3
	bra.s	irq_interrupt
	endif
	ifmacrod IRQ7_ENTRY
rt_irq7_interrupt:
	movem.l	d2-d7/a2-a6,-(a7)
	lea	rt_irq7_enter,a3
	bra.s	irq_interrupt
	endif
rt_irq_interrupt:
	movem.l	d2-d7/a2-a6,-(a7)
	ifmacrod IRQ_ENTRIES
	lea	rt_irq0_enter,a3
irq_interrupt:
	endif
	movea.l	rt_guest,a6
	st	rt_irq0_running
	st	rt_irq_interrupting
	pea	irq_interrupt_back(pc)	; irq_restore returns here
	movem.l	d0-d7/a0-a5,-(a7)	; the frame irq_restore pops
	move.l	a7,irq_interrupt_sp
	lea	rt_irq_saved,a0
	move.l	1(a6),(a0)+
	move.l	5(a6),(a0)+
	move.l	9(a6),(a0)+
	move.l	13(a6),(a0)+
	lea	rt_r,a1
	move.l	(a1)+,(a0)+
	move.l	(a1)+,(a0)+
	move.l	(a1)+,(a0)+
	move.l	(a1)+,(a0)+
	move.w	#IRQ_SS,G_SS(a6)
	move.w	#IRQ_SP,rt_r+8
	ifmacrod IRQ_ENTRIES
	jsr	(a3)			; rt_irq0_enter, rt_irq7_enter or rt_irq1_enter
	else
	jsr	rt_irq0_enter
	endif
	lea	rt_r,a0
	movem.w	(a0),d0-d5/a4-a5
	eori.w	#$7fff,d4
	eori.w	#$7fff,d5
	lea	-$7fff-IRQ_SS*16(a6),a2
	move.l	#IRQ_SS<<16|IRQ_SP,d7
	bsr	deliver_guest
rt_irq_interrupt_back:			; (host run: the handler returned)
	bra	irq_restore
irq_interrupt_back:
	sf	rt_irq_interrupting
	movem.l	(a7)+,d2-d7/a2-a6
	rts

; A stop inside the interrupt's handler run (machine.c rt_stop): back to
; rt_irq_interrupt's frame, the interrupted state restored; the stop is raised
; again at the next poll.
rt_irq_abort:
	movea.l	irq_interrupt_sp,a7
	movea.l	rt_guest,a6
	bra	irq_restore

; The BIOS INT 08h handler, reached by a guest handler chaining to the vector
; it replaced (jmp far): the tick, then IRET; d7.l = popped CS:IP for the
; return check of the code that delivered the interrupt.
rt_bios_int08:
	bsr	save_regs
	jsr	rt_bios_int08_c
	move.l	d0,-(a7)
	bsr	load_regs
	move.l	(a7)+,d7
	rts

	ifmacrod RT_KEY_INT15
; The BIOS INT 15h, reached by a guest INT 15h intercept chaining to the
; vector it replaced (jmp far): AH=4Fh, then IRET; d7.l = popped CS:IP.
rt_bios_int15:
	bsr	save_regs
	jsr	rt_bios_int15_c
	move.l	d0,-(a7)
	bsr	load_regs
	move.l	(a7)+,d7
	rts

; The BIOS INT 09h's INT 15h to a guest keyboard intercept (input.c
; bios_int09), C calling convention, from C with rt_r current (rt_irq_c at a
; poll point; rt_int_c at a production service entry). The state block and
; rt_r are saved on the 68k stack; rt_key_hook_enter pushes the reference's
; frames on the interrupted stack and selects the handler; its IRET is
; checked against the INT 15h frame; rt_key_hook_leave takes AL and CF; the
; restore is the stub's pop ax and IRET.
rt_key_hook:
	movem.l	d2-d7/a2-a6,-(a7)
	movea.l	rt_guest,a6
	lea	-32(a7),a7
	movea.l	a7,a0
	move.l	1(a6),(a0)+
	move.l	5(a6),(a0)+
	move.l	9(a6),(a0)+
	move.l	13(a6),(a0)+
	lea	rt_r,a1
	move.l	(a1)+,(a0)+
	move.l	(a1)+,(a0)+
	move.l	(a1)+,(a0)+
	move.l	(a1)+,(a0)+
	jsr	rt_key_hook_enter	; d0 = the INT 15h frame's CS:IP
	move.l	d0,-(a7)
	bsr	load_regs
	move.l	(a7)+,d7
	bsr	deliver_guest		; the guest handler, IRET checked
rt_key_hook_back:			; (host run: the handler returned)
	bsr	save_regs
	jsr	rt_key_hook_leave
	movea.l	a7,a0
	move.l	(a0)+,1(a6)
	move.l	(a0)+,5(a6)
	move.l	(a0)+,9(a6)
	move.l	(a0)+,13(a6)
	lea	rt_r,a1
	move.l	(a0)+,(a1)+
	move.l	(a0)+,(a1)+
	move.l	(a0)+,(a1)+
	move.l	(a0)+,(a1)+
	lea	32(a7),a7
	movem.l	(a7)+,d2-d7/a2-a6
	rts
	endif

	ifmacrod RT_KEY_IDLE
; DOS's console wait in sync builds (input.c rt_key_wait), C calling
; convention, from a service with rt_r current: the interrupts the reference
; took in DOSBox-X's INT 28h idle stub (its HLT with IF set), delivered by
; rt_irq as at a poll point with the stub's CS:IP (rt_idle_cs, rt_idle_ip).
; A host harness posts them at rt_idle_poll, a replay image in replay_idle;
; d0 = 1 if one was posted.
rt_idle:
	movem.l	d2-d7/a2-a6,-(a7)
	ifmacrod RT_REPLAY
	pea	1.w			; a pass: posts the reference's next idle interrupt
	jsr	replay_idle		; (the port's replay)
	addq.l	#4,a7
	endif
	movea.l	rt_guest,a6
	bsr	load_regs
	moveq	#0,d7
	move.w	rt_idle_ip,d7
	moveq	#0,d6
	move.w	rt_idle_cs,d6
	swap	d6
rt_idle_poll:				; (host run: the reference's next idle interrupt)
	tst.b	G_IRQ(a6)
	sne	rt_idle_posted
	beq.s	.none
.deliver:
	jsr	rt_irq
	ifmacrod RT_REPLAY
	movem.l	d0-d1/a0-a1,-(a7)	; the rest of the reference's group in this pass:
	clr.l	-(a7)			; the guest registers stay live (load_regs would
	jsr	replay_idle		; re-run seg_check), C's scratch kept
	addq.l	#4,a7
	move.l	d0,d6
	movem.l	(a7)+,d0-d1/a0-a1
	tst.l	d6
	beq.s	.none
	moveq	#0,d7
	move.w	rt_idle_ip,d7
	moveq	#0,d6
	move.w	rt_idle_cs,d6
	swap	d6
	bra.s	.deliver
	endif
.none:	bsr	save_regs
	moveq	#1,d0
	and.b	rt_idle_posted,d0
	movem.l	(a7)+,d2-d7/a2-a6
	rts
	endif

; Divide error: d6 = CS << 16 | 0, d7 = IP of the faulting instruction; the
; generated code re-executes it after the guest INT 00h handler returns.
rt_fault:
	addq.b	#1,rt_irq_mask
	bsr	save_regs
	move.l	d7,-(a7)
	move.l	d6,-(a7)
	jsr	rt_fault_c
	addq.l	#8,a7
	bra	deliver_or_return

; The port's high-level entries placed before the other entries (port_entry.i).
	ifmacrod PORT_HLE_EARLY_CODE
	PORT_HLE_EARLY_CODE
	endif

rt_halt:
	bsr	save_regs
	move.l	d7,-(a7)
	jsr	rt_halt_c

; The port's high-level entries (port_entry.i).
	PORT_HLE_CODE

; A guest far call from C: the translated far entry rt_deliver_code
; (rt_deliver_cs:ip) with the guest registers of rt_r and the state block;
; its far return (RETF or IRET) must pop the sentinel CS:IP, the argument.
; The guest registers back in rt_r. C calling convention.
rt_guest_call:
	movem.l	d2-d7/a2-a6,-(a7)
	movea.l	rt_guest,a6
	bsr	load_regs
	move.l	48(a7),d7		; the sentinel (load_regs clobbers d7)
	bsr	deliver_guest
	bsr	save_regs
	movem.l	(a7)+,d2-d7/a2-a6
	rts

; HLE pointer_tracked (RT_POINTER_SPRITE): the pointer tracker's exit, DS = the
; guest's data segment; the lead's motion applied (pointer.c). Observe only: EQ.
; Registers preserved.
	ifmacrod RT_POINTER_SPRITE
rt_hle_pointer_tracked:
	move.w	G_DS(a6),rt_pointer_ds
	movem.l	d0-d1/a0-a1,-(a7)
	jsr	rt_pointer_tracked
	movem.l	(a7)+,d0-d1/a0-a1
	cmp.w	d7,d7
	rts
	endif

; The port's high-level entries that run C around the guest state (port_entry.i).
	ifmacrod PORT_HLE_CALL_CODE
	PORT_HLE_CALL_CODE
	endif

; TF set by POPF/IRET: d7 = IP of the instruction.
rt_trap:
	bsr	save_regs
	move.l	d7,-(a7)
	jsr	rt_trap_c

; Ports: d7 port, d6 value (out) / result (in).
rt_in8:
	movem.l	d0-d1/a1,-(a7)
	pea	8.w
	bra.s	port_in
rt_in16:
	movem.l	d0-d1/a1,-(a7)
	pea	16.w
port_in:
	addq.b	#1,rt_irq_mask
	move.l	d7,-(a7)
	jsr	rt_port_in
	addq.l	#8,a7
	subq.b	#1,rt_irq_mask
	move.l	d0,d6
	movem.l	(a7)+,d0-d1/a1
	rts

; rt_out8's key-on edge of channel d7 - B0h: counted, and the guest IRQ0 tick it came in.
opl_keyon:
	lea	rt_opl_keyon-$b0,a0
	addq.b	#1,(a0,d7.w)
	lea	rt_opl_keyon_at-$b0*4,a0
	move.l	rt_irq0_runs,(a0,d7.w*4)
	rts

; rt_out8's BDh write d6 (a0 rt_opl, d7 $bd), stored. In rhythm mode (bit 5) each drum bit 0-4
; rising counts in rt_opl_keyon[10 + bit], and any in rt_opl_keyon[9] with its tick.
opl_rhythm:
	movem.l	d0-d1,-(a7)
	move.b	(a0,d7.w),d0
	move.b	d6,(a0,d7.w)
	btst	#5,d6
	beq.s	.done
	btst	#5,d0
	bne.s	.was
	moveq	#0,d0
.was:	not.b	d0
	and.b	d6,d0
	and.b	#$1f,d0
	beq.s	.done
	lea	rt_opl_keyon,a0
	addq.b	#1,9(a0)
	move.l	rt_irq0_runs,rt_opl_keyon_at+9*4
	moveq	#10,d7
.bit:	lsr.b	#1,d0
	bcc.s	.next
	addq.b	#1,(a0,d7.w)
.next:	addq.w	#1,d7
	tst.b	d0
	bne.s	.bit
.done:	movem.l	(a7)+,d0-d1
	rts

; OPL byte writes at the Sound Blaster's 228h/229h, or the AdLib's 388h/389h with
; RT_OPL_ADLIB (and per channel the key-on edges, B0-B8 bit 5 rising; the timer
; control register 4 in ports.c with RT_DEV_OPL_TIMERS) and the PIC's non-specific
; EOI here (ports.c); d7 and a0 clobbered.
rt_out8:
	ifmacrod RT_OPL_ADLIB
	cmp.w	#$389,d7
	beq.s	.opl_data
	cmp.w	#$388,d7
	beq.s	.opl_index
	else
	cmp.w	#$229,d7
	beq.s	.opl_data
	cmp.w	#$228,d7
	beq.s	.opl_index
	endif
	cmp.w	#$20,d7
	bne.s	.port
	cmp.b	#$20,d6
	bne.s	.port
	rts
.opl_index:
	move.b	d6,rt_opl_index
	tst.b	rt_irq0_running
	bne.s	.opl_handler
	st	rt_opl_pair		; the main thread's pair holds the platform's tick
.opl_handler:
	rts
.opl_data:
	ifmacrod RT_DEV_OPL_TIMERS
	cmp.b	#4,rt_opl_index
	beq.s	.port			; the timers' control (ports.c opl_timers)
	endif
	ifmacrod RT_OPL_CAPTURE
	tst.b	rt_sfx_capturing
	ifmacrod RT_SHORT_BRANCHES
	bne.s	opl_capture
	else
	bne	opl_capture
	endif
	endif
	tst.b	rt_irq0_running
	bne.s	.opl_pair_done
	sf	rt_opl_pair
.opl_pair_done:
	lea	rt_opl,a0
	moveq	#0,d7
	move.b	rt_opl_index,d7
	cmp.b	#$bd,d7
	beq	opl_rhythm
	cmp.b	#$b0,d7
	blo.s	.opl_store
	cmp.b	#$b8,d7
	bhi.s	.opl_store
	btst	#5,d6
	beq.s	.opl_store
	btst	#5,(a0,d7.w)
	bne.s	.opl_store
	move.b	d6,(a0,d7.w)
	bra	opl_keyon
.opl_store:
	move.b	d6,(a0,d7.w)
	rts
.port:	movem.l	d0-d1/a1,-(a7)
	pea	8.w
	bra.s	port_out
	ifmacrod RT_OPL_CAPTURE
; A port's effect capture runs (RT_OPL_CAPTURE): the data write goes to rt_sfx_write.
opl_capture:
	movem.l	d0-d1/a0-a1,-(a7)
	moveq	#0,d0
	move.b	d6,d0
	move.l	d0,-(a7)
	move.b	rt_opl_index,d0
	move.l	d0,-(a7)
	jsr	rt_sfx_write
	addq.l	#8,a7
	movem.l	(a7)+,d0-d1/a0-a1
	rts
	endif
rt_out16:
	movem.l	d0-d1/a1,-(a7)
	pea	16.w
port_out:
	addq.b	#1,rt_irq_mask
	move.l	d6,-(a7)
	move.l	d7,-(a7)
	jsr	rt_port_out
	lea	12(a7),a7
	subq.b	#1,rt_irq_mask
	movem.l	(a7)+,d0-d1/a1
	rts

	ifmacrod RT_EMS_GUARDS
; EMS model with guards (RT_EMS_GUARDS, ems.c, the translator's guards): before an ES
; access, and a DS access in the code the port lists, with d7.w the offset and d6.l the bytes
; (0: the whole window), the segment's base register (a1, a3) = its plain base
; plus the displacement (the access runs on the store page, or on the frame with
; its pages copied in); after a DS or SS load, the frame pages its window meets
; are copied in. Every other register kept; the callers keep d6, d7 and the CCR.
; An access within one frame page, or two whose displacements are equal,
; decides here from rt_ems_fast (ems.c refresh): the store displacement, 0 (live
; or unmapped: the frame), or 1 (the C path, which copies it in). With
; RT_EMS_MERGED_ALIASES an access within any frame pages of one displacement
; decides here, and the cache takes the run of frame pages around it that share
; that displacement. Whole windows, wraps, accesses that meet the frame from
; below or span pages that differ take the C path; an access above the frame
; runs plain.
; The guard's scratch registers (RT_EMS_MERGED_ALIASES: d2 holds the run's displacement).
	ifmacrod RT_EMS_MERGED_ALIASES
EMS_GUARD_SAVE	macro
	movem.l	d0-d2/a0,-(a7)
	endm
EMS_GUARD_LOAD	macro
	movem.l	(a7)+,d0-d2/a0
	endm
	else
EMS_GUARD_SAVE	macro
	movem.l	d0-d1/a0,-(a7)
	endm
EMS_GUARD_LOAD	macro
	movem.l	(a7)+,d0-d1/a0
	endm
	endif
EMS_GUARD	macro			; \1 segment slot, \2 base register, \3 C path, \4 cache, \5 miss entry
	; The cache (ems.c rt_ems_cache_es/ds): the same segment, an
	; access within the offsets of the frame page (RT_EMS_MERGED_ALIASES: the run of
	; frame pages) the last displaced access lay in: its base. d6 and d7 are the caller's to restore (the translator's guard). Generated
	; code checks the cache inline for an access that is no string's and enters at \5
	; on a miss.
	movea.w	\1(a6),\2		; a segment of D001h or above: never the empty 0
	cmpa.w	\4,\2
	bne.s	.miss\@
	tst.l	d6			; the whole window: never cached
	beq.s	.miss\@
	and.l	#$ffff,d7
	cmp.w	\4+2,d7
	bcs.s	.miss\@
	add.l	d7,d6			; the access's end
	cmp.l	\4+4,d6
	bhi.s	.miss2\@
	movea.l	\4+8,\2
	rts
.miss2\@:
	sub.l	d7,d6
.miss\@:
\5:
	tst.l	d6			; the whole window
	beq	.slow\@
	EMS_GUARD_SAVE
	moveq	#0,d1
	move.w	d7,d1
	move.l	d1,d0
	add.l	d6,d0
	cmp.l	#$10000,d0		; the access wraps at FFFFh
	bhi	.slow2\@
	moveq	#0,d0
	move.w	\1(a6),d0
	lsl.l	#4,d0
	add.l	d1,d0
	sub.l	#$e0000,d0		; its first byte, frame-relative
	bcs	.slow2\@
	cmp.l	#$10000,d0
	bcc	.plain\@		; above the frame
	move.l	d0,d1
	add.l	d6,d1
	subq.l	#1,d1			; its last byte
	lsr.l	#8,d0			; page numbers (14 bits); d6 stays the
	lsr.l	#6,d0			; byte count for the C path
	lsr.l	#8,d1
	lsr.l	#6,d1
	cmp.l	#4,d1
	bcc	.slow2\@		; past the frame's end
	ifmacrod RT_EMS_MERGED_ALIASES
	lsl.w	#2,d0
	lsl.w	#2,d1
	addq.b	#1,rt_irq_mask		; no refresh between the table and the cache
	lea	rt_ems_fast,a0
	move.l	(a0,d1.w),d2		; the displacement
	btst	#0,d2
	bne	.unmask\@
.same\@:				; every page of the access: one displacement
	cmp.w	d0,d1			; (ems.c store), else the C path
	beq.s	.down\@
	subq.w	#4,d1
	cmp.l	(a0,d1.w),d2
	beq.s	.same\@
	bra	.unmask\@
	; fill the cache: the offsets within the segment of the run of frame pages
	; around the access's that share its displacement (d0 = 4 first, d1 = 4 last)
.down\@:
	tst.w	d0
	beq.s	.up\@
	cmp.l	-4(a0,d0.w),d2
	bne.s	.up\@
	subq.w	#4,d0
	bra.s	.down\@
.up\@:
	cmp.w	#12,d1
	beq.s	.fill\@
	cmp.l	4(a0,d1.w),d2
	bne.s	.fill\@
	addq.w	#4,d1
	bra.s	.up\@
.fill\@:
	moveq	#0,d6
	move.w	\1(a6),d6
	lsl.l	#4,d6
	sub.l	#$e0000,d6		; the segment, frame-relative
	lsl.l	#8,d0
	lsl.l	#4,d0			; 4000h * first
	sub.l	d6,d0			; its offset in the segment (negative: below it)
	lsl.l	#8,d1
	lsl.l	#4,d1
	add.l	#$4000,d1
	sub.l	d6,d1			; the run's end
	cmp.l	#$10000,d1
	bls.s	.end\@
	move.l	#$10000,d1
.end\@:
	move.l	d1,\4+4
	tst.l	d0
	bpl.s	.low\@
	moveq	#0,d0
.low\@:
	move.w	d0,\4+2
	move.l	d2,d6			; the displacement
	else
	sub.l	d0,d1
	beq	.one\@
	subq.l	#1,d1
	bne	.slow2\@		; three pages or more: the C path
	lsl.w	#2,d0			; two pages: one displacement (ems.c store)
	lea	rt_ems_fast,a0
	move.l	4(a0,d0.w),d1
	move.l	(a0,d0.w),d0
	cmp.l	d0,d1
	bne	.slow2\@
	bra	.test\@
.one\@:
	lsl.w	#2,d0
	addq.b	#1,rt_irq_mask		; no refresh between the table and the cache
	lea	rt_ems_fast,a0
	move.l	(a0,d0.w),d1
	btst	#0,d1
	bne	.unmask\@
	; fill the cache: the offsets of frame page k (d0 = 4k) within the segment
	lsl.l	#8,d0
	lsl.l	#4,d0			; 4000h * k
	add.l	#$e0000,d0		; the page's first byte
	moveq	#0,d6
	move.w	\1(a6),d6
	lsl.l	#4,d6
	sub.l	d6,d0			; its offset in the segment (negative: below it)
	move.l	d0,d6
	add.l	#$4000,d6		; the page's end
	cmp.l	#$10000,d6
	bls.s	.end\@
	move.l	#$10000,d6
.end\@:
	move.l	d6,\4+4
	tst.l	d0
	bpl.s	.low\@
	moveq	#0,d0
.low\@:
	move.w	d0,\4+2
	move.l	d1,d6			; the displacement
	endif
	EMS_GUARD_LOAD
	moveq	#0,d7
	move.w	\1(a6),d7
	lsl.l	#4,d7
	lea	-$7fff(a6),\2
	suba.l	d7,\2
	adda.l	d6,\2
	move.l	\2,\4+8
	move.w	\1(a6),\4		; valid from here
	subq.b	#1,rt_irq_mask
	rts
.unmask\@:
	subq.b	#1,rt_irq_mask
	bra	.slow2\@
	ifmacrond RT_EMS_MERGED_ALIASES
.test\@:
	btst	#0,d0
	bne	.slow2\@
	move.l	d0,d6			; the displacement
	EMS_GUARD_LOAD
	bra	.base\@
	endif
.plain\@:
	EMS_GUARD_LOAD
	moveq	#0,d6
	bra	.base\@
.slow2\@:
	EMS_GUARD_LOAD
.slow\@:
	movem.l	d0-d1/a0-a1,-(a7)
	addq.b	#1,rt_irq_mask		; an interrupt's maps wait
	move.l	d6,-(a7)
	move.l	d7,-(a7)
	jsr	\3
	addq.l	#8,a7
	subq.b	#1,rt_irq_mask
	move.l	d0,d6
	movem.l	(a7)+,d0-d1/a0-a1
.base\@:
	moveq	#0,d7
	move.w	\1(a6),d7
	lsl.l	#4,d7
	lea	-$7fff(a6),\2
	suba.l	d7,\2
	adda.l	d6,\2
	rts
	endm
rt_ems_es:
	EMS_GUARD	G_ES,a1,rt_ems_es_c,rt_ems_cache_es,rt_ems_es_miss
rt_ems_ds:
	EMS_GUARD	G_DS,a3,rt_ems_ds_c,rt_ems_cache_ds,rt_ems_ds_miss
; Listed code left with DS at D001h or above (the translator's exit): its frame
; pages copied in, a3 the plain DS base. Every other register kept.
rt_ems_ds_leave:
	movem.l	d0-d1/d7/a0-a1,-(a7)
	addq.b	#1,rt_irq_mask
	jsr	rt_ems_ds_left
	subq.b	#1,rt_irq_mask
	moveq	#0,d7
	move.w	G_DS(a6),d7
	lsl.l	#4,d7
	lea	-$7fff(a6),a3
	suba.l	d7,a3
	movem.l	(a7)+,d0-d1/d7/a0-a1
	rts
	endif
; EMS model (ems.c): after an ES, DS or SS load of D001h or above (RT_EMS_GUARDS: DS or
; SS), the frame pages its window meets are copied in. Every register kept; the callers
; keep the CCR.
	ifmacrod RT_EMS
	ifmacrond RT_EMS_MAP_COPY
rt_ems_seg:
	movem.l	d0-d1/a0-a1,-(a7)
	addq.b	#1,rt_irq_mask
	jsr	rt_ems_segments
	subq.b	#1,rt_irq_mask
	movem.l	(a7)+,d0-d1/a0-a1
	rts
	endif
	endif
	ifmacrod RT_EMS_GUARDS
	ifmacrond RT_EMS_MERGED_ALIASES
; A restore row's POP DS loaded D001h or above (the port's listed restores):
; ems.c rt_ems_restore_c. Every register kept, as rt_ems_seg.
rt_ems_restore:
	movem.l	d0-d1/a0-a1,-(a7)
	addq.b	#1,rt_irq_mask
	jsr	rt_ems_restore_c
	subq.b	#1,rt_irq_mask
	movem.l	(a7)+,d0-d1/a0-a1
	rts
	endif
	endif

; Indirect transfer outside the compiled compare chain: d6 CS, d7 IP. Jumps to
; the translated entry (a jsr caller's return address stays on a7).
rt_dispatch_near:
	movem.l	d0-d1/a1,-(a7)
	moveq	#0,d0
	bra.s	dispatch
rt_dispatch_far:	; stops at a row no far transfer may enter
	movem.l	d0-d1/a1,-(a7)
	moveq	#1,d0
dispatch:
	addq.b	#1,rt_irq_mask		; rt_lookup's cache
	move.l	d0,-(a7)
	move.l	d7,-(a7)
	move.l	d6,-(a7)
	jsr	rt_lookup
	lea	12(a7),a7
	subq.b	#1,rt_irq_mask
	movea.l	d0,a0
	movem.l	(a7)+,d0-d1/a1
	jmp	(a0)

; A far return (RETF, IRET; CS:IP packed in d7) to another site than its call's:
; an overlay manager may redirect the returns into an overlay it moves or evicts,
; so it continues there through the far rows (rt_dispatch_far stops at an address
; without one). The return already left the native frame.
	ifmacrod RT_FAR_RETURN_REDIRECT
rt_ret_far_mismatch:
	moveq	#0,d6
	swap	d7
	move.w	d7,d6
	clr.w	d7
	swap	d7
	bra	rt_dispatch_far
; Return site reached with another guest IP (d7) / CS (d6): stops.
rt_ret_far_stop:
	else
; A far return to another site than its call's (CS:IP packed in d7): stops.
rt_ret_far_mismatch:
	endif
	move.l	d7,d6
	swap	d6
rt_ret_mismatch:
	bsr	save_regs
	move.l	d6,-(a7)
	move.l	d7,-(a7)
	jsr	rt_ret_mismatch_c

; Transfer into code that is not translated: d7 IP, d6 CS (when known).
rt_stop_unknown:
	bsr	save_regs
	move.l	d6,-(a7)
	move.l	d7,-(a7)
	jsr	rt_stop_unknown_c

; The video memory device entries (vga.c with RT_VIDEO_PLANAR, ega.c with RT_DEV_EGA).
	ifmacrod VIDEO_DEVICE
; VGA memory operands at the video memory sites (the translator's VGA device
; lowering): a0 = the operand's first byte (linear address
; a6 - a0). A read puts the model's bytes (latches loaded) there before the
; instruction, a write passes the bytes it stored to the model; an operand
; outside A0000h-AFFFFh returns at once. Every register and the CCR kept.
rt_ega_read8:
	move.w	ccr,-(a7)
	move.l	d7,-(a7)
	moveq	#1,d7
	bra.s	ega_read
rt_ega_read16:
	move.w	ccr,-(a7)
	move.l	d7,-(a7)
	moveq	#2,d7
ega_read:
	movem.l	d0-d1/a0-a1,-(a7)
	move.l	a6,d0
	sub.l	a0,d0			; linear
	move.l	d0,d1
	sub.l	#$9ffff,d1		; a word at 9FFFFh reaches the window
	cmp.l	#$10001,d1
	bcc.s	ega_done
	move.l	d7,-(a7)
	move.l	d0,-(a7)
	jsr	rt_ega_read_c
	addq.l	#8,a7
	bra.s	ega_done
rt_ega_write8:
	move.w	ccr,-(a7)
	move.l	d7,-(a7)
	moveq	#1,d7
	bra.s	ega_write
rt_ega_write16:
	move.w	ccr,-(a7)
	move.l	d7,-(a7)
	moveq	#2,d7
ega_write:
	movem.l	d0-d1/a0-a1,-(a7)
	move.l	a6,d0
	sub.l	a0,d0
	move.l	d0,d1
	sub.l	#$9ffff,d1
	cmp.l	#$10001,d1
	bcc.s	ega_done
	move.l	d7,-(a7)
	move.l	d0,-(a7)
	jsr	rt_ega_write_c
	addq.l	#8,a7
ega_done:
	movem.l	(a7)+,d0-d1/a0-a1
	move.l	(a7)+,d7
	move.w	(a7)+,ccr
	rts

; A string instruction at a video memory site with a segment that may reach
; VGA memory: d7 = op | width << 8 | rep << 16 | source segment << 24, a0 = the
; instruction as lowered. vga.c runs it when an element reaches A0000h-
; AFFFFh (AX, CX, SI, DI updated; other registers and the CCR kept), else
; it continues at a0 with every register and the CCR as at entry.
; The common case first, here: one STOSB, or one MOVSB from DS with DS
; wholly outside the window, to ES = A000h while the write logic is a plain
; store to the map mask's planes (vga.c rt_vga_fast): the four plane bytes of
; offset DI as one long, as vga.c vga_write; DI (and SI) stepped by DF.
rt_ega_string:
	move.w	ccr,-(a7)
	ifmacrod RT_VIDEO_PLANAR
	tst.b	rt_vga_fast
	beq	.general
	cmp.w	#$a000,G_ES(a6)
	bne	.general
	move.l	d6,-(a7)
	cmp.l	#$101,d7		; STOSB
	beq.s	.stos
	cmp.l	#$100,d7		; MOVSB, DS source
	bne	.general_d6
	move.w	G_DS(a6),d6
	sub.w	#$9001,d6
	cmp.w	#$1fff,d6		; DS 9001h-AFFFh reaches the window
	bcs	.general_d6
	move.w	#$7fff,d6
	sub.w	a4,d6
	move.b	0(a3,d6.w),d6		; DS:SI
	bsr.s	.cell
	tst.b	G_DF(a6)
	bne.s	.movs_back
	addq.w	#1,a4
	addq.w	#1,a5
	bra.s	.fast_done
.movs_back:
	subq.w	#1,a4
	subq.w	#1,a5
	bra.s	.fast_done
.stos:
	move.b	d0,d6			; AL
	bsr.s	.cell
	tst.b	G_DF(a6)
	bne.s	.stos_back
	addq.w	#1,a5
	bra.s	.fast_done
.stos_back:
	subq.w	#1,a5
.fast_done:
	move.l	(a7)+,d6
	move.w	(a7)+,ccr
	rts
; d6.b to the selected planes of offset DI, its group marked; d7 clobbered.
.cell:
	andi.l	#$ff,d6
	move.l	d6,d7
	lsl.l	#8,d7
	or.l	d7,d6
	move.l	d6,d7
	swap	d7
	or.l	d7,d6			; the byte in all four planes
	move.l	a0,-(a7)
	movea.l	rt_vga_planes,a0
	moveq	#0,d7
	move.w	a5,d7
	lsl.l	#2,d7
	adda.l	d7,a0
	move.l	rt_vga_fast_planes,d7
	and.l	d7,d6
	not.l	d7
	and.l	(a0),d7
	or.l	d6,d7
	move.l	d7,(a0)
	move.b	#1,rt_vga_dirty
	move.w	a5,d7
	lsr.w	#3,d7
	lea	rt_vga_blocks,a0
	st	0(a0,d7.w)		; vga.c rt_vga_blocks: DI's group written
	movea.l	(a7)+,a0
	rts
.general_d6:
	move.l	(a7)+,d6
.general:
	endif
	movem.l	d0-d7/a0-a6,-(a7)
	bsr	save_regs
	move.l	d7,-(a7)
	jsr	rt_ega_string_c
	addq.l	#4,a7
	tst.l	d0
	movem.l	(a7)+,d0-d7/a0-a6	; the CCR stays tst's
	beq.s	.plain
	move.w	rt_r,d0			; AX, CX, SI, DI as the instruction left them
	move.w	rt_r+2,d1
	movea.w	rt_r+12,a4
	movea.w	rt_r+14,a5
	move.w	(a7)+,ccr
	rts
.plain:
	move.w	(a7)+,ccr
	addq.l	#4,a7			; the return address (no CCR change)
	jmp	(a0)
	endif

; Enter the guest at rt_entry_cs:rt_entry_ip with the registers in rt_r and
; the state block. Returns only if the guest's outermost frame returns.
rt_run_guest:
	movem.l	d2-d7/a2-a6,-(a7)
	movea.l	rt_guest,a6
	bsr	load_regs
	moveq	#0,d6
	move.w	rt_entry_cs,d6
	moveq	#0,d7
	move.w	rt_entry_ip,d7
	jsr	rt_dispatch_far
	movem.l	(a7)+,d2-d7/a2-a6
	rts

; A guest call's entry (the translator's guest-calls.csv, gc_NAME) from C
; (machine.c rt_call_guest): the guest registers loaded from rt_r and the
; state block, the entry run, the C registers kept. What the callee leaves in
; the guest registers is dropped; rt_call_guest restores rt_r and the state block.
rt_call_guest_regs:
	movem.l	d2-d7/a2-a6,-(a7)
	movea.l	48(a7),a0		; the entry (after 11 registers and the return)
	movea.l	rt_guest,a6
	move.l	a0,-(a7)
	bsr	load_regs
	movea.l	(a7)+,a0
	jsr	(a0)
	movem.l	(a7)+,d2-d7/a2-a6
	rts

; rt_vram_mark's part of a store: a segment's (RT_VRAM_WINDOW) or A000h's bytes.
	ifmacrod RT_VRAM_WINDOW
VRAM_PART	macro
	bsr.s	vram_seg
	endm
	else
VRAM_PART	macro
	bsr.s	vram_span
	endm
	endif

; Display. Before a graphics driver store to segment A000h (RT_VRAM_WINDOW: a
; store through any segment whose 64 KiB window meets the frame, a0 = the
; segment's signed byte distance from A0000h): bytes [d7.w, d7.w + d6.l) of the
; segment (the offset wraps at 64 KiB) widen the changed rows, clipped to the
; 320x200 frame. Per row (rt_vram_rows) the changed columns [lo, hi), hi = 0
; for none; a store spanning rows marks them whole. The rows this mark meets are also
; rt_vram_flight_top..rt_vram_flight_bottom: its store comes after it, so a present
; interrupting the two (video.c present_interrupting) marks them again. d6/d7/a0 clobbered.
rt_vram_mark:
	ifmacrod RT_VRAM_WINDOW
	movem.l	d0-d2,-(a7)
	move.l	a0,d2			; segment distance
	else
	tst.w	rt_vdrv_depth
	ifmacrod RT_VRAM_STRAY_AT
	bne.s	.inside
	move.l	(a7),-(a7)		; the generated store's return address,
	sub.l	#rt_vram_mark,(a7)	; as an offset any build's map names
	jsr	rt_vram_stray		; video memory outside a driver call
.inside:
	else
	beq.l	rt_vram_stray		; video memory outside a driver call
	endif
	movem.l	d0-d2,-(a7)
	endif
	move.w	#200,rt_vram_flight_top	; this store's rows (vram_span widens them)
	clr.w	rt_vram_flight_bottom
	and.l	#$ffff,d7
	move.l	d7,d0
	add.l	d6,d0			; end, exclusive
	cmp.l	#$10000,d0
	bls.s	.last
	sub.l	#$10000,d0		; wrapped: [d7, 64 KiB), then [0, d0)
	move.l	d0,-(a7)
	move.l	#$10000,d0
	VRAM_PART
	moveq	#0,d7
	move.l	(a7)+,d0
.last:	VRAM_PART
	movem.l	(a7)+,d0-d2
	rts

	ifmacrod RT_VRAM_WINDOW
; Segment bytes [d7, d0), d2 the segment's distance: frame bytes [d7 + d2,
; d0 + d2), the part from 0 on (vram_span clips the end); d2 kept.
vram_seg:
	move.l	d2,-(a7)
	add.l	d2,d7
	add.l	d2,d0
	ble.s	.none			; wholly below the frame
	tst.l	d7
	bpl.s	.from
	moveq	#0,d7
.from:	bsr.s	vram_span
.none:	move.l	(a7)+,d2
	rts
	endif

; [d7, d0) with d0 <= 64 KiB
vram_span:
	cmp.l	#64000,d0
	bls.s	.clip
	move.l	#64000,d0
.clip:	cmp.l	d0,d7
	bhs.w	.done
	subq.l	#1,d0			; last byte
	lea	vram_row(pc),a0		; offset / 320 = (offset >> 6) / 5
	move.w	d7,d1
	lsr.w	#6,d1
	moveq	#0,d2
	move.b	(a0,d1.w),d2		; first row
	move.w	d2,d1
	lsl.w	#6,d1
	sub.w	d1,d7
	lsl.w	#2,d1
	sub.w	d1,d7			; first column
	move.w	d0,d1
	lsr.w	#6,d1
	moveq	#0,d6
	move.b	(a0,d1.w),d6		; last row
	move.w	d6,d1
	lsl.w	#6,d1
	sub.w	d1,d0
	lsl.w	#2,d1
	sub.w	d1,d0			; last column
	cmp.w	rt_vram_flight_top,d2
	bhs.s	.ftop
	move.w	d2,rt_vram_flight_top
.ftop:	cmp.w	rt_vram_flight_bottom,d6
	blo.s	.fbottom
	move.w	d6,d1
	addq.w	#1,d1
	move.w	d1,rt_vram_flight_bottom
.fbottom:
	cmp.w	rt_vram_top,d2
	bhs.s	.top
	move.w	d2,rt_vram_top
.top:	cmp.w	rt_vram_bottom,d6
	blo.s	.bottom
	move.w	d6,d1
	addq.w	#1,d1
	move.w	d1,rt_vram_bottom
.bottom:
	lea	rt_vram_rows,a0
	lea	(a0,d2.l*4),a0		; row entry: lo.w, hi.w
	cmp.w	d2,d6
	bne.s	.rows
	addq.w	#1,d0			; column end
	tst.w	2(a0)
	beq.s	.new
	cmp.w	(a0),d7
	bhs.s	.lo
	move.w	d7,(a0)
.lo:	cmp.w	2(a0),d0
	bls.s	.done
	move.w	d0,2(a0)
.done:	rts
.new:	move.w	d7,(a0)+
	move.w	d0,(a0)
	rts
.rows:	sub.w	d2,d6			; rows - 1
.row:	move.l	#320,(a0)+		; lo 0, hi 320
	dbf	d6,.row
	rts

	ifmacrod RT_VRAM_WINDOW
; A store of d6 = 1 or 2 bytes (the translator's short marks), the inputs as
; rt_vram_mark's: the common case without saving a register or calling, a store
; within one row of the frame whose offset does not wrap; anything else goes on
; to rt_vram_mark with the same result. d6/d7/a0 clobbered.
rt_vram_mark_short:
	and.l	#$ffff,d7
	cmp.w	#$ffff,d7
	beq	rt_vram_mark		; a word at FFFFh wraps
	add.l	a0,d7			; the first byte, frame-relative
	cmp.l	#64000-2,d7
	bhi	.seg			; below the frame, or at its last bytes
	movea.l	d7,a0
	lsr.w	#6,d7
	move.b	(vram_row,pc,d7.w),d7
	and.w	#$ff,d7			; the row
	lsl.w	#6,d7			; d7's upper word is 0
	suba.l	d7,a0
	lsl.w	#2,d7
	suba.l	d7,a0			; the first column; d7 = row * 256
	add.w	a0,d6			; the column end
	cmp.w	#320,d6
	bhi	.rows			; a word across two rows
	lsr.w	#8,d7
	move.w	d7,rt_vram_flight_top	; this store's row (rt_vram_mark)
	cmp.w	rt_vram_top,d7
	bhs.s	.top
	move.w	d7,rt_vram_top
.top:	addq.w	#1,d7
	move.w	d7,rt_vram_flight_bottom
	cmp.w	rt_vram_bottom,d7
	bls.s	.bottom
	move.w	d7,rt_vram_bottom
.bottom:
	subq.w	#1,d7
	lsl.w	#2,d7			; the row entry: lo.w, hi.w
	tst.w	(rt_vram_rows+2,d7.w)
	beq.s	.new
	cmpa.w	(rt_vram_rows,d7.w),a0
	bhs.s	.lo
	move.w	a0,(rt_vram_rows,d7.w)
.lo:	cmp.w	(rt_vram_rows+2,d7.w),d6
	bls.s	.done
	move.w	d6,(rt_vram_rows+2,d7.w)
.done:	rts
.new:	move.w	a0,(rt_vram_rows,d7.w)
	move.w	d6,(rt_vram_rows+2,d7.w)
	rts
.seg:	sub.l	a0,d7			; the offset again
	bra	rt_vram_mark
.rows:	lsr.w	#8,d7			; frame byte = row * 320 + column
	mulu.w	#320,d7
	add.l	a0,d7
	sub.w	a0,d6			; the bytes
	and.l	#$ffff,d6
	suba.l	a0,a0			; frame-relative: distance 0
	bra	rt_vram_mark

	endif

vram_row:	; row of each 64-byte block of the frame: k / 5
	dc.b	0,0,0,0,0,1,1,1,1,1,2,2,2,2,2,3,3,3,3,3
	dc.b	4,4,4,4,4,5,5,5,5,5,6,6,6,6,6,7,7,7,7,7
	dc.b	8,8,8,8,8,9,9,9,9,9,10,10,10,10,10,11,11,11,11,11
	dc.b	12,12,12,12,12,13,13,13,13,13,14,14,14,14,14,15,15,15,15,15
	dc.b	16,16,16,16,16,17,17,17,17,17,18,18,18,18,18,19,19,19,19,19
	dc.b	20,20,20,20,20,21,21,21,21,21,22,22,22,22,22,23,23,23,23,23
	dc.b	24,24,24,24,24,25,25,25,25,25,26,26,26,26,26,27,27,27,27,27
	dc.b	28,28,28,28,28,29,29,29,29,29,30,30,30,30,30,31,31,31,31,31
	dc.b	32,32,32,32,32,33,33,33,33,33,34,34,34,34,34,35,35,35,35,35
	dc.b	36,36,36,36,36,37,37,37,37,37,38,38,38,38,38,39,39,39,39,39
	dc.b	40,40,40,40,40,41,41,41,41,41,42,42,42,42,42,43,43,43,43,43
	dc.b	44,44,44,44,44,45,45,45,45,45,46,46,46,46,46,47,47,47,47,47
	dc.b	48,48,48,48,48,49,49,49,49,49,50,50,50,50,50,51,51,51,51,51
	dc.b	52,52,52,52,52,53,53,53,53,53,54,54,54,54,54,55,55,55,55,55
	dc.b	56,56,56,56,56,57,57,57,57,57,58,58,58,58,58,59,59,59,59,59
	dc.b	60,60,60,60,60,61,61,61,61,61,62,62,62,62,62,63,63,63,63,63
	dc.b	64,64,64,64,64,65,65,65,65,65,66,66,66,66,66,67,67,67,67,67
	dc.b	68,68,68,68,68,69,69,69,69,69,70,70,70,70,70,71,71,71,71,71
	dc.b	72,72,72,72,72,73,73,73,73,73,74,74,74,74,74,75,75,75,75,75
	dc.b	76,76,76,76,76,77,77,77,77,77,78,78,78,78,78,79,79,79,79,79
	dc.b	80,80,80,80,80,81,81,81,81,81,82,82,82,82,82,83,83,83,83,83
	dc.b	84,84,84,84,84,85,85,85,85,85,86,86,86,86,86,87,87,87,87,87
	dc.b	88,88,88,88,88,89,89,89,89,89,90,90,90,90,90,91,91,91,91,91
	dc.b	92,92,92,92,92,93,93,93,93,93,94,94,94,94,94,95,95,95,95,95
	dc.b	96,96,96,96,96,97,97,97,97,97,98,98,98,98,98,99,99,99,99,99
	dc.b	100,100,100,100,100,101,101,101,101,101,102,102,102,102,102,103,103,103,103,103
	dc.b	104,104,104,104,104,105,105,105,105,105,106,106,106,106,106,107,107,107,107,107
	dc.b	108,108,108,108,108,109,109,109,109,109,110,110,110,110,110,111,111,111,111,111
	dc.b	112,112,112,112,112,113,113,113,113,113,114,114,114,114,114,115,115,115,115,115
	dc.b	116,116,116,116,116,117,117,117,117,117,118,118,118,118,118,119,119,119,119,119
	dc.b	120,120,120,120,120,121,121,121,121,121,122,122,122,122,122,123,123,123,123,123
	dc.b	124,124,124,124,124,125,125,125,125,125,126,126,126,126,126,127,127,127,127,127
	dc.b	128,128,128,128,128,129,129,129,129,129,130,130,130,130,130,131,131,131,131,131
	dc.b	132,132,132,132,132,133,133,133,133,133,134,134,134,134,134,135,135,135,135,135
	dc.b	136,136,136,136,136,137,137,137,137,137,138,138,138,138,138,139,139,139,139,139
	dc.b	140,140,140,140,140,141,141,141,141,141,142,142,142,142,142,143,143,143,143,143
	dc.b	144,144,144,144,144,145,145,145,145,145,146,146,146,146,146,147,147,147,147,147
	dc.b	148,148,148,148,148,149,149,149,149,149,150,150,150,150,150,151,151,151,151,151
	dc.b	152,152,152,152,152,153,153,153,153,153,154,154,154,154,154,155,155,155,155,155
	dc.b	156,156,156,156,156,157,157,157,157,157,158,158,158,158,158,159,159,159,159,159
	dc.b	160,160,160,160,160,161,161,161,161,161,162,162,162,162,162,163,163,163,163,163
	dc.b	164,164,164,164,164,165,165,165,165,165,166,166,166,166,166,167,167,167,167,167
	dc.b	168,168,168,168,168,169,169,169,169,169,170,170,170,170,170,171,171,171,171,171
	dc.b	172,172,172,172,172,173,173,173,173,173,174,174,174,174,174,175,175,175,175,175
	dc.b	176,176,176,176,176,177,177,177,177,177,178,178,178,178,178,179,179,179,179,179
	dc.b	180,180,180,180,180,181,181,181,181,181,182,182,182,182,182,183,183,183,183,183
	dc.b	184,184,184,184,184,185,185,185,185,185,186,186,186,186,186,187,187,187,187,187
	dc.b	188,188,188,188,188,189,189,189,189,189,190,190,190,190,190,191,191,191,191,191
	dc.b	192,192,192,192,192,193,193,193,193,193,194,194,194,194,194,195,195,195,195,195
	dc.b	196,196,196,196,196,197,197,197,197,197,198,198,198,198,198,199,199,199,199,199
	even

	ifmacrod RT_VRAM_WINDOW
; Video stores through DS or SS the translator leaves unmarked (a DS load of a
; segment whose window meets the frame outside the port's listed code, listed
; code left with DS there, or an SS load there in any code): the whole frame is
; changed at each present until one finds DS and SS off the frame (video.c).
; The flag first, then every row whole: a present between them still sees the
; flag. Keeps every register; the CCR is clobbered. Safe at interrupt level.
rt_vram_ds:
	st	rt_vram_ds_on
	movem.l	d0/a0,-(a7)
	lea	rt_vram_rows,a0
	move.w	#199,d0
.all:	move.l	#320,(a0)+		; lo 0, hi 320
	dbf	d0,.all
	movem.l	(a7)+,d0/a0
	clr.w	rt_vram_top
	move.w	#200,rt_vram_bottom
	addq.l	#1,rt_vram_ds_falls
	rts
	endif

; A graphics driver call returned here (a `call far [mem]` into a driver the
; translator names, or a game's own per-frame graphics call the port
; annotates), d7.l = the popped CS:IP for the caller's return check, kept. The
; outermost return publishes what the call drew: rows a driver marked, or the
; VGA planes written.
rt_vdrv_return:
	subq.w	#1,rt_vdrv_depth
	bne.s	.inner
	tst.w	rt_vram_bottom
	ifmacrod RT_VIDEO_PLANAR
	bne.s	.publish
	tst.b	rt_vga_dirty
	endif
	beq.s	.inner
.publish:
	movem.l	d0-d1/a0-a1,-(a7)
	jsr	rt_video_publish
	movem.l	(a7)+,d0-d1/a0-a1
.inner:	rts

; The port's code after the entries (port_entry.i; native routines that share the
; generated code's ABI).
	ifmacrod PORT_ENTRY_TAIL
	PORT_ENTRY_TAIL
	endif


	section	.bss,bss
	cnop	0,4
irq_interrupt_sp:
	ds.l	1
