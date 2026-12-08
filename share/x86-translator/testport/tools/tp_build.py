"""Build the test port's program, TP.EXE: a small MZ made here from encoded 8086
instructions, no third-party bytes.

    python3 tools/tp_build.py OUT_DIR

Layout (image offsets; link paragraph = offset / 16):
- 0000h code segment 0000: start-up, the main loop and the two hardware handlers;
- 01C0h code segment 001C: a far routine, and a far return at 001C:0010;
- 0200h data segment 0020 (DSEG): the tick count (+0), the last scan code (+2), the far
  routine's counter (+4), the exit routine's offset (+6), the key tick's offset (+8),
  the key tick's copy of the scan code (+0Ah), the key clear's port byte (+0Ch), its dead slot (+0Eh) and its loops' bytes
  (+20h..24h, +28h..2Ch);
- 0300h stack segment 0030, 256 bytes.

The program installs its INT 08h (IRQ0) and INT 09h handlers with INT 21h AH=25h, sets
mode 13h, fills the first row of A000h with REP STOSB, then loops ten times through a
near call (a store to A000h at the tick count) and a far call, waits for a key and exits.
After the handlers: an exit path (an entries.csv seed) that calls the exit routine
through the word at DSEG:0006 (`push ax; push cs; call word ptr [6]`, indirect.csv; the
routine is in noreturn.csv), a padding byte (B8h: as code, `mov ax,imm16` over the next
start), then a far routine entered at the next offset (an entries.csv seed), the
exit routine, and the key tick: the INT 09h handler calls it through the word at
DSEG:0008 (`call word ptr [8]`, irq-hooks.csv; indirect.csv's one traced target), and
it stores the scan code at DSEG:000A, a handler write the footprint shows; then the key
clear, the site's switch target that the trace never takes: the generated call
dispatches to it, so the proof follows it too (it reads port 61h and stores DSEG:000C),
then it stores AL at DSEG:000E and reads it back before it stores the interrupted DI
there, a store irq-dead-stores.csv accepts: its one reader reads only bytes written
after it on the same path (the host monitor's rule).
Then two loops over BX = 2, 1, 0 store AL at DSEG:0020+2*BX and DSEG:0028+2*BX, one
continuing on `dec bx; jns`, one leaving on `dec bx; js`: the proof's branch narrowing
bounds BX on those edges, so the footprint rows are exactly 0020..0024 and 0028..002C.
Then the proof's other precision rules, each with its footprint row: a loop loading
SI from the word table DSEG:0040..0045 (irq-bounds.csv: 0..3) and storing at
DSEG:0050+SI; a near call that reads the word fact its caller set at DSEG:0060 and
sets one at DSEG:0062 that the caller reloads (irq_call_facts: stores at DSEG:006A
and DSEG:0073); a call returning BX FFFFh with the flag byte DSEG:0090 set, or 0
with it clear, then a store at DSEG:01A0+BX only on the clear flag (irq_fact_paths:
the paths stay apart, so BX is 0 there); and BX FFFFh or 0 under `mov bl,4`, a
store at DSEG:0180+BX (irq_signed_bytes: BX FF04h..0004h, DSEG:0084..0184); and SI
loaded from the word DSEG:01C0, which irq-load-bounds.csv bounds to 0..5 at that load,
then a store at DSEG:01D0+SI (DSEG:01D0..01D5). Then a loop testing BX against 0C0h
at its head, SI = 2 x BX inside, and a store at DSEG:0400+SI after it: SI at the head
converges at 0..17Eh after widening, which the 1FFh step keeps (DSEG:0400..05FF). Then
the channel bytes DSEG:01F0..01F2, FFh (idle) or 0..8 (irq-bounds.csv `except`): a
store of FFh, a load of channel 1's byte, `cmp al,0FFh; je`, and a call on the
not-FFh edge to a routine that reloads the byte into BL and stores at DSEG:0210+BX
(the narrowed memory fact enters the call: DSEG:0210..0218). Then a routine storing
at DSEG:0700+SI, called with SI 0..0Fh by an unrolled loop (its exact contexts, up to
irq_ctx_limit) and then with SI 10h..2Fh from a loop calling it directly (the
interrupted frame in its window) and through a routine that calls it under 40h bytes
of locals (out of it) and again after them: those calls share one joined context
whose entry alternates between the frame's words present and absent, which must not
count as changes that widen SI (DSEG:0700..072F, not ..07FF). Then a loop of two
passes counted down in DX (`dec dx; jne`) storing at DSEG:0800+SI, SI one more each
pass, with a far call in its body (irq_dec_calls): run unrolled, SI is 0 or 1
(DSEG:0800..0801; joined, it would grow without bound). Then SI loaded from the word
DSEG:01C2 (any value), which irq-entry-bounds.csv bounds to 0..0Ah step 2 at the next
instruction, a store at DSEG:0900+SI (DSEG:0900..090A); and on a flag byte's branch SI
0F01h at a store with the same bound: no value of it lies in the bound, so the path ends
there (the monitor stops it) and the store is not in the footprint, only a runtime row.
Then DI loaded from the word DSEG:01E0, 0 (idle) or 0A80h..0A9Fh (irq-bounds.csv: a
sentinel apart from the bound, the load their hull), `or di,di; je`, and a store at
DSEG:0000+DI on the not-0 edge, which narrows DI to the bound (DSEG:0A80..0A9F).
Last, a routine only an entries.csv seed reaches, `push cs; call` of a far routine
after it, then `ret`: guest-calls.csv's far form of a near call.
"""

from __future__ import annotations

import os
import struct
import sys
from pathlib import Path

DSEG, FSEG, SSEG = 0x20, 0x1C, 0x30
NAME = "TP.EXE"


class Asm:
    """Bytes with labels: rel8/rel16 fix-ups resolved at the end, segment words recorded
    as relocations (image offsets)."""

    def __init__(self, base: int):
        self.base, self.b, self.labels, self.fix, self.relocs = base, bytearray(), {}, [], []

    def at(self, name):
        self.labels[name] = len(self.b)

    def raw(self, *bs):
        self.b += bytes(bs)

    def w(self, v):
        self.b += struct.pack("<H", v & 0xFFFF)

    def seg(self, v):        # a relocated segment word
        self.relocs.append(self.base + len(self.b))
        self.w(v)

    def rel8(self, op, name):
        self.raw(op, 0)
        self.fix.append((len(self.b) - 1, 1, name))

    def rel16(self, op, name):
        self.raw(op, 0, 0)
        self.fix.append((len(self.b) - 2, 2, name))

    def label_word(self, name):
        self.raw(0, 0)
        self.fix.append((len(self.b) - 2, 0, name))

    def done(self) -> bytes:
        for pos, n, name in self.fix:
            t = self.labels[name]
            if n == 0:
                struct.pack_into("<H", self.b, pos, t)
            elif n == 1:
                d = t - (pos + 1)
                assert -128 <= d < 128, name
                self.b[pos] = d & 0xFF
            else:
                struct.pack_into("<H", self.b, pos, (t - (pos + 2)) & 0xFFFF)
        return bytes(self.b)


def main_code() -> Asm:
    a = Asm(0)
    a.at("start")
    a.raw(0xB8); a.seg(DSEG)                    # mov ax,DSEG
    a.raw(0x8E, 0xD8)                           # mov ds,ax
    a.raw(0x1E, 0x0E, 0x1F)                     # push ds; push cs; pop ds
    a.raw(0xBA); a.label_word("timer")          # mov dx,timer
    a.raw(0xB8, 0x08, 0x25, 0xCD, 0x21)         # mov ax,2508h; int 21h
    a.raw(0xBA); a.label_word("kbd")            # mov dx,kbd
    a.raw(0xB8, 0x09, 0x25, 0xCD, 0x21)         # mov ax,2509h; int 21h
    a.raw(0x1F)                                 # pop ds
    a.raw(0xB8, 0x13, 0x00, 0xCD, 0x10)         # mov ax,0013h; int 10h
    a.raw(0xB8, 0x00, 0xA0, 0x8E, 0xC0)         # mov ax,0A000h; mov es,ax
    a.raw(0x31, 0xFF)                           # xor di,di
    a.raw(0xB9, 0x40, 0x01)                     # mov cx,320
    a.raw(0xB0, 0x01, 0xFC, 0xF3, 0xAA)         # mov al,1; cld; rep stosb
    a.raw(0xB9, 0x0A, 0x00)                     # mov cx,10
    a.at("top")
    a.rel16(0xE8, "fill")                       # call fill
    a.raw(0x9A); a.w(0); a.seg(FSEG)            # call far FSEG:0000
    a.rel8(0xE2, "top")                         # loop top
    a.at("wait")
    a.raw(0xA0, 0x02, 0x00)                     # mov al,[2]
    a.raw(0x84, 0xC0)                           # test al,al
    a.rel8(0x74, "wait")                        # jz wait
    a.raw(0xB8, 0x00, 0x4C, 0xCD, 0x21)         # mov ax,4C00h; int 21h
    a.raw(0xF4)                                 # hlt (not reached)
    a.at("fill")
    a.raw(0x8B, 0x1E, 0x00, 0x00)               # mov bx,[0]
    a.raw(0x26, 0x88, 0x07)                     # mov es:[bx],al
    a.raw(0xC3)                                 # ret
    a.at("timer")                               # INT 08h (IRQ0)
    a.raw(0x50, 0x1E)                           # push ax; push ds
    a.raw(0xB8); a.seg(DSEG)
    a.raw(0x8E, 0xD8)                           # mov ds,DSEG
    a.raw(0xFF, 0x06, 0x00, 0x00)               # inc word [0]
    a.raw(0xB0, 0x20, 0xE6, 0x20)               # mov al,20h; out 20h,al
    a.raw(0x1F, 0x58, 0xCF)                     # pop ds; pop ax; iret
    a.at("kbd")                                 # INT 09h
    a.raw(0x50, 0x1E)
    a.raw(0xB8); a.seg(DSEG)
    a.raw(0x8E, 0xD8)
    a.raw(0xE4, 0x60)                           # in al,60h
    a.raw(0xA2, 0x02, 0x00)                     # mov [2],al
    a.raw(0xFF, 0x16, 0x08, 0x00)               # call word ptr [8]: the key tick (indirect.csv)
    a.raw(0xB0, 0x20, 0xE6, 0x20)
    a.raw(0x1F, 0x58, 0xCF)
    a.at("leave")                               # the exit path
    a.raw(0x50, 0x0E)                           # push ax; push cs
    a.raw(0xFF, 0x16, 0x06, 0x00)               # call word ptr [6]: the exit routine
    a.raw(0xB8)                                 # padding (never runs)
    a.at("after")                               # a far routine at the next offset
    a.raw(0xA1, 0x04, 0x00, 0xCB)               # mov ax,[4]; retf
    a.at("quit")                                # the exit routine: no return
    a.raw(0xB8, 0x00, 0x4C, 0xCD, 0x21)         # mov ax,4C00h; int 21h
    a.raw(0xF4)                                 # hlt (not reached)
    a.at("keytick")                             # the key tick, called through DSEG:0008
    a.raw(0xA2, 0x0A, 0x00)                     # mov [0Ah],al: the last scan code again
    a.raw(0xC3)                                 # ret
    a.at("keyclear")                            # a switch target only (indirect.csv)
    a.raw(0xE4, 0x61)                           # in al,61h
    a.raw(0xA2, 0x0C, 0x00)                     # mov [0Ch],al
    a.raw(0xA2, 0x0E, 0x00)                     # mov [0Eh],al
    a.raw(0xA0, 0x0E, 0x00)                     # mov al,[0Eh]: the dead slot's reader
    a.raw(0x89, 0x3E, 0x0E, 0x00)               # mov [0Eh],di: the interrupted DI (irq-dead-stores.csv)
    a.raw(0x53, 0x56)                           # push bx; push si
    a.raw(0xBB, 0x02, 0x00)                     # mov bx,2
    a.at("jnsloop")                             # BX 2, 1, 0: `dec bx; jns` bounds it
    a.raw(0x8B, 0xF3, 0xD1, 0xE6)               # mov si,bx; shl si,1
    a.raw(0x88, 0x44, 0x20)                     # mov [si+20h],al: DSEG:0020..0024
    a.raw(0x4B)                                 # dec bx
    a.rel8(0x79, "jnsloop")                     # jns
    a.raw(0xBB, 0x02, 0x00)                     # mov bx,2
    a.at("jsloop")                              # the same, leaving by `dec bx; js`
    a.raw(0x8B, 0xF3, 0xD1, 0xE6)               # mov si,bx; shl si,1
    a.raw(0x88, 0x44, 0x28)                     # mov [si+28h],al: DSEG:0028..002C
    a.raw(0x4B)                                 # dec bx
    a.rel8(0x78, "jsdone")                      # js
    a.rel8(0xEB, "jsloop")                      # jmp
    a.at("jsdone")
    a.raw(0xBB, 0x02, 0x00)                     # mov bx,2
    a.at("wloop")                               # a word table (irq-bounds.csv 0040-0045)
    a.raw(0x8B, 0xF3, 0xD1, 0xE6)               # mov si,bx; shl si,1
    a.raw(0x8B, 0x74, 0x40)                     # mov si,[si+40h]: 0..3, the table's bound
    a.raw(0x88, 0x44, 0x50)                     # mov [si+50h],al: DSEG:0050..0053
    a.raw(0x4B)                                 # dec bx
    a.rel8(0x79, "wloop")                       # jns
    a.raw(0xC7, 0x06, 0x60, 0x00, 0x02, 0x00)   # mov word [60h],2: a fact for the callee
    a.rel16(0xE8, "facts")                      # call facts
    a.raw(0x8B, 0x1E, 0x62, 0x00)               # mov bx,[62h]: the callee's fact (3)
    a.raw(0x88, 0x47, 0x70)                     # mov [bx+70h],al: DSEG:0073
    a.rel16(0xE8, "flagged")                    # call flagged: BX FFFFh with [90h] = 1, or 0
    a.raw(0xF6, 0x06, 0x90, 0x00, 0x01)         # test byte [90h],1
    a.rel8(0x75, "skip")                        # jnz skip: the FFFFh path
    a.raw(0x88, 0x87, 0xA0, 0x01)               # mov [bx+1A0h],al: DSEG:01A0 (BX 0)
    a.at("skip")
    a.raw(0x84, 0xC0)                           # test al,al
    a.rel8(0x74, "signed")                      # jz: BX FFFFh or 0 (-1..0)
    a.raw(0x31, 0xDB)                           # xor bx,bx
    a.at("signed")
    a.raw(0xB3, 0x04)                           # mov bl,4: BX FF04h or 0004h
    a.raw(0x88, 0x87, 0x80, 0x01)               # mov [bx+180h],al: DSEG:0084..0184
    a.at("loadbound")
    a.raw(0x8B, 0x36, 0xC0, 0x01)               # mov si,[1C0h]: 0..5 (irq-load-bounds.csv)
    a.raw(0x88, 0x84, 0xD0, 0x01)               # mov [si+1D0h],al: DSEG:01D0..01D5
    a.raw(0x31, 0xDB, 0x31, 0xF6)               # xor bx,bx; xor si,si
    a.at("idxloop")                             # SI = 2 x the last BX: 0..17Eh at the head
    a.raw(0x81, 0xFB, 0xC0, 0x00)               # cmp bx,0C0h
    a.rel8(0x73, "idxdone")                     # jae idxdone
    a.raw(0x8B, 0xF3, 0xD1, 0xE6, 0x43)         # mov si,bx; shl si,1; inc bx
    a.rel8(0xEB, "idxloop")                     # jmp idxloop
    a.at("idxdone")
    a.raw(0x88, 0x84, 0x00, 0x04)               # mov [si+400h],al: DSEG:0400..05FF (1FFh step)
    a.raw(0xC6, 0x06, 0xF0, 0x01, 0xFF)         # mov byte [1F0h],0FFh: channel 0 idle
    a.raw(0xBB, 0x01, 0x00)                     # mov bx,1
    a.raw(0x8A, 0x87, 0xF0, 0x01)               # mov al,[bx+1F0h]: FFh or 0..8 (except)
    a.raw(0x3C, 0xFF)                           # cmp al,0FFh
    a.rel8(0x74, "chanidle")                    # je: idle
    a.rel16(0xE8, "chan")                       # call chan: the fact [bx+1F0h] 0..8 enters
    a.at("chanidle")
    a.raw(0x31, 0xF6)                           # xor si,si
    a.at("exactloop")                           # osc's 16 exact contexts (SI 0..0Fh, unrolled)
    a.rel16(0xE8, "osc")                        # call osc
    a.raw(0x46, 0x83, 0xFE, 0x10)               # inc si; cmp si,10h
    a.rel8(0x72, "exactloop")                   # jb
    a.at("oscloop")                             # SI 10h..2Fh: osc's joined context
    a.rel16(0xE8, "osc")                        # call osc: the interrupted frame in its window
    a.rel16(0xE8, "deep")                       # call deep: without it, then with it
    a.raw(0x46, 0x83, 0xFE, 0x30)               # inc si; cmp si,30h
    a.rel8(0x72, "oscloop")                     # jb
    a.raw(0x52, 0x31, 0xF6, 0xBA, 0x02, 0x00)   # push dx; xor si,si; mov dx,2
    a.at("decloop")                             # two passes, DX counting down: unrolled
    a.raw(0x88, 0x84, 0x00, 0x08)               # mov [si+800h],al: DSEG:0800..0801
    a.raw(0x9A); a.w(0x10); a.seg(FSEG)         # call far FSEG:0010
    a.raw(0x46, 0x4A)                           # inc si; dec dx
    a.rel8(0x75, "decloop")                     # jne
    a.raw(0x5A)                                 # pop dx
    a.raw(0x8B, 0x36, 0xC2, 0x01)               # mov si,[1C2h]: any word
    a.at("entrybd")                             # irq-entry-bounds.csv: SI 0..0Ah step 2
    a.raw(0x88, 0x84, 0x00, 0x09)               # mov [si+900h],al: DSEG:0900..090A
    a.raw(0xF6, 0x06, 0xC4, 0x01, 0x01)         # test byte [1C4h],1
    a.rel8(0x74, "entrypast")                   # jz entrypast
    a.raw(0xBE, 0x01, 0x0F)                     # mov si,0F01h: outside the bound
    a.at("entrycut")                            # irq-entry-bounds.csv: the path ends (I3 stops)
    a.raw(0x88, 0x84, 0x00, 0x0A)               # mov [si+0A00h],al: never in the footprint
    a.at("entrypast")
    a.raw(0x57, 0x8B, 0x3E, 0xE0, 0x01)         # push di; mov di,[1E0h]: 0 or 0A80h..0A9Fh
    a.raw(0x09, 0xFF)                           # or di,di
    a.rel8(0x74, "gappast")                     # je: the sentinel
    a.at("gapstore")
    a.raw(0x88, 0x05)                           # mov [di],al: DSEG:0A80..0A9F
    a.at("gappast")
    a.raw(0x5F)                                 # pop di
    a.raw(0x84, 0xC0)                           # test al,al: the key clear's last flags
    a.raw(0x5E, 0x5B)                           # pop si; pop bx
    a.raw(0xC3)                                 # ret
    a.at("chan")                                # a channel's command: reloads its byte
    a.raw(0x8A, 0x9F, 0xF0, 0x01)               # mov bl,[bx+1F0h]: the caller's fact, 0..8
    a.raw(0x88, 0x87, 0x10, 0x02)               # mov [bx+210h],al: DSEG:0210..0218
    a.raw(0xC3)                                 # ret
    a.at("deep")                                # osc under 40h bytes of locals, then not
    a.raw(0x83, 0xEC, 0x40)                     # sub sp,40h
    a.rel16(0xE8, "osc")                        # call osc: the interrupted frame out of its window
    a.raw(0x83, 0xC4, 0x40)                     # add sp,40h
    a.rel16(0xE8, "osc")                        # call osc: in it
    a.raw(0xC3)                                 # ret
    a.at("osc")
    a.raw(0x88, 0x84, 0x00, 0x07)               # mov [si+700h],al: DSEG:0700..072F
    a.raw(0xC3)                                 # ret
    a.at("facts")                               # reads its caller's fact, sets one
    a.raw(0x8B, 0x1E, 0x60, 0x00)               # mov bx,[60h]: 2
    a.raw(0x88, 0x47, 0x68)                     # mov [bx+68h],al: DSEG:006A
    a.raw(0xC7, 0x06, 0x62, 0x00, 0x03, 0x00)   # mov word [62h],3
    a.raw(0xC3)                                 # ret
    a.at("flagged")                             # a stop flag and an index apart
    a.raw(0xC6, 0x06, 0x90, 0x00, 0x00)         # mov byte [90h],0
    a.raw(0xBB, 0x00, 0x00)                     # mov bx,0
    a.raw(0x84, 0xC0)                           # test al,al
    a.rel8(0x74, "flagdone")                    # jz
    a.raw(0xC6, 0x06, 0x90, 0x00, 0x01)         # mov byte [90h],1
    a.raw(0xBB, 0xFF, 0xFF)                     # mov bx,0FFFFh
    a.at("flagdone")
    a.raw(0xC3)                                 # ret
    a.at("pushcall")                            # an entries.csv seed (guest-calls.csv's far form)
    a.raw(0x0E)                                 # push cs
    a.rel16(0xE8, "farret")                     # call farret: it returns far
    a.raw(0xC3)                                 # ret
    a.at("farret")
    a.raw(0xA1, 0x04, 0x00, 0xCB)               # mov ax,[4]; retf
    return a


def far_code() -> Asm:
    a = Asm(FSEG * 16)
    if os.environ.get("TP_PLANT") == "push186":    # a sabotage plant: an 80186 form
        a.raw(0x6A, 0x01, 0x58)                     # push 1; pop ax
    a.raw(0x83, 0x06, 0x04, 0x00, 0x01)         # add word [4],1
    a.raw(0xCB)                                 # retf
    a.raw(*([0x90] * (0x10 - len(a.b))))        # padding (never runs)
    a.raw(0xCB)                                 # FSEG:0010, the key clear's far call: retf
    return a


def labels() -> dict[str, int]:
    a = main_code()
    a.done()
    return a.labels


def image() -> tuple[bytes, list[int]]:
    m, f = main_code(), far_code()
    code = m.done()
    assert len(code) <= FSEG * 16
    img = bytearray(SSEG * 16 + 0x100)
    img[:len(code)] = code
    fc = f.done()
    img[FSEG * 16:FSEG * 16 + len(fc)] = fc
    struct.pack_into("<H", img, DSEG * 16 + 6, m.labels["quit"])   # the exit routine's offset
    struct.pack_into("<H", img, DSEG * 16 + 8, m.labels["keytick"])  # the key tick's offset
    return bytes(img), m.relocs + f.relocs


def exe() -> bytes:
    img, relocs = image()
    hdr_paras = 4                       # 64 bytes: the header and the relocation table
    total = hdr_paras * 16 + len(img)
    h = bytearray(hdr_paras * 16)
    struct.pack_into("<2sHHHHHHHHHHHHH", h, 0, b"MZ", total % 512, (total + 511) // 512,
                     len(relocs), hdr_paras, 0, 0xFFFF, SSEG, 0x100, 0, 0, 0, 0x1C, 0)
    for k, r in enumerate(relocs):
        struct.pack_into("<HH", h, 0x1C + 4 * k, r & 15, r >> 4)
    assert 0x1C + 4 * len(relocs) <= len(h)
    return bytes(h) + img


if __name__ == "__main__":
    out = Path(sys.argv[1])
    out.mkdir(parents=True, exist_ok=True)
    (out / NAME).write_bytes(exe())
