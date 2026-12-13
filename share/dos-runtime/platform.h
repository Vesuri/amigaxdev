/* Platform services the runtime needs: the game's files and their directory, the timer,
 * the mouse, the display of the 320x200 frame (changed rectangles, DAC), a log line and
 * exit. Implemented by each port's platform layers (its host harness and the Amiga). Parts
 * are needed only with the option that calls them (port.h). */
#ifndef RT_PLATFORM_H
#define RT_PLATFORM_H

#include <stdint.h>
#include "port.h"

/* Native runtime storage; allocation failure returns null. */
void *plat_alloc(uint32_t bytes);
void plat_free(void *memory);

/* path: game-relative, upper case, '/' separated ("DIR/NAME.EXT"). mode 0 read,
 * 1 write, 2 read/write (existing file). < 0 if missing. */
int32_t plat_open(const char *path, int32_t mode);
/* New empty file (an existing one is truncated), open read/write; < 0 on error. */
int32_t plat_create(const char *path);
int32_t plat_read(int32_t handle, void *buffer, uint32_t length);
/* Bytes written, < 0 on error; length 0 truncates the file at the position. */
int32_t plat_write(int32_t handle, const void *buffer, uint32_t length);
/* < 0 if missing. */
int32_t plat_delete(const char *path);
/* RT_DOS_MAKE_DIR: a new directory `path` (game-relative): 0, or < 0 if it cannot be made. */
int32_t plat_make_dir(const char *path);
/* whence 0 start, 1 current, 2 end; returns the new position, < 0 on error */
int32_t plat_seek(int32_t handle, int32_t offset, int32_t whence);
void plat_close(int32_t handle);
/* DOS caches the local calendar at startup: year:16, month:8, day:8. */
uint32_t plat_calendar_date(void);
/* Retain this explicit DOS timestamp when the open file is closed. */
void plat_file_stamp(int32_t handle, uint32_t dos_time, uint32_t dos_date);
/* The names of the files and subdirectories in directory `dir` (game-relative as
 * above, "" the game directory), up to 12 chars each, case as stored (with
 * RT_DOS_DIR_ENTRIES a directory's followed by '/'), NUL-terminated and packed, in
 * one directory pass: the bytes they need (0 for none or a missing directory); only
 * names that fit completely are written to buffer[size]. */
int32_t plat_dir_names(const char *dir, char *buffer, uint32_t size);
/* Metadata of file or directory `path` (local calendar, DOS packed time/date;
 * with RT_DOS_FIND_DIRS attr 20h a file, 10h a directory with size 0); < 0 if it
 * is missing (with RT_DOS_DIR_ENTRIES: 0 a file, 1 a directory). */
#if RT_DOS_FIND_DIRS
struct plat_file_info { uint32_t size; uint16_t dos_time, dos_date; uint8_t attr; };
#else
struct plat_file_info { uint32_t size; uint16_t dos_time, dos_date; };
#endif
int32_t plat_file_info(const char *path, struct plat_file_info *info);
/* PIT channel 0 now fires every `divisor` input clocks (1..65536, 1193182 Hz):
 * per period the platform posts vector 08h (runtime.h rt_irq_ring). */
void plat_timer_rate(uint32_t divisor);
/* PIT channel `ch`'s counter now (1193182 Hz down from rt_pit_divisor, mode 3
 * counts by two: the value a latch command captures). */
uint16_t plat_pit_count(uint32_t ch);
/* VGA input status (port 3DAh): bit 3 in the vertical retrace, bit 0 in any
 * blanking, as the beam stands now. */
uint8_t plat_vga_status(void);
/* Sound Blaster DSP status read (port 22Ch write status, 22Eh data status):
 * `value` is the DSP model's answer (ports.c); the platform may report the
 * device still busy (22Ch bit 7 set) or its data not yet there (22Eh bit 7
 * clear), as the reference DSP's timing does. Returns the byte read. */
uint8_t plat_dsp_status(uint32_t port, uint32_t value);   /* also the OPL status 228h (RT_DEV_OPL_TIMERS) */
#if RT_DSP_CARD
/* Sound Blaster block (RT_DSP_CARD): `length` 8-bit unsigned mono samples at guest linear
 * `linear` (guest RAM order, runtime.h rd8) played at `rate` Hz; when the last has played
 * the platform posts IRQ 7 (runtime.h rt_irq7_tail). It replaces the block before it:
 * returns 1 if that block's end was dropped unposted (still playing or paused), 0 if it was
 * posted or there was none. */
uint32_t plat_sb_block(uint32_t linear, uint32_t length, uint32_t rate);
/* DSP D0h (1) and D4h (0): the playing block paused and continued. */
void plat_sb_pause(uint32_t paused);
/* DSP F2h: the platform posts IRQ 7 (runtime.h rt_irq7_tail). */
void plat_sb_irq(void);
#else
/* Sound Blaster block: `length` 8-bit unsigned mono samples at guest linear
 * `linear` (guest RAM order, runtime.h rd8) played at `rate` Hz; when the last
 * has played the platform posts vector 0Fh (IRQ 7, rt_irq_ring). */
void plat_sb_block(uint32_t linear, uint32_t length, uint32_t rate);
/* The playing block halted (DSP D0h, DOSBox-X sblaster.cpp: MODE_DMA_PAUSE,
 * its end event removed): no IRQ 7 for it. */
void plat_sb_halt(void);
#endif
/* RT_GAMEPORT_TICKED: 201h read number `read` (ports.c, rt_joystick_tick_read) is about to
 * be answered. A validation run posts IRQ0 here (rt_irq_post(8), RT_RAISE_IRQ) at the read
 * the reference took it in, so the game's next poll point delivers it, and sets the next
 * rt_joystick_tick_read; a free run leaves rt_joystick_tick_read 0. */
void plat_joystick_tick(uint32_t read);
/* Mouse counts since the last call (right and down positive) and the
 * buttons held (bit 0 left, 1 right, 2 middle). */
uint32_t plat_mouse(int32_t *dx, int32_t *dy);
/* Publish rectangles of the 320x200 chunky frame (pixels, ends exclusive, x0
 * and x1 multiples of 32); the rest of the frame is unchanged. The platform
 * may queue the completed image for its next safe display handoff. */
struct plat_rect { uint16_t x0, y0, x1, y1; };
#if RT_PRESENT_PATCH
/* RT_PRESENT_PATCH: the frame is the view, guest memory from A0000h as the runtime holds
 * it (runtime.h, byte-reversed: pixel i at view[-1 - i], view long-aligned), except in the
 * patch's box (none if patch is 0; x0 and x1 multiples of 32), whose pixels are
 * patch->pixels in guest order, x1 - x0 a row, 32 readable bytes after them (the masked
 * pointer, pointer.c). Both hold only until the call returns: the view then runs on. */
struct plat_patch { uint16_t x0, y0, x1, y1; const uint8_t *pixels; };
void plat_present(const uint8_t *view, const struct plat_rect *rects, int32_t n, const struct plat_patch *patch);
#else
void plat_present(const uint8_t *frame, const struct plat_rect *rects, int32_t n);
#endif
#if RT_CRTC_START_PLATFORM
/* RT_CRTC_START_PLATFORM: chained mode 13h's CRTC start changed (a word address: the
 * shown picture begins at VGA memory byte start * 4, wrapping at 64 KiB), called in a
 * present before its plat_present, which then comes even with n 0; the frame (with
 * RT_PRESENT_PATCH the view) passed is VGA memory from byte 0 whatever the start. The
 * platform shows the start with that present (a start it cannot show stops by name). */
void plat_crtc_start(uint16_t start);
#endif
/* The DAC changed (256 x 6-bit R, G, B). */
void plat_palette(const uint8_t *dac);
#if RT_DEV_EGA
/* Mode 0Eh (RT_DEV_EGA): publish rectangles of the 640x200 four-plane frame (plane p at
 * p * 16000, 80 bytes per row, bit 7 the leftmost pixel, pixel = bit p of plane p); x0 and x1
 * in bytes, multiples of 2. */
void plat_present_ega(const uint8_t *planes, const struct plat_rect *rects, int32_t n);
/* Mode 0Eh: the 16 colours changed (6-bit R, G, B each). */
void plat_palette_ega(const uint8_t *colours);
#endif
/* The platform's own work from the main program at a vertical blank. */
void plat_service(void);
/* Effect capture (a port's own, from its driver): whether to capture effect id; the
 * capture is complete. */
int plat_sfx_wanted(uint8_t id);
void plat_sfx_captured(void);
void plat_log(const char *line);
/* The game's console output (DOS writes to CON), as written. */
void plat_console(const void *buffer, uint32_t length);
void plat_exit(int32_t code) __attribute__((noreturn));

#endif
