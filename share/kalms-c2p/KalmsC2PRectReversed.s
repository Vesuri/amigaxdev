; C ABI adapter for c2p1x1_8_c5_030_2_rev (make_reversed.py): KalmsC2PRect for a
; byte-reversed chunky source, pixel i at view[-1 - i] (the x86 runtimes' guest memory).
; void amigaxdevKalmsC2PRectReversed(const uint8_t *source, uint8_t *destination,
;                      uint32_t width, uint32_t rows);
; source is view - (first pixel's index): the kernel reads each row's longs downwards from
; it, rows C2P_SOURCE_STRIDE apart downwards. Otherwise as KalmsC2PRect.s: the same
; strides, the same output bit for bit; the unused prefetch reads the four bytes below each
; converted span. No SMC init is used.
        section code,code
        xdef amigaxdevKalmsC2PRectReversed
amigaxdevKalmsC2PRectReversed:
        movem.l d2-d3/a2-a3,-(sp)
        move.l  20(sp),a2
        move.l  24(sp),a3
        move.l  28(sp),d0
        move.l  32(sp),d2
        moveq   #1,d1
        moveq   #0,d3
        bsr     c2p1x1_8_c5_030_2_rev_init
.row:
        move.l  a2,a0
        move.l  a3,a1
        bsr     c2p1x1_8_c5_030_2_rev
        suba.w  #C2P_SOURCE_STRIDE,a2
        adda.w  #C2P_OUTPUT_STRIDE,a3
        subq.l  #1,d2
        bne.s   .row
        movem.l (sp)+,d2-d3/a2-a3
        rts
BPLX    equ C2P_MAX_WIDTH
BPLY    equ 1
BPLSIZE equ C2P_PLANE_STRIDE
        include "c2p1x1_8_c5_030_2_rev.s"

; The final scratch read is prefetch only, but keep it inside allocated BSS.
        ds.l 1
