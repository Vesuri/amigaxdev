#!/usr/bin/env python3
"""Host unit tests of the canonical DOS runtime (share/dos-runtime):

    python3 scripts/test_dos_runtime.py [--sabotage] [--keep]

The tree's C modules, audio/fm_paula.c, audio/paula_out.c, audio/file_buffer.c and scripts/test_dos_runtime.c (a host platform, the generated
program's symbols stubbed, one function per test) are built with the host cc against the
example port's profile (share/dos-runtime/example-port: no EMS, chained mode 13h, no
pointer, no DSP, the AdLib at 388h, PIT latches on any channel, the gameport counted with
IF set; the main build's RT_PSP_HANDLER_SEG apart from RT_PARENT_PSP, as under a loader:
MAIN below). Each test runs in its own process in an empty game directory:

- exec: the MZ's EXEC, relocation, registers, PSP (its handler vectors' segment and its
  parent) and MCB chain; the executable in two reads (RT_EXEC_BUFFERED), and without a
  buffer the image and the relocations in a read each; a file whose last page is short
  stops on the whole-page read (RT_EXEC_WHOLE_PAGES);
- pit: channel 0 reprogrammed, the counter latch of channels 0 and 2 read low then high;
- irq0: the game's IRQ0 handler, the tick ring counted through a long service, the BIOS tick
  advanced only by the handler's chain (INT 1Ah reads it), the BIOS's own vector;
- kbc: IRQ 1's byte for the game's INT 09h, the 61h acknowledge, a key waiting for the LED answer's read, the LED command;
- gameport: the read counts with IF clear; with IF set the reads numbered and a tick
  delivered at a given read, which drops the sample;
- opl: the OPL2 status and timers at 388h/389h;
- dac: 3C8h/3C9h writes, 3C7h/3C9h reads, an unchanged rewrite no change;
- chained: chained mode 13h presents only the changed 32-pixel groups, pixels in order;
- frame: the capped mouse poll with nothing drawn since the last returns at once;
- files: INT 21h open, read (stored four bytes at a time), seek, close, 43h, 44h IOCTL 00h,
  47h and 19h on a temp dir; "." and ".." components, the time stamp's SS:SP, the device
  handles' reference counts;
- memory: INT 21h 4Ah, 48h, 49h over the MCB chain, errors 8 and 9;
- int20: INT 20h terminates;
- fmfx: audio/fm_paula.c's effect render of nine additive channels at full level, each
  channel's output shifted so that the 16-bit mix holds them;
- filebuf: audio/file_buffer.c's read-ahead over a file in memory: a read finished at the
  file's end makes no raw read past it, a failed read leaves no end mark, a release puts
  the real position back and frees the buffer;
- palrows: a DAC block set presents the rows stored before it first (RT_PALETTE_ROWS);
- fmloops: audio/fm_paula.c's loop cache finds a loop rendered before (FM_LOOP_INDEX's
  hashed index): a patch changed and changed back renders nothing new.

The dac test also writes a word to 3C8h (RT_DAC_WORD_OUT: the index, then the first
component).

A second build, the example with the EGA version's options (RT_DEV_EGA, RT_PRESENT_PATCH;
no VGA registers), runs:

- fmvoices: audio/fm_paula.c's voice selection: a unison (channels layering one note) takes one
  voice at the layers' summed power, the voice stays on the held layer when another layer keys
  on later, and the loudest notes of all nine channels take the voices.
- fmfeedback: audio/fm_paula.c renders a feedback loop whose modulator is loud enough for its
  feedback at the chip's rate: feedback 7, and feedback 4 at full level, at two pitches of one
  loop length render two loops; feedback 4 9 dB softer, feedback 3 with a 128-byte loop, and no
  feedback reuse their loop at a new period; a noise loop holds 100 ms of unlike periods, and an
  additive one's carrier at multiple 15 (hundreds of cycles a loop) sounds at its pitch.
- fmlooplen: audio/fm_paula.c's loop lengths: a carrier with vibrato takes a loop 3 clocks above
  PERIOD_MIN, a held note's falling pitch keeps its loop to 2 * PERIOD_MIN + 8, a chip-rate loop
  keeps its render through an eighth of its rate, a noise loop (100 ms of periods) through 2.25 dB
  of its modulator's level (6 dB steps), not 9 dB.
- fmselect: audio/fm_paula.c's selection beyond level: the melody (the highest keyed note) keeps
  its voice against a note 5 dB louder; a note no longer new does not come in late 7.5 dB louder
  than playing ones, nor with the melody's bonus, only 12 dB louder; a note keyed a field before
  keeps its voice against a new one 5 dB louder; one instrument's sub-bass notes take one voice,
  the newest key-on's (at 80 and 100 Hz two); of layers keyed together the one loudest past the
  attacks leads; an attack is judged half a field on (voiced in its key-on's field, its loop with
  its attacking modulator).
- fmoctave: audio/fm_paula.c's octave pairs: one instrument keyed on two channels an octave apart
  in one field takes one voice, its loop both notes at their levels (the upper 6 dB under, its
  partial 6 dB under), the louder's level 6 dB up for the composite's halving; two octaves too;
  not a fifth apart, another instrument (another attack) or keyed a field apart; the pair ends
  when one is keyed without the other.
- fmpeak: audio/fm_paula.c plays a key-on field of an instant attack at the note's peak, the
  next field at its middle.
- fmdrums: audio/fm_paula.c's rhythm mode: drums struck in one field play as one sample on one
  voice (channel FM_DRUMS), once, without restarts while it plays; a drum struck at another
  level reuses its sample at a lower volume; the samples the doubled drums' (four times the peak,
  soft-clipped), drums struck together summed, a drum ranked for a voice at its doubled level;
  five drums beside three notes take one voice; without rhythm mode no drums.
- fmdrumkit: audio/fm_paula.c's drum kit: sounds rendered at startup are the samples a strike
  plays, the bytes a strike would render, with no render at the strike at any level; a sound
  the kit lacks plays its sound of that drum (a miss, no render); a repeated sound kept once; a store too small keeps fewer; fm_init empties the kit.
- fmsteps: fm_field's steps with fm_steps: a key-on's from its attack's start, a modulator decay's
  on loops of their own, none once settled or with fm_steps 0.
- fmlfo: FM_FIELD_LFO's deep vibrato moves a VIB carrier's period, its deep tremolo an AM
  operator's volume, and neither moves a note without them.
- fmlayers: fm_layers, a unison voice's channels its group's, a single note's its own; another
  instrument (a different multiplier) on the same note is not a layer.
- fmdrumlevel: FM_DRUM_LEVEL_SHIFT 1 (run in the EMS build): a drum's sample at half the main
  build's level (its peak 33-63), drums struck together summed below the int8 limits.
- fmnorhythm: FM_RHYTHM 0 (run in the DSP build, whose example config leaves it off): with
  rhythm mode set, the drums play nothing and channel 7's note plays as a melodic channel.
- fmkeep: a loop stays the fm_keep fields after its last use (a pool of two loops, three patches).
- paulaout: audio/paula_out.c plays a field's commands at the vertical blank its delay on, a
  key-on's restart at its tick's time plus the delay and 1.5 fields (held deliveries
  included) in a DMA-off wait, one without an edge or a kept tick at its field, one past its
  time late, one no interrupt reached with the newer command; steps a quarter field apart; a
  sample's voice at the next vertical blank, never the FM commands made while it was lent; a
  step or tick with nothing queued or due does not scan the queue.
- ega: the EGA model's mode set, write modes 0-2 through the map mask, the bit mask and the
  latches, read modes 0 and 1, the marks of page 0 in bytes, a rep stosb, the present of
  the marked words from the planes, the attribute palette after the stored rows, the stops;
- egamouse: INT 33h AX=3 in mode 0Eh answers the position without a cell;
- patch: mode 13h presents the marked rows from the view itself (guest memory, no compare).

A third build, the example with the DSP's base model (RT_DEV_DSP), runs:

- dsp: the write status at 22Ch busy on every second read (RT_DSP_BUSY_ALTERNATE).

A fourth build, the example with EMS and the EMS driver's device (RT_EMS, RT_DOS_EMM_DEVICE),
runs:

- emm: EMMXXXX0 opened beside a file takes its own SFT entry (RT_DOS_EMM_HOLDS_SFT), its
  output status, both closed; INT 67h AH=4Ch's page count (RT_EMS_HANDLE_PAGES).

A fifth build, the example with an EXEPACK root (RT_EXEC_EXEPACK), runs:

- exepack: a synthetic packed root (built in the test) with the 16- and the 18-byte
  header (skip_len 2): a fill and a copy command unpacked over the prefix left in place,
  fixups in two relocation sections, the stub left at the load segment + dest_len with
  mem_start and real_CS set, the exit registers and FLAGS; a plain MZ root stops.

A sixth build, the example with counter reads without a latch (RT_PIT_UNLATCHED), runs:

- unlatched: channel 0 at a 2000h divisor and channel 2 never programmed read lo, hi
  alternating from the live count with no latch command; a latch after a live low byte
  answers its high byte, then its low (the flip-flop shared); a second latch ignored, a
  control word resetting the flip-flop and dropping the latch; access 1 and 2 one byte
  each; channel 2's gate on (61h bit 0) stops.
- crtcplat (RT_CRTC_START_PLATFORM): a CRTC start change marks no row and brings one
  present with no rectangles, plat_crtc_start called with the start before it; the frame
  stays VGA memory from byte 0 (a store presented at its memory row); a start set back
  before a present passes nothing.
- asynctable (RT_ASYNC_HANDLER_TABLE): a posted tick for the proved INT 08h handler runs
  asynchronously, one for another handler is delivered at the poll; both count in
  rt_irq0_runs.

The files test also checks IOCTL 07h of a file (RT_DOS_STATUS_FILES), AH=0Eh
(RT_DOS_SELECT_DRIVE) and AH=2Ah (RT_DOS_GET_DATE).

And with the m68k cross compiler (M68K_CC, default ~/.local/opt/bin/m68k-amiga-elf-gcc;
skipped without it) align: every static the tree declares RT_ALIGNED (and the audio
FM_ALIGNED, and every even-sized audio object of 4 bytes or more) is long-aligned in the example port's m68k objects, and in its EMS variants'
(RT_STATICS_ALIGNED, FM_STATICS_ALIGNED; GCC aligns 32-bit data to 2 there).

The profile also compiles (-Werror) in variants: the example as a sync build, with the
planar VGA and the pointer, with EMS, the DSP and the other options, and a missing option
name must fail. --sabotage plants faults in a copy of the tree, each of which must make
its test fail. Builds and plants run within $AMIGA_JOBS at nice 10.
"""

from __future__ import annotations

import os
import re
import shutil
import subprocess
import sys
import tempfile
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
TREE = ROOT / "share/dos-runtime"
HARNESS = ROOT / "scripts/test_dos_runtime.c"
CC = os.environ.get("CC", "cc")
CFLAGS = ["-std=gnu11", "-O1", "-Wall", "-Wextra", "-Werror"]
JOBS = max(1, int(os.environ.get("AMIGA_JOBS") or (os.cpu_count() or 2) // 2))
TESTS = ("exec", "pit", "irq0", "kbc", "gameport", "opl", "dac", "chained", "frame", "files",
         "memory", "int20", "fmfx", "filebuf", "palrows", "fmloops", "fmvoices", "fmfeedback", "fmlooplen", "fmselect", "fmhits", "fmoctave", "fmpeak", "fmdrums", "fmdrumkit", "fmsteps", "fmkeep", "fmlfo", "fmlayers", "fmnorhythm", "paulaout", "cursor", "guestcall", "biostick")
# Run in a second build, the example with the EGA version's options (EGA below).
TESTS_EGA = ("ega", "egamouse", "patch")
# Run in a third build, the example with the DSP's base model (DSP below).
TESTS_DSP = ("dsp",)
# Run in a fourth build, the example with EMS and EMMXXXX0, and the drums 6 dB lower (EMS below).
TESTS_EMS = ("emm", "fmdrumlevel")
# Run in a fifth build, the example with an EXEPACK root (EXEPACK below).
TESTS_EXEPACK = ("exepack",)
# Run in a sixth build, the example with counter reads without a latch (UNLATCHED below).
TESTS_UNLATCHED = ("unlatched", "crtcplat", "asynctable")
# Run in a seventh build, the CRTC start to the platform with the patch present and its compare
# (CRTCPATCH below).
TESTS_CRTCPATCH = ("crtcpatch", "patchcmp")
M68K_CC = os.environ.get("M68K_CC", str(Path.home() / ".local/opt/bin/m68k-amiga-elf-gcc"))
M68K_OBJDUMP = M68K_CC[:-3] + "objdump" if M68K_CC.endswith("gcc") else "m68k-amiga-elf-objdump"

# (file in the tree, old, new, the test that must fail)
PLANTS = [
    ("machine.c", "        wr16(a, rd16(a) + load);\n    }\n    if (rest) {", "        wr16(a, rd16(a));\n    }\n    if (rest) {",
     "exec"),
    ("machine.c", "wr16(p + 0x10, RT_PSP_HANDLER_SEG);", "wr16(p + 0x10, RT_PARENT_PSP);", "exec"),
    ("machine.c", "        if (rt_irq_ring[slot] == 8) {\n", "        if (0) {\n", "irq0"),
    ("machine.c", "    if (!guest_vector(8)) {\n        return n;", "    if (0) {\n        return n;", "irq0"),
    ("machine.c", "wr16(p + 0x14, RT_PSP_HANDLER_SEG);", "wr16(p + 0x14, RT_PARENT_PSP);", "exec"),
    ("machine.c", "relocs_at >= sizeof h ? plat_alloc(skip + size) : 0;", "relocs_at >= sizeof h ? (uint8_t *)0 : 0;", "exec"),
    ("machine.c", "        if (!rest && k % BLOCK == 0) {", "        if (!rest && k % BLOCK == 1) {", "exec"),
    ("ports.c", "#if !RT_PIT_LATCH_ANY\n", "#if 1\n", "pit"),
    ("ports.c", "(access == 3 && pit_latch_left[ch] == 1)", "(access == 3 && pit_latch_left[ch] == 2)",
     "pit"),
    ("machine.c", "        if (vector == 8 && guest_vector(vector) && ASYNC_HANDLER()) {\n            irq_settle();",
     "        if (vector == 8 && guest_vector(vector) && ASYNC_HANDLER()) {\n            bios_tick();\n            irq_settle();",
     "irq0"),
    ("machine.c", "        --rt_irq_more[slot];\n", "        rt_irq_more[slot] = 0;\n", "irq0"),
    ("ports.c", "        kbc_led = 0;\n    } else if (v == 0xed)", "        kbc_led = 1;\n    } else if (v == 0xed)",
     "kbc"),
    ("ports.c", "return (uint8_t)((port61 & 0x0f) | 0x20);", "return (uint8_t)(port61 & 0x0f);", "kbc"),
    ("machine.c", " && !BENCH_RUNS &&\n           !rt_kbc_full();", " && !BENCH_RUNS;", "kbc"),
    ("machine.c", "                guest_vector(0x09) && rt_kbc_full()) {\n            break;", "                guest_vector(0x09) && rt_kbc_full() && 0) {\n            break;", "kbc"),
    ("ports.c", "if (++rt_joystick_reads == rt_joystick_tick_read)",
     "if (rt_joystick_reads++ == rt_joystick_tick_read)", "gameport"),
    ("ports.c", "(joystick_reads <= joystick_latch[0])", "(joystick_reads < joystick_latch[0])", "gameport"),
    ("ports.c", "v |= (uint8_t)(0x80 | 0x40 >> k);", "v |= (uint8_t)(0x40 >> k);", "opl"),
    ("port.h", "#define RT_OPL_BASE (RT_OPL_ADLIB ? 0x388 : 0x228)",
     "#define RT_OPL_BASE (RT_OPL_ADLIB ? 0x228 : 0x388)", "opl"),
    ("video.c", "if (*(e) != ((v) & 0x3f)) {", "if (1) {", "dac"),
    ("video.c", "dac_component];\n    if (++dac_component == 3) {", "dac_component];\n    if (++dac_component == 2) {",
     "dac"),
    ("video.c", "(*s++);\n            --h;\n            differ |= *h ^ v;\n",
     "(*s++);\n            --h;\n            differ |= 0;\n", "chained"),
    ("video.c", "            --h;\n            differ |= *h ^ v;\n            *h = v;\n        }\n        if (differ) {\n            mask |= (uint16_t)(1u << k);\n        }\n    }\n    return mask;\n}\n#else",
     "            --h;\n            differ |= 0;\n            *h = v;\n        }\n        if (differ) {\n            mask |= (uint16_t)(1u << k);\n        }\n    }\n    return mask;\n}\n#else", "chained"),
    ("video.c", "uint32_t v = __builtin_bswap32(*s++);", "uint32_t v = *s++;", "chained"),
    ("dos.c", "(int32_t)((uint32_t)rt_r.cx << 16 | rt_r.dx), AL(rt_r.ax));",
     "(int32_t)((uint32_t)rt_r.cx << 16 | rt_r.dx), 0);", "files"),
    ("dos.c", "*(rt_u32 *)end = __builtin_bswap32(*(const rt_u32 *)s);", "*(rt_u32 *)end = *(const rt_u32 *)s;",
     "files"),
    ("dos.c", "            a += up + (end != 0);\n", "            a += up;\n", "files"),
    ("dos.c", "(uint16_t)(rt_r.sp - 6 - 6 - 18));", "(uint16_t)(rt_r.sp - 6 - 18));", "files"),
    ("dos.c", "SET_AL(rt_r.ax, device_refs[sft]--);", "SET_AL(rt_r.ax, device_refs[sft]);", "files"),
    ("machine.c", "RT_PUT32(rt_guest - a - 3, (uint32_t)cs << 16 | ip);",
     "RT_PUT32(rt_guest - a - 3, (uint32_t)ip << 16 | cs);", "irq0"),
    ("video.c", "    uint8_t ends = drawn;\n", "    uint8_t ends = 1;\n", "frame"),
    ("audio/fm_paula.c", "            if (steps_on) {\n                from[k] = *o;\n            }\n", "", "fmsteps"),
    ("audio/fm_paula.c", "uint32_t dt = (uint32_t)(2 * s + 1) * 128 / FM_STEPS;", "uint32_t dt = 128;", "fmsteps"),
    ("audio/fm_paula.c", "        int32_t a = (int32_t)att + lo - mid;", "        int32_t a = (int32_t)att + 0 * (lo - mid);", "fmsteps"),
    ("audio/fm_paula.c", "int16_t slot = loop_for(key, v->bytes, step_budget != 0);", "int16_t slot = loop_for(key, v->bytes, 0);", "fmsteps"),
    ("audio/fm_paula.c", "        oldest = stamp - fm_keep;", "        oldest = stamp - 1;", "fmkeep"),
    ("audio/paula_out.c", "        early = (early < lines / 2u ? early : lines / 2u) / 2u;", "        early = 0;", "paulaout"),
    ("audio/fm_paula.c", "                    fm_layers[best] |= (uint16_t)(1u << d);", "", "fmlayers"),
    ("audio/fm_paula.c", "        field_vib = (uint8_t)((mid >> 10) & 7);", "        field_vib = 0;", "fmlfo"),
    ("audio/fm_paula.c", "#define FIELD_TREM(opl, off) ((opl)[0x20 + (off)] & 0x80 ? field_trem : 0)",
     "#define FIELD_TREM(opl, off) 0", "fmlfo"),
    ("audio/paula_out.c", "e->start = t + lead + lines / 2;", "e->start = t + lines + lines / 2;", "paulaout"),
    ("audio/paula_out.c", "if ((int32_t)(runs - ring_runs[i]) > 0) {", "if ((int32_t)(runs - ring_runs[i]) >= 0) {", "paulaout"),
    ("audio/paula_out.c", "                if (!q[k][c].lent) {\n", "                if (0) {\n", "paulaout"),
    ("audio/paula_out.c", "    if (l + lines / 2 < last_line) {", "    if (0) {", "paulaout"),
    ("audio/paula_out.c", "    if (ticks && t <= last_t) {", "    if (0) {", "paulaout"),
    ("audio/paula_out.c", "            if (wait && (int32_t)(e->window - wait->window) > 0) {", "            if (0) {", "paulaout"),
    ("audio/paula_out.c", "                    due = e->start;     /* a command waits for its vertical blank's scan */\n", "", "paulaout"),
    ("audio/paula_out.c", "                due = at;\n", "", "paulaout"),
    ("audio/paula_out.c", "        ring_time[(i - 1) % PO_RING] -= lines;\n", "", "paulaout"),
    ("audio/paula_out.c", "        last_t = ring_time[(ticks - 1) % PO_RING];\n", "", "paulaout"),
    ("audio/paula_out.c", "        if (best->state == E_RESTART || again) {", "        if (best->state == E_RESTART || (again && 0)) {", "paulaout"),
    ("audio/paula_out.c", "        if (k > pl[c].k) {", "        if (0) {", "paulaout"),
    ("audio/paula_out.c", "            pl[c].origin = best->window * lines;", "            pl[c].origin = best->window * lines + lines / 2;", "paulaout"),
    ("audio/paula_out.c", "            n->start = base + lines;", "            n->start = base + lead;", "paulaout"),
    ("audio/paula_out.c", "                    if ((int32_t)(e->start - known) <= 0) {", "                    if ((int32_t)(e->start - known) <= 0 && 0) {", "paulaout"),
    ("audio/paula_out.c", "    fm_keep = (uint8_t)(delay + 1);", "    fm_keep = 1;", "paulaout"),
    ("audio/paula_out.c", "        plat_paula_dma(restart);\n", "", "paulaout"),
    ("audio/paula_out.c", "            volume(c, v->volume);\n        }\n        e->state = E_NONE;", "        }\n        e->state = E_NONE;", "paulaout"),
    ("audio/paula_out.c", "        gap = base - last_t;\n", "", "paulaout"),
    ("audio/paula_out.c", "                    po_stats.max_field = vfield;\n", "", "paulaout"),
    ("audio/fm_paula.c", "    osh = (uint8_t)FX_SHIFT(channels);\n", "    osh = 0;\n", "fmfx"),
    ("dos.c", "rd8(DOS_SDA + 0x16)); break;", "rd8(DOS_SDA + 0x17)); break;", "files"),
    ("dos.c", "    wr16(lin(seg - 1, 1), 0);\n    set_cf(0);", "    wr16(lin(seg - 1, 1), 1);\n    set_cf(0);",
     "memory"),
    ("dos.c", "wr16(m + 3, rd16(m + 3) + rd16(next + 3) + 1);", "wr16(m + 3, rd16(m + 3) + rd16(next + 3));",
     "memory"),
    ("machine.c", "        plat_exit(0);\n#endif\n#if RT_INT02_IRET", "        plat_exit(1);\n#endif\n#if RT_INT02_IRET",
     "int20"),
    ("audio/file_buffer.c", "        if (b->ended) break;                    /* no raw read past the end found */\n", "",
     "filebuf"),
    ("audio/file_buffer.c", "            b->ended = 0;                       /* a failed read marks no end */\n", "",
     "filebuf"),
    ("audio/file_buffer.c", "    if (b->data) file_buffer_raw_free(b->data);\n    b->data = 0;\n    return 0;",
     "    b->data = 0;\n    return 0;", "filebuf"),
    ("audio/file_buffer.c", "    if (file_buffer_sync(b, f) < 0) return -1;\n", "    (void)f;\n", "filebuf"),
    ("runtime.h", "#define RT_ALIGNED __attribute__((aligned(4)))", "#define RT_ALIGNED", "align"),
    ("audio/fm_paula.h", "#define FM_ALIGNED __attribute__((aligned(4)))", "#define FM_ALIGNED", "align"),
    ("video.c", "    if (rt_vram_top < rt_vram_bottom) {\n        present();", "    if (0) {\n        present();",
     "palrows"),
    ("ega.c", "    case 0: return (uint8_t)((d & mask) | (latch & ~mask));", "    case 0: return (uint8_t)(d | (latch & ~mask));",
     "ega"),
    ("ega.c", "        case 1:\n            d = latch;", "        case 1:\n            d = rotated;", "ega"),
    ("ega.c", "    return (uint8_t)~differ;", "    return differ;", "ega"),
    ("ega.c", "    if (off >= EGA_PAGE_BYTES) {", "    if (off > EGA_PAGE_BYTES) {", "ega"),
    ("ega.c", "    if (rep) {\n        rt_r.cx = 0;", "    if (rep) {\n        rt_r.cx = 1;", "ega"),
    ("video.c", "        rt_dac[k * 3 + 1] = (uint8_t)((k & 0x17) == 6 ? 0x15", "        rt_dac[k * 3 + 1] = (uint8_t)((k & 0x17) == 6 ? 0x2a",
     "ega"),
    ("video.c", "    uint16_t group = ega ? 2 : 32;", "    uint16_t group = ega ? 1 : 32;", "ega"),
    ("video.c", "            if (ega_mode()) {\n#if RT_PALETTE_ROWS\n                rt_palette_rows();", 
     "            if (ega_mode()) {\n#if 0\n                rt_palette_rows();", "ega"),
    ("input.c", "/* the EGA's mode 0Eh: no cell */\n            rt_r.cx = (uint16_t)mouse_x;",
     "/* the EGA's mode 0Eh: no cell */\n            rt_r.cx = (uint16_t)mouse_x & 0xfffe;", "egamouse"),
    ("video.c", "        plat_present(rt_span(0xa0000, 1) + 1, rects, n, masked);",
     "        plat_present(rt_span(0xa0000, 1), rects, n, masked);", "patch"),
    ("video.c", "        uint16_t x0 = row->lo & (uint16_t)-group, x1 = (row->hi + group - 1) & (uint16_t)-group;",
     "        uint16_t x0 = row->lo, x1 = (row->hi + group - 1) & (uint16_t)-group;", "patch"),
    ("ports.c", "        rt_dac_out(0x3c9, (uint8_t)(value >> 8));", "        rt_dac_out(0x3c9, (uint8_t)value);",
     "dac"),
    ("ports.c", "        v = (uint8_t)(0x2a | dsp_busy);\n        dsp_busy ^= 0x80;\n        break;\n#else\n    case 0x22c: v = 0x2a;",
     "        v = (uint8_t)(0x2a | dsp_busy);\n        break;\n#else\n    case 0x22c: v = 0x2a;", "dsp"),
    ("audio/fm_paula.c", "    bucket[bucket_of(key)] = (int16_t)slot;\n", "", "fmloops"),
    ("audio/fm_paula.c", "df * UNISON_DIV <= (xc < xd ? xc : xd)) || sub) && same_patch(opl, c, d)) {", "df * UNISON_DIV < (xc < xd ? xc : xd) / 1024) || sub) && same_patch(opl, c, d)) {", "fmvoices"),
    ("audio/fm_paula.c", "r = (opl[0xb0 + d] & 0x20) && !newkey[d] ? 3 : r > 1 ? r : 1;", "r = r > 1 ? r : 1;", "fmvoices"),
    ("audio/fm_paula.c", "            choice[i] = choose_channel(score, 0, FM_SOURCES - 1);",
     "            choice[i] = choose_channel(score, (uint8_t)(i < 3 ? 3 * i : 0), (uint8_t)(i < 3 ? 3 * i + 2 : 8));", "fmvoices"),
    ("audio/fm_paula.c", "        key |= (uint64_t)rate8(period, lg) << RATE8;\n", "        (void)rate8;\n", "fmfeedback"),
    ("audio/fm_paula.c", "    if (fb && r8) {", "    if (fb && r8 && 0) {", "fmfeedback"),
    ("audio/fm_paula.c", "*dst++ = (int8_t)((int32_t)c >> FM_LEVEL_SHIFT);", "*dst++ = 0;", "fmfeedback"),
    ("audio/fm_paula.c", "*dst++ = (int8_t)((sum / 2) >> FM_LEVEL_SHIFT);", "*dst++ = 0;", "fmfeedback"),
    ("audio/fm_paula.c", "#define CHIP_RATE(fb, lg, matt) ((fb) && (matt) < ((lg) < 7 ? chip_matt_short[fb] : chip_matt[fb]))",
     "#define CHIP_RATE(fb, lg, matt) ((fb) >= 4 + chip_matt[0] + chip_matt_short[0] || ((fb) && (lg) < 7))", "fmfeedback"),
    ("audio/fm_paula.c", "#define CHIP_RATE(fb, lg, matt) ((fb) && (matt) < ((lg) < 7 ? chip_matt_short[fb] : chip_matt[fb]))",
     "#define CHIP_RATE(fb, lg, matt) ((fb) && (lg) < 7 + chip_matt[0] + chip_matt_short[0])", "fmfeedback"),
    ("audio/fm_paula.c", "#define CHIP_RATE(fb, lg, matt) ((fb) && (matt) < ((lg) < 7 ? chip_matt_short[fb] : chip_matt[fb]))",
     "#define CHIP_RATE(fb, lg, matt) ((fb) && ((lg) < 7 + chip_matt_short[0] || (matt) < chip_matt[fb]))", "fmfeedback"),
    ("audio/paula_out.c", "    if (queued || (int32_t)(t + early - next_due) >= 0) {", "    if (1) {", "paulaout"),
    ("audio/fm_paula.c", "o.rout = key_mean(opl, off, ksr);", "o.rout = 0 * key_mean(opl, off, ksr);", "fmpeak"),
    ("audio/fm_paula.c", "            key |= (uint64_t)kp << NOISE_KP;\n", "", "fmfeedback"),
    ("audio/fm_paula.c", "            struck |= (uint8_t)(1u << (c - FM_DRUMS - 1));\n", "", "fmdrums"),
    ("audio/fm_paula.c", "] >> FM_DRUM_LEVEL_SHIFT);", "]);", "fmdrumlevel"),
    ("audio/fm_paula.c", "#define NOISE_SPAN 354690u", "#define NOISE_SPAN 88672u", "fmfeedback"),
    ("audio/fm_paula.c", "    uint32_t ic = (cc / steps << 10) + ((cc % steps << 10) + steps / 2) / steps;",
     "    uint32_t ic = ((cc << 10) + steps / 2) / steps;", "fmfeedback"),
    ("audio/fm_paula.c", "uint16_t q = (uint16_t)(((matt + 16) >> 5) << 5);", "uint16_t q = (uint16_t)(((matt + 8) >> 4) << 4);",
     "fmlooplen"),
    ("audio/fm_paula.c", "(opl[0x20 + co] & 0x40) ? PERIOD_MIN + 3 : PERIOD_MIN", "PERIOD_MIN", "fmlooplen"),
    ("audio/fm_paula.c", "period >= 2 * PERIOD_MIN + 8 &&", "period >= 2 * PERIOD_MIN &&", "fmlooplen"),
    ("audio/fm_paula.c", "- ((m->key >> RATE8) & 0xff) + 1) > 2", "- ((m->key >> RATE8) & 0xff) + 1) != 1", "fmlooplen"),
    ("audio/fm_paula.c", "                    if (x[d] != x[c] << 1 && x[d] != x[c] << 2) continue;",
     "                    continue;", "fmoctave"),
    ("audio/fm_paula.c", "            s = ((int32_t)dst[i] * gl + (int32_t)fold_tmp[i & (n - 1)] * gh) >> 13;",
     "            s = ((int32_t)dst[i] * gl + (int32_t)fold_tmp[i & (n - 1)] * gh * 0) >> 13;", "fmoctave"),
    ("audio/fm_paula.c", "        rel = (int16_t)(oct_att[c][1] - oct_att[c][0]);\n", "        rel = 0;\n", "fmoctave"),
    ("audio/fm_paula.c", "        att = att > ADD_HEADROOM ? (uint16_t)(att - ADD_HEADROOM) : 0;   /* the composite's halving */",
     "", "fmoctave"),
    ("audio/fm_paula.c", "                newkey[c] != newkey[d] || fm_layers[c]", "                fm_layers[c]", "fmoctave"),
    ("audio/fm_paula.c", "opl[0x20 + oc] == opl[0x20 + od] && opl[0x60 + oc] == opl[0x60 + od] &&",
     "opl[0x20 + oc] == opl[0x20 + od] &&", "fmoctave"),
    ("audio/fm_paula.c", "#define MELODY 32\n", "#define MELODY 0\n", "fmselect"),
    ("audio/fm_paula.c", " || (c == top && (fm_layers[c] & started & ~newm))", "", "fmselect"),
    ("audio/fm_paula.c", "(fm_layers[c] & started & ~newm))", "(fm_layers[c] & started))", "fmselect"),
    ("audio/fm_paula.c", "#define HIT_FIELDS 3\n", "#define HIT_FIELDS 0\n", "fmhits"),
    ("audio/fm_paula.c", "#define HIT_FIELDS 3\n", "#define HIT_FIELDS 9\n", "fmhits"),
    ("audio/fm_paula.c", " && !(hit_bumped >> c & 1)) score[c] += LATE;", ") score[c] += LATE;", "fmhits"),
    ("audio/fm_paula.c", "(hit < 0 || att[c] < att[(uint8_t)hit])", "(hit < 0 || att[c] > att[(uint8_t)hit])", "fmhits"),
    ("audio/fm_paula.c", "                if (b0 & 0x20) keyed |= (uint16_t)(1u << c);\n", "", "fmselect"),
    ("audio/fm_paula.c", "pitch[c] = (uint32_t)(uint16_t)(fn * (mc < mm ? mc : mm)) << blk;", "pitch[c] = (uint32_t)(uint16_t)(fn * (mc < mm ? mc : mm));", "fmselect"),
    ("audio/fm_paula.c", "                    oct_live |= (uint16_t)(1u << c);\n", "", "fmoctave"),
    ("audio/fm_paula.c", "for (a = 0; (m & (m - 1)) && a < na; ++a) {", "for (a = 0; (m & (m - 1) & ((m & (m - 1)) - 1)) && a < na; ++a) {", "fmoctave"),
    ("audio/fm_paula.c", "#define MELODY_WIN 128\n", "#define MELODY_WIN 0\n", "fmselect"),
    ("audio/fm_paula.c", "if (top >= 0 && ((voiced >> top & 1) || (fm_layers[(uint8_t)top] & started))) score",
     "if (top >= 0) score", "fmselect"),
    ("audio/fm_paula.c", "#define LATE 32\n", "#define LATE 0\n", "fmselect"),
    ("audio/fm_paula.c", "#define START_FIELDS 2\n", "#define START_FIELDS 255\n", "fmselect"),
    ("audio/fm_paula.c", "#define FRESH 32\n", "#define FRESH 0\n", "fmselect"),
    ("audio/fm_paula.c", "#define SUB_PITCH (60u * 2097152u / 49716u)", "#define SUB_PITCH 0u", "fmselect"),
    ("audio/fm_paula.c", "r = newkey[d] ? (subg >> c & 1 ? 4 : 2) : 0;", "r = newkey[d] ? (subg >> c & 1 ? 2 : 2) : 0;", "fmselect"),
    ("audio/fm_paula.c", "(r == rank && (r == 2 || r == 4 ? pk < best_pk", "(r == rank && (0 ? pk < best_pk", "fmselect"),
    ("audio/fm_paula.c", "            o.rout = eg_coming(&o, opl, off, ksr);", "            o.rout = eg_mid(&o, opl, off, ksr);", "fmselect"),
    ("audio/fm_paula.c", "        o.rout = eg_coming(&o, opl, mo, (opl[0x20 + mo] & 0x10) ? ksv : ksv >> 2);",
     "        o.rout = eg_mid(&o, opl, mo, (opl[0x20 + mo] & 0x10) ? ksv : ksv >> 2);", "fmselect"),
    ("audio/fm_paula.c", "rhythm = FM_RHYTHM && (opl[0xbd] & 0x20), struck = 0;", "rhythm = (opl[0xbd] & 0x20) != 0, struck = 0;", "fmnorhythm"),
    ("audio/fm_paula.c", "            if (r == 1 && o == drum_op[b]) v = 0;          /* its level is the volume's */\n", "", "fmdrums"),
    ("audio/fm_paula.c", "    if (drum.fields && !--drum.fields) drum.mask = 0;", "    if (drum.fields && !--drum.fields) ++drum.fields;", "fmdrums"),
    ("audio/fm_paula.c", "        for (i = 0; i < FM_VOICES; ++i) {\n            if (voice_ch[i] == FM_DRUMS) att[FM_DRUMS] = a;\n        }", "        att[FM_DRUMS] = a;", "fmdrums"),
    ("audio/fm_paula.c", "            if (i < drum_srclen[k]) sum += drum_src[k][i] * (int32_t)drum_gain[k];", "            if (i < drum_srclen[k] && !k) sum += drum_src[k][i] * (int32_t)drum_gain[k];", "fmdrums"),
    ("audio/fm_paula.c", "#if defined(FM_EFFECT_ASM) && FM_EFFECT_FIXES\n                wsum += fx_peak_asm", "#ifdef FM_EFFECT_ASM\n                wsum += fx_peak_asm", "align"),
    ("audio/fm_paula.c", "(508u << 16) / (3u * linear_exp[0])", "(127u << 16) / (3u * linear_exp[0])", "fmdrums"),
    ("audio/fm_paula.c", "        if (pa > linear_exp[0]) boost = (pa << 8) / linear_exp[0];", "        if (pa > linear_exp[0]) boost = 256;", "fmdrums"),
    ("audio/fm_paula.c", "        att[FM_DRUMS] = DRUM_LOUD(drum.att);", "        att[FM_DRUMS] = drum.att;", "fmdrums"),
    ("audio/fm_paula.c", "        if (kit_key[j] == *key) {", "        if (0) {", "fmdrumkit"),
    ("audio/fm_paula.c", "        if (kit_drum[j] == b) {", "        if (0) {", "fmdrumkit"),
    ("audio/fm_paula.c", "    if ((opl[0xc0 + c] ^ opl[0xc0 + d]) & 0x0f) return 0;\n    for (k = 0; k < 2; ++k) {", "    for (k = 0; k < 0; ++k) {", "fmlayers"),
    ("audio/fm_paula.c", "        if (j < kit_n) continue;", "", "fmdrumkit"),
    ("audio/fm_paula.c", "        if (used + size > bytes) break;", "        if (0 && used + size > bytes) break;", "fmdrumkit"),
    ("audio/fm_paula.c", "    kit_n = 0;\n    fm_drum_misses = 0;", "    fm_drum_misses = 0;", "fmdrumkit"),
    ("audio/fm_paula.c", "        ++fm_drum_renders;\n", "", "fmdrumkit"),
    ("audio/fm_paula.c", "    fm_drum_renders = 0;\n", "", "fmdrumkit"),
    ("audio/fm_paula.c", "    return (uint16_t)(drum_render(0, DRUM_MAX, 0, p->drum) + DRUM_PAD);", "    return (uint16_t)(drum_render(0, DRUM_MAX, 0, p->drum));", "fmdrumkit"),
    ("dos.c", "        SET_AL(rt_r.ax, 0xff);\n        set_cf(0);\n        return;\n    }\n#endif\n#if RT_DOS_EMM_DEVICE && RT_DOS_EMM_INFO",
     "        SET_AL(rt_r.ax, 0);\n        set_cf(0);\n        return;\n    }\n#endif\n#if RT_DOS_EMM_DEVICE && RT_DOS_EMM_INFO",
     "files"),
    ("dos.c", "        SET_AL(rt_r.ax, 0x1a);", "        SET_AL(rt_r.ax, 0x19);", "files"),
    ("dos.c", "offsets[m - 1] + d) % 7);", "offsets[m - 1] + d + 1) % 7);", "files"),
    ("dos.c", "file_of_sft[sft] != -1) {", "file_of_sft[sft] >= 0) {", "emm"),
    ("ems.c", "        rt_r.bx = pages[rt_r.dx];\n        break;\n#endif", "        rt_r.bx = 0;\n        break;\n#endif",
     "emm"),
    ("machine.c", "    IRQ_POST_BODY(vector);\n    RT_RAISE_IRQ();\n", "    IRQ_POST_BODY(vector);\n", "biostick"),
    ("machine.c", "    while (irq_head != rt_irq_tail && rt_irq_ring[irq_head % RT_IRQ_RING] == 8) {\n        irq_take();",
     "    while (0) {\n        irq_take();", "biostick"),
    ("machine.c", "    if (irq_head != rt_irq_tail) {\n        return 0;\n    }\n    bios_tick();",
     "    if (0) {\n        return 0;\n    }\n    bios_tick();", "biostick"),
    ("machine.c", "lin((uint16_t)(load + seg), rd16(r))", "lin((uint16_t)(load + (seg >> 4)), rd16(r))", "exepack"),
    ("machine.c", "skip = head == 18 ? rd16(h + 14) : 1;", "skip = 1;", "exepack"),
    ("machine.c", "rt_r.cx = 0; rt_r.dx = 0xf000;", "rt_r.cx = 0; rt_r.dx = 0;", "exepack"),
    ("machine.c", "| (p ? 0x04 : 0) |", "| (p ? 0 : 0) |", "exepack"),
    ("ports.c", "        pit_read_high[ch] ^= 1;\n", "", "unlatched"),
    ("ports.c", "    if (pit_latch_left[ch]) {\n        --pit_latch_left[ch];\n        count = pit_latched[ch];",
     "    if (0) {\n        --pit_latch_left[ch];\n        count = pit_latched[ch];", "unlatched"),
    ("ports.c", "            return;     /* a second latch", "            ;     /* a second latch", "unlatched"),
    ("video.c", "    rt_vram_bottom = rt_vram_bottom ? rt_vram_bottom : 1;\n}\n#elif RT_DEV_VGA", "}\n#elif RT_DEV_VGA",
     "crtcplat"),
    ("video.c", "    rt_vram_bottom = rt_vram_bottom ? rt_vram_bottom : 1;\n}\n#endif\n\n/* The changed rows",
     "}\n#endif\n\n/* The changed rows", "crtcpatch"),
    ("video.c", "    if ((n || moved) && rd8(BDA_MODE) == 0x13) {", "    if (n && rd8(BDA_MODE) == 0x13) {", "crtcpatch"),
    ("video.c", "                    while (i < 8 && v[i] == h[i]) {", "                    while (0) {", "patchcmp"),
    ("video.c", "    if (dac_changed) {          /* DAC port writes reach the platform at a present */\n        dac_changed = 0;\n        plat_palette(rt_dac);\n    }",
     "", "patchcmp"),
    ("video.c", "    if (n || moved) {           /* a present that changes no group leaves the blank due */\n        rt_present_due = 0;\n    }",
     "    rt_present_due = 0;", "patchcmp"),
    ("video.c", "                        h[i] = v[i];\n", "", "patchcmp"),
    ("video.c", "#elif RT_PRESENT_PATCH_COMPARE\n    shadow_whole = 1;\n", "#elif RT_PRESENT_PATCH_COMPARE\n", "patchcmp"),
    ("video.c", "        presented_start = start;\n        plat_crtc_start(start);\n    }\n#else",
     "        plat_crtc_start(start);\n    }\n#else", "crtcpatch"),
    ("video.c", "    if (n || moved) {           /* a start change", "    if (n) {           /* a start change",
     "crtcplat"),
    ("video.c", "#define START4() 0u\nstatic uint16_t presented_start;",
     "#define START4() ((uint32_t)rt_vga_regs.start * 4u)\nstatic uint16_t presented_start;", "crtcplat"),
    ("video.c", "        presented_start = start;\n        plat_crtc_start(start);\n    }\n#elif RT_DEV_VGA",
     "        plat_crtc_start(start);\n    }\n#elif RT_DEV_VGA", "crtcplat"),
    ("machine.c", "    rt_r = regs;\n", "    (void)regs;\n", "guestcall"),
    ("machine.c", "        rt_guest[1 + k] = state[k];\n", "", "guestcall"),
    ("machine.c", "    *(volatile uint8_t *)&G_IRQ = G_IF && rt_irq_pending;\n}\n#endif\n\n#ifdef RT_RESUME",
     "}\n#endif\n\n#ifdef RT_RESUME", "guestcall"),
    ("machine.c", "    ++rt_guest_calls;\n", "", "guestcall"),
    ("machine.c", "                ++rt_irq0_runs;     /* another handler's tick", "                (void)0;     /* another handler's tick",
     "asynctable"),
]

# The main build's profile over the example: the shell's handlers in another segment than
# the parent PSP (a loader such as LOADFIX between them), so that exec tells them apart.
MAIN = {"RT_PSP_HANDLER_SEG": "0x0712", "FM_RHYTHM": "1"}
# Profile variants: (name, extra cc flags, {option: value} over the example's port_config.h,
# lines appended, whether it must compile)
POINTER = ["#define RT_POINTER_TRANSPARENT 0xfd", "#define RT_POINTER_FILL 0xfe",
           "#define RT_POINTER_X_LIMIT 0x7f", "#define RT_POINTER_Y_LIMIT 0x7f"]
# The EGA version's options over the example (the second build's profile).
EGA = {"RT_DEV_VGA": "0", "RT_DEV_EGA": "1", "RT_PRESENT_PATCH": "1"}
# The DSP's base model over the example (the third build's profile).
DSP = {"RT_DEV_DSP": "1"}
EMS_CONSTANTS = ["#define RT_EMS_PAGES 0x0040u", "#define RT_EMS_DRIVER_SEG 0xc400",
                 "#define RT_EMS_STORE_PAGES 16"]
# EMS and EMMXXXX0 over the example (the fourth build's profile).
EMS = {"RT_EMS": "1", "RT_DOS_EMM_DEVICE": "1", "FM_RHYTHM": "1", "FM_DRUM_LEVEL_SHIFT": "1"}
# An EXEPACK root over the example (the fifth build's profile).
EXEPACK = {"RT_EXEC_EXEPACK": "1"}
# Counter reads without a latch over the example (the sixth build's profile), and an OPL3's
# status port (no low bits), the BIOS INT 09h without INT 15h under the drain guard, and
# the CRTC start passed to the platform, and the asynchronous IRQ0 for the proved handler alone.
UNLATCHED = {"RT_PIT_UNLATCHED": "1", "RT_KEY_INT15": "0", "RT_ASYNC_HANDLER_TABLE": "1"}
UNLATCHED_CONSTANTS = ["#define RT_OPL_STATUS_LOW 0x00", "#define RT_CRTC_START_PLATFORM 1"]
CRTCPATCH = {"RT_PRESENT_PATCH": "1"}
CRTCPATCH_CONSTANTS = ["#define RT_CRTC_START_PLATFORM 1", "#define RT_PRESENT_PATCH_COMPARE 1"]
# The segment window's frames (RT_VRAM_WINDOW: no graphics driver) over the example.
VRAM_WINDOW = {"RT_VRAM_WINDOW": "1", "RT_VRAM_STRAY_AT": "0", "RT_PRESENT_WINDOW": "1", "RT_FRAME_MOUSE_POLL": "1",
          "RT_FRAME_DRAWN": "0", "RT_FRAME_UNFLIPPED_FIELDS": "0", "RT_PALETTE_ROWS": "0"}
# The profile (overrides, appended lines) of each test's build.
PROFILE_OF = dict([(t, (EGA, [])) for t in TESTS_EGA] + [(t, (DSP, [])) for t in TESTS_DSP] +
                  [(t, (EMS, EMS_CONSTANTS)) for t in TESTS_EMS] + [(t, (EXEPACK, [])) for t in TESTS_EXEPACK] +
                  [(t, (UNLATCHED, UNLATCHED_CONSTANTS)) for t in TESTS_UNLATCHED] +
                  [(t, (CRTCPATCH, CRTCPATCH_CONSTANTS)) for t in TESTS_CRTCPATCH] +
                  [("fmnorhythm", (DSP, []))])
VARIANTS = [
    ("example", [], {}, [], True),
    ("the main build's: the handlers' segment apart from the parent PSP", [], MAIN, [], True),
    ("example sync", ["-DPORT_SYNC"], {}, [], True),
    ("an EXEPACK root, sync", ["-DPORT_SYNC"], EXEPACK, [], True),
    ("planar, pointer, mouse poll, CRTC start", [],
     {"RT_VIDEO_PLANAR": "1", "RT_POINTER_SPRITE": "1", "RT_FRAME_MOUSE_POLL": "1",
      "RT_FRAME_CRTC_START": "1"}, POINTER, True),
    ("EMS, DSP and the other options", [],
     {"RT_EMS": "1", "RT_DOS_EMM_DEVICE": "1", "RT_DEV_DSP": "1", "RT_OPL_ADLIB": "0",
      "RT_DEV_SLAVE_PIC": "1", "RT_DOS_DISK_FREE": "1", "RT_DOS_MAKE_DIR": "1",
      "RT_DOS_WRITE_STRING": "1", "RT_INT02_IRET": "1", "RT_PIT_LATCH_ANY": "0",
      "RT_GAMEPORT_TICKED": "0", "RT_INT20_EXIT": "0", "RT_DOS_GET_DRIVE": "0",
      "RT_DOS_FREE_MEM": "0", "RT_EXEC_EXEPACK": "1", "RT_PIT_UNLATCHED": "1"},
     ["#define RT_EMS_PAGES 0x0040u", "#define RT_EMS_DRIVER_SEG 0xc400", "#define RT_PIC_MASK2 0x2c",
      "#define RT_DRIVE_FREE_CLUSTERS 0xf000"], True),
    ("the EMS model with guards and the fast INT 67h, the window present", [],
     {"RT_EMS": "1", "RT_DOS_EMM_DEVICE": "1", "RT_INT67_FAST": "1", "RT_EMS_GUARDS": "1",
      "RT_EMS_V4_CALLS": "1", "RT_KEY_WAITS": "1", "RT_OPL_CAPTURE": "1", "RT_DEV_DSP": "1",
      "RT_PRESENT_WINDOW": "1", "RT_POINTER_SPRITE": "1", "RT_FRAME_MOUSE_POLL": "1"},
     ["#define RT_EMS_PAGES 0x0040u", "#define RT_EMS_DRIVER_SEG 0xc400",
      "#define RT_EMS_STORE_PAGES 16"] + POINTER, True),
    ("the window present without the pointer", [], {"RT_PRESENT_WINDOW": "1", "RT_FRAME_MOUSE_POLL": "1"}, [],
     True),
    ("the improvements off", [],
     {"RT_DEV_VGA": "0", "RT_FRAME_DRAWN": "0", "RT_VIDEO_IO_FLUSH": "0", "RT_VIDEO_QUERIES": "0",
      "RT_IRQ_COUNTED": "0", "RT_DSP_OWED": "0", "RT_KEY_DRAIN_GUARD": "0", "RT_PUSH_FRAME_SPAN": "0",
      "RT_DOS_DEVICE_REFS": "0", "RT_DOS_STAMP_SP": "0", "RT_DOS_DOT_PATHS": "0",
      "RT_DOS_READ_WORDS": "0", "RT_DOS_FIND_DIRS": "0", "FM_EFFECT_FIXES": "0",
      "FM_STATICS_ALIGNED": "0", "RT_STATICS_ALIGNED": "0", "FILE_BUFFER_EOF_STOP": "0",
      "FILE_BUFFER_RELEASE": "0", "RT_PALETTE_ROWS": "0", "RT_DSP_BUSY_ALTERNATE": "0",
      "RT_DAC_WORD_OUT": "0", "FM_LOOP_INDEX": "0", "FM_EFFECT_ATTACK_END": "0",
      "FM_EFFECT_SHORT_FADE": "0", "SB_QUEUE": "0", "RT_DOS_STATUS_FILES": "0",
      "RT_DOS_EMM_HOLDS_SFT": "0", "RT_DOS_GET_DATE": "0", "RT_DOS_SELECT_DRIVE": "0",
      "RT_EMS_HANDLE_PAGES": "0", "RT_IRQ0_BIOS_TICK": "0", "RT_IRQ_POST_RAISES": "0"}, [], True),
    ("the base's additions off: no PIT latch, DAC ports, key reads or intercept", [],
     {"RT_PIT_LATCHES": "0", "RT_PIT_LATCH_ANY": "0", "RT_DEV_DAC": "0", "RT_KEY_READS": "0",
      "RT_KEY_INT15": "0", "RT_KEY_DRAIN_GUARD": "0", "RT_MOUSE_SET_POSITION": "0",
      "FM_RESERVE_SLOTS": "1", "FM_LEVEL_SHIFT": "5", "RT_DOS_GAME_DIR": "0", "RT_DOS_DOT_PATHS": "0",
      "RT_DOS_GET_DIR": "0", "RT_DOS_RESIZE_JOIN": "0", "RT_DOS_GET_DTA": "0", "RT_DOS_BREAK_FLAG": "0",
      "RT_EXEC_WHOLE_PAGES": "0", "RT_BIOS_DATA": "0", "RT_BIOS_CONFIG": "0", "RT_INT1A_TICKS": "0",
      "RT_KEY_DRAIN_FIRST": "0", "RT_IRQ_HOLD": "0", "RT_FAR_RETURN_REDIRECT": "0", "RT_VRAM_STRAY_AT": "0",
      "RT_VIDEO_CHAR_READ": "0", "RT_VIDEO_CURSOR_READ": "0", "RT_VIDEO_ALT_SELECT": "0", "RT_DAC_READS": "0", "RT_DAC_WORD_OUT": "0",
      "RT_KEY_IDLE": "0", "RT_KEY_WAITS": "0", "RT_MOUSE_SCALE": "0", "RT_BENCH": "0",
      "RT_DOS_CURRENT_DIR": "0", "RT_DOS_DRIVE_SDA": "0", "RT_DOS_RAW_INPUT": "0", "RT_EMS_SAVE_MAP": "0",
      "RT_DOS_EMM_INFO": "0", "RT_DAC_CHANGES": "0"},
     [], True),
    ("the older key wait: key reads without the idle loop", [], {"RT_KEY_IDLE": "0", "RT_KEY_WAITS": "0"},
     [], True),
    ("the card's DSP model, no joystick", [],
     {"RT_DEV_DSP": "1", "RT_DSP_CARD": "1", "RT_DSP_OWED": "0", "RT_DEV_GAMEPORT": "0",
      "RT_GAMEPORT_TICKED": "0", "RT_GAMEPORT_ABSENT": "1", "RT_OPL_CAPTURE": "1"}, [], True),
    ("the card's DSP model with the owed ends", [], {"RT_DEV_DSP": "1", "RT_DSP_CARD": "1"}, [], False),
    ("the proved IRQ0 handler, vectors to the DOS top, the frame bench off, a resume", ["-DRT_RESUME"],
     {"RT_ASYNC_HANDLER_TABLE": "1", "RT_GUEST_VECTOR_TOP": "1", "RT_BENCH": "0", "RT_EMS": "1",
      "RT_PIT_UNLATCHED": "1",
      "RT_EMS_GUARDS": "1", "RT_EMS_MERGED_ALIASES": "1", "RT_EMS_SAVE_MAP": "0", "RT_OVERLAYS_PLINK": "1"},
     ["#define RT_EMS_PAGES 0x0040u", "#define RT_EMS_DRIVER_SEG 0xc400", "#define RT_EMS_STORE_PAGES 16",
      "#define RT_RESUME_TAG \"TEST\"", "#define RT_RESUME_PORT_FIELDS",
      "#define RT_OVERLAY_RECORD_BYTES 18u", "#define RT_OVERLAY_RESIDENT(a) (rd8((a) + 7u) & 0x02u)"], True),
    ("the raising post without the counted ring", [], {"RT_IRQ_COUNTED": "0"}, [], False),
    ("the segment window marks with the stray site", [], {"RT_VRAM_WINDOW": "1"}, [], False),
    ("the segment window's frames: no driver, the DAC at the present, every DAC write a change, a resume",
     ["-DRT_RESUME"],
     dict(VRAM_WINDOW, RT_DAC_CHANGES="0", RT_DAC_READS="0", RT_VIDEO_QUERIES="0"),
     ["#define RT_RESUME_TAG \"TEST\"", "#define RT_RESUME_PORT_FIELDS"], True),
    ("the segment window's frames without the I/O flush, in the replay", ["-DRT_REPLAY"],
     dict(VRAM_WINDOW, RT_VIDEO_IO_FLUSH="0"), [], True),
    ("the segment window's frames with the pointer", [], dict(VRAM_WINDOW, RT_POINTER_SPRITE="1"), POINTER,
     False),
    ("the segment window's frames with the compared frame", [], dict(VRAM_WINDOW, RT_PRESENT_WINDOW="0"), [],
     False),
    ("no joystick with the gameport", [], {"RT_GAMEPORT_ABSENT": "1"}, [], False),
    ("the word to 3C8h without the DAC ports", [], {"RT_DEV_DAC": "0"}, [], False),
    ("the EGA version with the pointer, no DAC ports", [],
     dict(EGA, RT_POINTER_SPRITE="1", RT_FRAME_MOUSE_POLL="1", RT_DEV_DAC="0", RT_DAC_WORD_OUT="0",
          RT_VRAM_STRAY_AT="0"), POINTER, True),
    ("the patch present without the EGA", [], {"RT_PRESENT_PATCH": "1", "RT_POINTER_SPRITE": "1"}, POINTER, True),
    ("the EGA without the patch present", [], {"RT_DEV_VGA": "0", "RT_DEV_EGA": "1"}, [], False),
    ("the patch present with the window", [], {"RT_PRESENT_PATCH": "1", "RT_PRESENT_WINDOW": "1"}, [], False),
    ("a command tail, PLINK overlays, the short branches", [],
     {"RT_COMMAND_TAIL": "1", "RT_OVERLAYS_PLINK": "1", "RT_SHORT_BRANCHES": "1", "RT_EXEC_BUFFERED": "0"},
     [], True),
    ("the intercept without its BIOS constants", [], {"RT_KEY_INT15": "1"},
     ["#undef RT_BIOS_INT15_OFF"], False),
    ("the EMS model that copies at the map", [],
     {"RT_EMS": "1", "RT_EMS_MAP_COPY": "1", "RT_EMS_SAVE_MAP": "0", "RT_DOS_EMM_DEVICE": "1"},
     EMS_CONSTANTS, True),
    ("the frame mappings saved with the map copy", [], {"RT_EMS": "1", "RT_EMS_MAP_COPY": "1"}, EMS_CONSTANTS,
     False),
    ("the EMS model with merged aliases, word page numbers, the older DOS models", [],
     {"RT_EMS": "1", "RT_EMS_GUARDS": "1", "RT_EMS_MERGED_ALIASES": "1", "RT_EMS_SAVE_MAP": "0",
      "RT_DOS_EMM_DEVICE": "1", "RT_DOS_EMM_INFO": "0", "RT_DOS_CURRENT_DIR": "0", "RT_DOS_DOT_PATHS": "0",
      "RT_DOS_DIR_ENTRIES": "1", "RT_DOS_FIND_DIRS": "0", "RT_DOS_LOAD_OVERLAY": "1",
      "RT_DOS_FREE_OWNED": "1", "RT_DOS_DRIVE_SDA": "0", "RT_DOS_RAW_INPUT": "0"},
     ["#define RT_EMS_PAGES 0x03a4u", "#define RT_EMS_DRIVER_SEG 0xc400", "#define RT_EMS_STORE_PAGES 16"],
     True),
    ("merged aliases without the guards", [], {"RT_EMS": "1", "RT_EMS_MERGED_ALIASES": "1"}, EMS_CONSTANTS,
     False),
    ("more than 256 EMS pages in byte page numbers", [], {"RT_EMS": "1"},
     ["#define RT_EMS_PAGES 0x0101u", "#define RT_EMS_DRIVER_SEG 0xc400"], False),
    ("the directory entries with the found directories", [], {"RT_DOS_DIR_ENTRIES": "1"}, [], False),
    ("dot paths without the current directory", [], {"RT_DOS_CURRENT_DIR": "0"}, [], False),
    ("an option against its dependency", [], {"RT_PIT_LATCHES": "0"}, [], False),
    ("counter reads without a latch, no latches, sync", ["-DPORT_SYNC"],
     {"RT_PIT_LATCHES": "0", "RT_PIT_LATCH_ANY": "0", "RT_PIT_UNLATCHED": "1"}, [], True),
    ("a path option without the game directory", [], {"RT_DOS_GAME_DIR": "0"}, [], False),
    ("no devices", [],
     {"RT_DEV_KBC": "0", "RT_IRQ1_GUEST": "0", "RT_DEV_PORT61": "0", "RT_DEV_GAMEPORT": "0",
      "RT_GAMEPORT_TICKED": "0", "RT_DEV_OPL_TIMERS": "0"}, [], True),
    ("a missing option name", [], {"RT_GAMEPORT_TICKED": None}, [], False),
    ("a missing reference machine constant: the handlers' segment", [], {"RT_PSP_HANDLER_SEG": None}, [], False),
    ("an option without its constant", [], {"RT_EMS": "1"}, [], False),
    ("the CRTC start to the platform, sync", ["-DPORT_SYNC"], {}, ["#define RT_CRTC_START_PLATFORM 1"], True),
    ("the CRTC start to the platform with the patch present, sync", ["-DPORT_SYNC"], {"RT_PRESENT_PATCH": "1"},
     ["#define RT_CRTC_START_PLATFORM 1"], True),
    ("the patch compare without the patch present", [], {}, ["#define RT_PRESENT_PATCH_COMPARE 1"], False),
    ("the patch compare with the pointer sprite", [], {"RT_PRESENT_PATCH": "1", "RT_POINTER_SPRITE": "1"},
     POINTER + ["#define RT_PRESENT_PATCH_COMPARE 1"], False),
    ("the CRTC start to the platform with the planar VGA", [], {"RT_VIDEO_PLANAR": "1"},
     ["#define RT_CRTC_START_PLATFORM 1"], False),
]


def run(cmd: list[str], **kw) -> subprocess.CompletedProcess:
    return subprocess.run(["nice", "-n", "10"] + cmd, capture_output=True, text=True, **kw)


def port_config(overrides: dict, extra: list[str], tree: Path = TREE) -> str:
    text = (tree / "example-port/port_config.h").read_text()
    for name, value in overrides.items():
        pat = re.compile(rf"^#define {name} \S+.*$", re.M)
        assert len(pat.findall(text)) == 1, name
        text = pat.sub("" if value is None else f"#define {name} {value}", text)
    if extra:
        text = text.replace("\n#endif\n", "\n" + "\n".join(extra) + "\n#endif\n")
    return text


def compile_variant(work: Path, variant) -> str | None:
    name, flags, overrides, extra, ok = variant
    port = work / ("variant-" + re.sub(r"\W+", "-", name))
    shutil.copytree(TREE / "example-port", port)
    (port / "port_config.h").write_text(port_config(overrides, extra))
    errors = []
    for c in sorted(TREE.glob("*.c")) + [TREE / "audio/fm_paula.c", TREE / "audio/paula_out.c", TREE / "audio/file_buffer.c"]:
        r = run([CC] + CFLAGS + flags + ["-fsyntax-only", f"-I{port}", f"-I{TREE}", f"-I{TREE / 'audio'}",
                 str(c)])
        if r.returncode:
            errors.append(f"{c.name}: {r.stderr.strip().splitlines()[0] if r.stderr.strip() else 'failed'}")
    if ok and errors:
        return f"profile {name}: does not compile: {errors[0]}"
    if not ok and not errors:
        return f"profile {name}: compiled, but must fail"
    return None


def build(tree: Path, out: Path, port: Path | None = None) -> str | None:
    r = run([CC] + CFLAGS + [f"-I{port or tree / 'example-port'}", f"-I{tree}", f"-I{tree / 'audio'}"] +
            [str(c) for c in sorted(tree.glob("*.c"))] + [str(tree / "audio/fm_paula.c"), str(tree / "audio/paula_out.c"),
                                                          str(tree / "audio/file_buffer.c"), str(HARNESS),
                                                          "-o", str(out)])
    return None if r.returncode == 0 else r.stderr


ALIGNED_DECL = re.compile(r"^(?:RT|FM)_ALIGNED\s+((?:[^;={}]|\{[^}]*\})*?)(?:=[^;]*)?;", re.M)


def aligned_names(src: str) -> list[str]:
    """The objects a source declares RT_ALIGNED or FM_ALIGNED (each declarator of the line)."""
    out = []
    for m in ALIGNED_DECL.finditer(src):
        for part in re.sub(r"\{[^}]*\}", "", m.group(1)).split(","):
            n = re.search(r"(\w+)\s*(?:\[[^\]]*\]\s*)*$", part.replace("*", " ").strip())
            if n:
                out.append(n.group(1))
    return out


# align compiles each source in the example and these variants of it (the statics of
# options the example leaves off: the EMS models), and checks each name where it exists.
ALIGN_PROFILES = [
    ({}, []),
    ({"RT_EMS": "1", "RT_EMS_GUARDS": "1", "RT_EMS_V4_CALLS": "1", "RT_DEV_DSP": "1", "FM_RHYTHM": "1"},
     EMS_CONSTANTS),
    ({"RT_EMS": "1", "RT_EMS_MAP_COPY": "1", "RT_EMS_SAVE_MAP": "0"}, EMS_CONSTANTS),
    ({"RT_EMS": "1", "RT_EMS_GUARDS": "1", "RT_EMS_MERGED_ALIASES": "1"}, EMS_CONSTANTS),
    (dict(EGA, RT_POINTER_SPRITE="1"), POINTER),
    ({"RT_PRESENT_PATCH": "1"}, ["#define RT_CRTC_START_PLATFORM 1", "#define RT_PRESENT_PATCH_COMPARE 1"]),
]


def check_align(tree: Path, work: Path) -> str | None:
    """align: the RT_ALIGNED statics long-aligned in the example port's m68k objects, which
    compile with -Wall -Wextra -Werror as a port's Amiga build does."""
    if not Path(M68K_CC).is_file():
        return None
    bad = []
    ports = []
    for k, (overrides, extra) in enumerate(ALIGN_PROFILES):
        port = work / f"align-{tree.name}-port{k}"
        if not port.exists():
            shutil.copytree(tree / "example-port", port)
            (port / "port_config.h").write_text(port_config(overrides, extra, tree))
        ports.append(port)
    for c in sorted(tree.glob("*.c")) + sorted(tree.glob("audio/*.c")):
        names = aligned_names(c.read_text())
        if not names:
            continue
        aligns = {}
        for k, port in enumerate(ports):
            o = work / f"align-{tree.name}-{c.stem}-{k}.o"
            r = run([M68K_CC, "-m68020", "-O2", "-ffreestanding", "-nostdlib", "-fdata-sections",
                     "-Wall", "-Wextra", "-Werror", "-c",
                     f"-I{port}", f"-I{tree}", f"-I{tree / 'audio'}", str(c), "-o", str(o)])
            if r.returncode:
                return f"align: {c.name} does not compile for the 68020: {r.stderr.strip().splitlines()[0]}"
            h = run([M68K_OBJDUMP, "-h", str(o)]).stdout
            for n, size, a in re.findall(r"^\s*\d+\s+\.(?:bss|data|rodata)\.(\S+)\s+([0-9a-f]+)\s.*\s2\*\*(\d+)\s*$",
                                         h, re.M):
                aligns[n] = min(int(a), aligns.get(n, 99))
                if (c.parent.name == "audio" and int(size, 16) >= 4 and int(size, 16) % 2 == 0
                        and int(a) < 2 and n not in names):
                    names.append(n)     # audio data of 4 bytes or more, even-sized: FM_ALIGNED
                    #                     (a link audit flags any such object at an address 2 mod 4)
        for n in names:
            if n not in aligns:
                bad.append(f"{c.name} {n}: no section")
            elif aligns[n] < 2:
                bad.append(f"{c.name} {n}: aligned to {2 ** int(aligns[n])}")
    for fixes in ("1", "0"):        # FM_EFFECT_ASM: fm_paula.c compiles, and calls only what
        #                             fm_effect_run.s defines under the same FM_EFFECT_FIXES
        port = work / f"align-{tree.name}-asm{fixes}"
        if not port.exists():
            shutil.copytree(tree / "example-port", port)
            (port / "port_config.h").write_text(port_config({"FM_EFFECT_FIXES": fixes}, [], tree))
        o = work / f"align-{tree.name}-fm_paula-asm{fixes}.o"
        r = run([M68K_CC, "-m68020", "-O2", "-ffreestanding", "-nostdlib", "-DFM_EFFECT_ASM",
                 "-Wall", "-Wextra", "-Werror", "-c", f"-I{port}", f"-I{tree}", f"-I{tree / 'audio'}",
                 str(tree / "audio/fm_paula.c"), "-o", str(o)])
        if r.returncode:
            return (f"align: fm_paula.c with FM_EFFECT_ASM and FM_EFFECT_FIXES {fixes} does not compile: "
                    f"{r.stderr.strip().splitlines()[0]}")
        defined, skip = set(), []
        for line in (tree / "audio/fm_effect_run.s").read_text().splitlines():
            w = line.split()
            if w[:1] == ["ifmacrod"] and w[1] == "FM_EFFECT_FIXES":
                skip.append([fixes != "1"])
            elif w[:1] and w[0].startswith("if"):
                skip.append(None)       # any other condition: both arms kept
            elif w[:1] == ["endif"] and skip:
                skip.pop()
            elif w[:1] == ["else"] and skip and skip[-1] is not None:
                skip[-1] = [not skip[-1][0]]
            elif w[:1] == ["xdef"] and not any(k and k[0] for k in skip):
                defined.add(w[1])
        und = re.findall(r"\*UND\*\s+\S+\s+(\S+)$", run([M68K_OBJDUMP, "-t", str(o)]).stdout, re.M)
        missing = sorted(n for n in und if n.endswith("_asm") and n not in defined)
        if missing:
            bad.append(f"fm_paula.c with FM_EFFECT_ASM and FM_EFFECT_FIXES {fixes} calls "
                       f"{', '.join(missing)}, which fm_effect_run.s does not define")
    return f"align: {'; '.join(bad)}" if bad else None


def run_test(binary: Path, name: str, work: Path) -> subprocess.CompletedProcess:
    game = Path(tempfile.mkdtemp(prefix=f"game-{name}-", dir=work))
    return run([str(binary), name], cwd=game, timeout=60)


def plant(work: Path, k: int, p) -> str | None:
    file, old, new, test = p
    tree = work / f"plant{k}"
    shutil.copytree(TREE, tree)
    src = (tree / file).read_text()
    if src.count(old) != 1:
        return f"plant {k} ({file}): the text to replace occurs {src.count(old)} times"
    (tree / file).write_text(src.replace(old, new))
    if test == "align":
        if not Path(M68K_CC).is_file():
            return None
        return None if check_align(tree, work) else f"plant {k} ({file}, {test}): not caught"
    binary = tree / "t"
    port = work / f"plant{k}-profile-port"
    shutil.copytree(tree / "example-port", port)
    (port / "port_config.h").write_text(port_config(*PROFILE_OF.get(test, (MAIN, [])), tree))
    err = build(tree, binary, port)
    if err:
        return f"plant {k} ({file}, {test}): does not build: {err.strip().splitlines()[0]}"
    r = run_test(binary, test, work)
    if r.returncode == 0:
        return f"plant {k} ({file}, {test}): not caught"
    return None


def test_drum_kit_tool(work: Path, port: Path) -> str | None:
    """tools/fm-drum-kit: a trace's drum sounds (a tom at two pitches two of them) as a header
    whose table fm_drum_kit keeps whole in NAME_BYTES."""
    rows = [(0x01, 0x20), (0x30, 0x01), (0x33, 0x01), (0x31, 0x01), (0x34, 0x01), (0x50, 0x3f),
            (0x60, 0xf6), (0x61, 0xf6), (0x63, 0xf6), (0x64, 0xf6), (0x70, 0x48), (0x71, 0x48),
            (0x73, 0x48), (0x74, 0x48), (0x32, 0x01), (0x72, 0xf6), (0x92, 0x48), (0xc6, 0x01),
            (0xa6, 0x50), (0xb6, 0x05), (0xa7, 0x00), (0xb7, 0x0a), (0xa8, 0x00), (0xb8, 0x0a),
            (0xbd, 0x20), (0xbd, 0x31), (0xbd, 0x20), (0xbd, 0x24), (0xbd, 0x20), (0xb8, 0x0e),
            (0xbd, 0x24), (0xbd, 0x20)]
    trace = work / "opl.csv"
    trace.write_text("ms,reg,value\n" + "".join(f"{100 * i:.3f},0x{r:02x},0x{v:02x}\n" for i, (r, v) in enumerate(rows)))
    header = work / "kit.h"
    r = run([str(TREE / "tools/fm-drum-kit"), "-c", str(port), "-n", "kit", "-o", str(header), str(trace)])
    if r.returncode:
        return f"fm-drum-kit failed: {r.stderr.strip()}"
    if "#define kit_COUNT 4\n" not in header.read_text():
        return f"fm-drum-kit: want 4 drum sounds (hi-hat, bass drum, a tom at two pitches): {r.stderr.strip()}"
    check = work / "kit_check.c"
    check.write_text('#include <stdio.h>\n#include "fm_paula.h"\n#include "kit.h"\n'
                     "static int8_t pool[FM_POOL_BYTES], store[kit_BYTES];\n"
                     "int main(void) { fm_init(pool, sizeof pool);\n"
                     "  return fm_drum_kit(kit, kit_COUNT, store, sizeof store) != kit_COUNT; }\n")
    r = run([CC, "-std=c99", "-Wall", "-Werror", f"-I{port}", f"-I{TREE}", f"-I{TREE / 'audio'}", f"-I{work}",
             str(check), str(TREE / "audio/fm_paula.c"), "-o", str(work / "kit_check")])
    if r.returncode:
        return f"the kit header does not build: {r.stderr.strip()}"
    if run([str(work / "kit_check")]).returncode:
        return "fm_drum_kit does not keep the whole kit in kit_BYTES"
    print("fm-drum-kit: a trace's drum sounds as a table fm_drum_kit keeps whole")
    return None


def test_render_tool(work: Path, port: Path) -> str | None:
    """tools/fm-render: a note's trace rendered through the shared backend starts at its key-on's
    tick + 1.5 fields and ends after its key-off; as the ports' own backends (-l N) at its tick +
    N ticks; and from an audio directory without paula_out.c."""
    import wave
    rows = [(0, 0x01, 0x20), (0, 0x20, 0x21), (0, 0x23, 0x21), (0, 0x40, 0x3f), (0, 0x43, 0x00),
            (0, 0x60, 0xf0), (0, 0x63, 0xf0), (0, 0x80, 0x0f), (0, 0x83, 0x0f), (0, 0xc0, 0x00),
            (0, 0xa0, 0x41), (300, 0xb0, 0x32), (700, 0xb0, 0x12), (1200, 0xbd, 0x00)]
    trace = work / "note.csv"
    trace.write_text("ms,reg,value\n" + "".join(f"{ms:.3f},0x{r:02x},0x{v:02x}\n" for ms, r, v in rows))

    def onset(wav: Path) -> tuple[float, float]:
        with wave.open(str(wav)) as f:
            rate, data = f.getframerate(), f.readframes(f.getnframes())
        x = [abs(int.from_bytes(data[i:i + 2], "little", signed=True)) for i in range(0, len(data), 2)]
        loud = [i for i, a in enumerate(x) if a > 1000]
        return (loud[0] / rate, loud[-1] / rate) if loud else (-1.0, -1.0)

    tool = str(TREE / "tools/fm-render")
    old = work / "old-audio"
    old.mkdir()
    for f in ("fm_paula.c", "fm_paula.h"):
        shutil.copy(TREE / "audio" / f, old / f)
    cases = [("paula_out", [], 0.300 + 1.5 * 0.020032, "on time 1,"),
             ("legacy 3", ["-l", "3"], 0.300 + 0.030, "restarts 1 (1 armed"),
             ("no paula_out.c", ["-a", str(old)], 0.300, "legacy -1")]
    for name, extra, want, stats in cases:
        wav = work / "note.wav"
        r = run([tool, "-c", str(port), "-t", "100", *extra, "-o", str(wav), str(trace)])
        if r.returncode:
            return f"fm-render ({name}) failed: {r.stderr.strip()}"
        if stats not in r.stdout:
            return f"fm-render ({name}): want '{stats}' in: {r.stdout.strip()}"
        first, last = onset(wav)
        if abs(first - want) > 0.012:
            return f"fm-render ({name}): the note starts at {first:.3f} s, want {want:.3f} s"
        if not 0.700 < last < 0.900:
            return f"fm-render ({name}): the note ends at {last:.3f} s, want after its key-off at 0.700 s"
    print("fm-render: a note through the shared backend, as the ports' own did, and an older re-hoster")
    return None


NUKED = Path(os.environ.get("NUKED_OPL_DIR", TREE.parents[1] / "tmp/build/dosbox-x/src/hardware"))


def check_trace(path: Path, mult: int = 0x21, bd: int = 0x00) -> None:
    """A held note and a unison pair whose carriers' levels move, for fm-check: `mult` the
    operators' 20h-35h, `bd` the BDh written first."""
    rows = [(0, 0x01, 0x20), (0, 0xbd, bd)]
    for c, fnum in ((0, 0x141), (1, 0x142), (2, 0x1c0)):
        m = (c // 3) * 8 + c % 3
        rows += [(0, 0x20 + m, mult), (0, 0x23 + m, mult), (0, 0x40 + m, 0x10), (0, 0x43 + m, 0x10),
                 (0, 0x60 + m, 0xf0), (0, 0x63 + m, 0xf0), (0, 0x80 + m, 0x0f), (0, 0x83 + m, 0x0f),
                 (0, 0xc0 + c, 0x00), (0, 0xa0 + c, fnum & 0xff)]
    # the carriers' levels move 2.25 dB every two fields, up and down, so a stale volume shows
    rows += [(300 + 40 * k, 0x43 + m, 0x08 + 3 * (7 - abs(k % 14 - 7))) for k in range(45) for m in (0, 1, 2)]
    rows.sort(key=lambda w: w[0])
    rows += [(200, 0xb0, 0x31 | 0x20), (200, 0xb1, 0x31 | 0x20), (200, 0xb2, 0x31 | 0x20),
             (2200, 0xb0, 0x11), (2200, 0xb1, 0x11), (2200, 0xb2, 0x11), (2600, 0xbd, 0x00)]
    rows.sort(key=lambda w: w[0])
    path.write_text("ms,reg,value\n" + "".join(f"{ms:.3f},0x{r:02x},0x{v:02x}\n" for ms, r, v in rows))


def low_note_trace(path: Path) -> None:
    """A low note (98 Hz) whose modulator, at half the carrier's rate, decays through the whole
    note: its timbre moves under every pitch check while the chip's period stays exact."""
    rows = [(0, 0x01, 0x20), (0, 0x20, 0x10), (0, 0x23, 0x31), (0, 0x40, 0x46), (0, 0x43, 0x17),
            (0, 0x60, 0xe5), (0, 0x63, 0xe2), (0, 0x80, 0xf5), (0, 0x83, 0x62), (0, 0xe0, 0x01),
            (0, 0xe3, 0x01), (0, 0xc0, 0x00), (0, 0xa0, 0x05), (200, 0xb0, 0x2a), (1400, 0xb0, 0x0a)]
    path.write_text("ms,reg,value\n" + "".join(f"{ms:.3f},0x{r:02x},0x{v:02x}\n" for ms, r, v in rows))


def test_check_tool(work: Path, port: Path) -> str | None:
    """tools/fm-check (with Nuked OPL, skipped without it): a held note and a unison pair pass
    level and pitch, with deep tremolo and vibrato too (pitch still checked), and a low note
    under a decaying modulator (the chip's exact period); a planted level or pitch fault fails."""
    if not (NUKED / "nukedopl.cpp").is_file():
        print(f"fm-check: skipped, no Nuked OPL at {NUKED} (NUKED_OPL_DIR)")
        return None
    trace = work / "check.csv"
    check_trace(trace)
    tool = str(TREE / "tools/fm-check")
    r = run([tool, "-c", str(port), "-k", str(NUKED), str(trace), str(work / "check.wav")])
    if r.returncode or " ok" not in r.stdout:
        return f"fm-check fails a held note and a unison pair: {r.stdout.strip()} {r.stderr.strip()}"
    lfo = work / "check-lfo.csv"
    check_trace(lfo, 0xe1, 0x80)
    r = run([tool, "-c", str(port), "-k", str(NUKED), str(lfo), str(work / "check.wav")])
    if r.returncode or " ok" not in r.stdout or "pitch 0/0" in r.stdout:
        return f"fm-check fails or skips pitch on notes with deep tremolo and vibrato: {r.stdout.strip()} {r.stderr.strip()}"
    low = work / "check-low.csv"
    low_note_trace(low)
    r = run([tool, "-c", str(port), "-k", str(NUKED), str(low), str(work / "check.wav")])
    if r.returncode or " ok" not in r.stdout or "pitch 0/0" in r.stdout:
        return f"fm-check fails or skips pitch on a low note under a decaying modulator: {r.stdout.strip()} {r.stderr.strip()}"
    for fault in ("level", "pitch"):
        r = run([tool, "-c", str(port), "-k", str(NUKED), str(trace), str(work / "check.wav"), "--sabotage", fault])
        if r.returncode == 0:
            return f"fm-check misses a planted {fault} fault: {r.stdout.strip()}"
    print("fm-check: a held note, a unison pair and a low note under a decaying modulator against Nuked OPL, "
          "planted level and pitch faults caught")
    return None


def main(argv: list[str]) -> int:
    sabotage, keep = "--sabotage" in argv, "--keep" in argv
    work = Path(tempfile.mkdtemp(prefix="dos-runtime-test-"))
    failed = []
    try:
        binary = work / "t"
        main_port = work / "main-port"
        shutil.copytree(TREE / "example-port", main_port)
        (main_port / "port_config.h").write_text(port_config(MAIN, []))
        err = build(TREE, binary, main_port)
        if err:
            print(err)
            return 1
        listed = run([str(binary)]).stdout.split()
        if tuple(listed) != TESTS:
            failed.append(f"the harness lists {listed}, the script {list(TESTS)}")
        err = test_drum_kit_tool(work, main_port)
        if err:
            failed.append(err)
        err = test_render_tool(work, main_port)
        if err:
            failed.append(err)
        err = test_check_tool(work, main_port)
        if err:
            failed.append(err)
        ega_port = work / "ega-port"
        shutil.copytree(TREE / "example-port", ega_port)
        (ega_port / "port_config.h").write_text(port_config(EGA, []))
        ega_binary = work / "t-ega"
        err = build(TREE, ega_binary, ega_port)
        if err:
            print(err)
            return 1
        listed = run([str(ega_binary)]).stdout.split()
        if tuple(listed) != TESTS + TESTS_EGA:
            failed.append(f"the EGA build lists {listed}, the script {list(TESTS + TESTS_EGA)}")
        dsp_port = work / "dsp-port"
        shutil.copytree(TREE / "example-port", dsp_port)
        (dsp_port / "port_config.h").write_text(port_config(DSP, []))
        dsp_binary = work / "t-dsp"
        err = build(TREE, dsp_binary, dsp_port)
        if err:
            print(err)
            return 1
        listed = run([str(dsp_binary)]).stdout.split()
        if tuple(listed) != TESTS + TESTS_DSP:
            failed.append(f"the DSP build lists {listed}, the script {list(TESTS + TESTS_DSP)}")
        ems_port = work / "ems-port"
        shutil.copytree(TREE / "example-port", ems_port)
        (ems_port / "port_config.h").write_text(port_config(EMS, EMS_CONSTANTS))
        ems_binary = work / "t-ems"
        err = build(TREE, ems_binary, ems_port)
        if err:
            print(err)
            return 1
        listed = run([str(ems_binary)]).stdout.split()
        if tuple(listed) != TESTS + TESTS_EMS:
            failed.append(f"the EMS build lists {listed}, the script {list(TESTS + TESTS_EMS)}")
        exepack_port = work / "exepack-port"
        shutil.copytree(TREE / "example-port", exepack_port)
        (exepack_port / "port_config.h").write_text(port_config(EXEPACK, []))
        exepack_binary = work / "t-exepack"
        err = build(TREE, exepack_binary, exepack_port)
        if err:
            print(err)
            return 1
        listed = run([str(exepack_binary)]).stdout.split()
        if tuple(listed) != TESTS + TESTS_EXEPACK:
            failed.append(f"the EXEPACK build lists {listed}, the script {list(TESTS + TESTS_EXEPACK)}")
        unlatched_port = work / "unlatched-port"
        shutil.copytree(TREE / "example-port", unlatched_port)
        (unlatched_port / "port_config.h").write_text(port_config(UNLATCHED, UNLATCHED_CONSTANTS))
        unlatched_binary = work / "t-unlatched"
        err = build(TREE, unlatched_binary, unlatched_port)
        if err:
            print(err)
            return 1
        listed = run([str(unlatched_binary)]).stdout.split()
        if tuple(listed) != TESTS + TESTS_UNLATCHED:
            failed.append(f"the unlatched build lists {listed}, the script {list(TESTS + TESTS_UNLATCHED)}")
        crtcpatch_port = work / "crtcpatch-port"
        shutil.copytree(TREE / "example-port", crtcpatch_port)
        (crtcpatch_port / "port_config.h").write_text(port_config(CRTCPATCH, CRTCPATCH_CONSTANTS))
        crtcpatch_binary = work / "t-crtcpatch"
        err = build(TREE, crtcpatch_binary, crtcpatch_port)
        if err:
            print(err)
            return 1
        listed = run([str(crtcpatch_binary)]).stdout.split()
        if tuple(listed) != TESTS + TESTS_CRTCPATCH:
            failed.append(f"the CRTC-patch build lists {listed}, the script {list(TESTS + TESTS_CRTCPATCH)}")

        def binary_of(n: str) -> Path:
            return (ega_binary if n in TESTS_EGA else dsp_binary if n in TESTS_DSP or n == "fmnorhythm"
                    else ems_binary if n in TESTS_EMS else exepack_binary if n in TESTS_EXEPACK
                    else unlatched_binary if n in TESTS_UNLATCHED
                    else crtcpatch_binary if n in TESTS_CRTCPATCH else binary)
        with ThreadPoolExecutor(JOBS) as pool:
            results = list(pool.map(lambda n: (n, run_test(binary_of(n), n, work)),
                                    TESTS + TESTS_EGA + TESTS_DSP + TESTS_EMS + TESTS_EXEPACK +
                                    TESTS_UNLATCHED + TESTS_CRTCPATCH))
            for name, r in results:
                if r.returncode:
                    failed.append(f"{name}: {(r.stdout + r.stderr).strip()}")
                else:
                    print(r.stdout.strip())
            msg = check_align(TREE, work)
            if msg:
                failed.append(msg)
            else:
                print("align: the RT_ALIGNED and FM_ALIGNED statics long-aligned" if Path(M68K_CC).is_file()
                      else "align: skipped (no m68k cross compiler)")
            for msg in pool.map(lambda v: compile_variant(work, v), VARIANTS):
                if msg:
                    failed.append(msg)
            print(f"profiles: {len(VARIANTS)} variants compiled or refused as they must")
            if sabotage:
                caught = list(pool.map(lambda kp: plant(work, *kp), enumerate(PLANTS)))
                failed += [m for m in caught if m]
                print(f"plants: {sum(m is None for m in caught)} of {len(PLANTS)} caught")
    finally:
        if keep:
            print(f"kept {work}")
        else:
            shutil.rmtree(work, ignore_errors=True)
    for f in failed:
        print("FAIL", f)
    print(f"DOS runtime tests: {'FAILED' if failed else 'passed'}")
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
