# The Macintosh reference under MAME

How a Macintosh port takes its original apart and runs it as ground truth: the media
extracted with both forks, the game installed on a pinned System disk, and MAME running it
headless and deterministically to named milestones, with a trap log and framebuffer
captures. The playbook's [§4](../playbooks/new-port-playbook.md#4-build-the-reference-loop-first)
says why the loop comes first; [validation harness](validation-harness.md) holds the general
method. What the port's runtime does in the original's place is in
[the runtime under native Macintosh code](mac-runtime.md).

AmigaXDev installs MAME (`Brewfile.extras`), hfsutils, unar and 7-Zip, and the
`amigaxdev.mac` readers. The Macintosh ROM sets and System disk images are the user's to
supply, like the Kickstarts: pin them by SHA-256 in the project and never write a download
address into a script or doc.

## The original's media

Macintosh originals arrive in containers nested several deep. Each layer has its own tool,
and every layer must keep both forks: the code is in the resource fork.

| Container | Read with | Notes |
|---|---|---|
| UDIF `.dmg` (`UDZO`, `UDRO`) | `7zz e -tdmg IMAGE` (one file per partition, e.g. `3.hfs`), or `hdiutil convert -format UDTO` | `hdiutil imageinfo` lists the partition map without mounting. The two decoders are independent: agreeing bytes are the check. `UDTO` output stops before a trailing free partition |
| Apple partition map (CD and hard-disk images, `.toast`, `.cdr`) | `python3 -m amigaxdev.mac.hfs_extract IMAGE …` reads the `Apple_HFS` partition (`--partition N` when several) | map entries are 512-byte blocks from block 1; Toast leaves the driver descriptor map (block 0) zero |
| NDIF (Disk Copy 6) | `python3 -m amigaxdev.mac.ndif2raw IMAGE OUT [--rsrc FORK]` | hdiutil and unar no longer read it. The block map is `bcem` 128 in the image's resource fork. The checksum at `bcem`+80 has an unidentified algorithm: never gate on it; validate by parsing the volume |
| HFS-standard volume | `amigaxdev.mac.hfs_extract` (`list`, `extract`, `resources`, `segments`); hfsutils (`hmount`, `hcopy -m`, `humount`) | macOS cannot mount HFS-standard, and 7-Zip 26.05 does not open it. hfsutils keep their current volume in `$HOME/.hcwd`: set `HOME` to a scratch directory in scripts |
| StuffIt 5 / Arsenic `.sit` | `lsar` for entries and dates, `unar` for the forks | `unar -k visible` writes AppleDouble: the resource fork is entry 2. Take dates from `lsar` (UTC) as Mac epoch seconds, never from host file times, and repeat the extraction under another time zone |
| StuffIt InstallerMaker application | its data fork is a classic StuffIt archive with magic `STi2` | patching the first four bytes to `SIT!` lets `unar` extract every entry with its CRC verified; the installer's code is never run |

- **Extract every file as three outputs**: `name` (the data fork, written even when empty),
  `name.rsrc` (the raw resource fork) and `name.finfo` (the 32-byte Finder information). Pin
  the tree in the project's manifest; a differing tree moves to `.replaced/`.
- **The original installer's output is the layout oracle.** Run it once, unchanged, on an
  isolated System disk under the reference. An installer can move files: one put a data file
  into the data folder, and the root placement the archive suggested made the original's idle
  demo fail with `fnfErr`.
- **Install onto the reference disk with `hcopy -m`** from MacBinary (`amigaxdev.mac.macbin`),
  then read every file back and compare both forks, type, creator, Finder fields and dates.
  `hcopy` clears Finder's "initialized" bit, so the new folder arranges its icons; accept
  only that normalisation.
- Macintosh files mostly have no extension, so `.gitignore` cannot guard them by name. Keep
  extracted files in ignored directories and add files to git by name.

## The machine

Choose the model and System that the game needs, then pin them. Record what fails on the
way: a failure is a measurement, not something to repair by skipping the game's calls.

| Game | Machine | Result |
|---|---|---|
| A 16-colour System 6 game (68000 code, 4-bit) | `mac2fdhd` (Mac II FDHD), 8 MB, `-nb9 mdc48`, System 6.0.8 with 32-Bit QuickDraw | the reference; System 6 patches far fewer traps, so its trap log is cleaner |
| An 8-bit System 7 game | `maciix` (68030, 15.6672 MHz; the `mac2fdhd` ROM set), 8 MB, `-nb9 mdc48`, System 7.5.5 | the reference. Under System 6, 32-Bit QuickDraw 1.2 has no `GetGWorldPixMap`: the call returned garbage and the game copied graphics over its own code |
| An 8-bit System 7 game calling `MemoryDispatch` | `maciici` (68030), 8 MB, `-nbc mdc48`, System 7.5.5, Virtual Memory off, 24-bit addressing | the reference. `maciix` with 6.0.8 stopped at `$AB1D` QDExtensions; `maciix` with 7.5.5 left `MemoryDispatch` (`$A05C`) unimplemented |

- **Start a System 7-era game on `maciici` with System 7.5.5.** It ran everything the 7.5.5
  games needed, and the IIci's unused built-in screen stays present beside the card.
- **The display card.** The Mac II has no built-in video: the `mdc48` NuBus card drives the
  640×480 main screen. Set the depth the game needs in the Monitors control panel. PRAM keeps
  it in MAME's nvram directory, but a fresh System disk's Monitors preferences override PRAM:
  with fresh disks, set it through Monitors in every run and check the GDevice's depth before
  launching the game.
- **Record the reference's identity**: `Gestalt` selectors (`proc`, `sysv`, `mach`, `mmu `,
  `addr`, `vm  `, `a/ux`) and `SysEnvirons`. The port must answer the same, since games
  choose code paths from them.
- **System images.** Prepared 2 GB System 6.0.8 and 7.5.5 drive images exist as third-party
  downloads; the user supplies them. MacsBug and ResEdit can be installed for interactive
  diagnosis.
- **CD-ROM games.** No port has yet run a CD under MAME. The two ways to try are installing
  the game's files onto the System disk, if it runs without its CD, and attaching the CD as a
  SCSI CD-ROM (a CHD from `chdman createcd`, with Apple's CD-ROM extension in the System
  Folder). The first port to measure this records the result here.

## Runs

```sh
SDL_VIDEODRIVER=dummy mame maciici -noreadconfig -ramsize 8M -nbc mdc48 \
  -hard RUN/volume.hd -rompath ROMS \
  -cfg_directory RUN/cfg -nvram_directory RUN/nvram \
  -snapshot_directory RUN/snap -state_directory RUN/state \
  -video none -sound none -window -nothrottle -skip_gameinfo \
  -autoboot_delay 0 -autoboot_script RUN/script.lua -seconds_to_run 240
```

- `-video none` alone still opens a full-screen window. Explicit cfg and nvram directories
  keep state out of the repository; `-noreadconfig` keeps the user's `mame.ini` out of the run.
- **Every run is fresh**: a new run directory, never reused (refuse an existing name), with
  a copy of the prepared disk (copied sparsely: a 2 GB image is mostly zero), a fresh copy of
  the pinned PRAM image in its `nvram/`, the recorded MAME PID and the results. Failed runs
  are kept for diagnosis.
- **Bound runs by emulated time** (`-seconds_to_run`) and end at the milestone from Lua
  (`manager.machine:exit()`). A host timeout only catches a stuck run. Stop only the recorded
  PID, through `fsuae_kill_recorded` in the shared `fsuae_common.sh`.
- **Pass only on a positive signal**: a `REFERENCE PASS` report from guest state at a named,
  byte-guarded probe. A normal emulator exit or a reached time limit is not a pass. Gate the
  reference by running it on two independently prepared disks: captures and trap logs must be
  identical and match the pins. Add controls that reject an altered byte guard, a missing
  milestone, a changed framebuffer and a changed emulator binary.
- Trap logging adds `-debug -debugger none -oslog`. While the debugger waits for a host
  command no emulated time passes, so an interactive controller can inspect state between
  steps without disturbing the game.
- `-nothrottle` changes host speed, not emulated time: Mac ticks still advance at 60 Hz of
  emulated time.

## Input

Drive input from Lua on emulated time and guest state, never on host time.

- Set held inputs with ioport `set_value` from a `frame_done` coroutine.
- Hold each key 4 frames and leave a 4-frame gap: ADB is polled, and a one-frame press can
  be missed. `natkeyboard:post` types nothing on the Macintosh drivers.
- The mouse reports deltas modulo 256, with System acceleration. Move it closed-loop on
  RawMouse (`$82C`) to a tolerance and let it settle.
- Wait on guest state: CurApName (`$910`) names the frontmost application.
- In the Finder, open icons by double-clicking a known pixel of the icon; transparent icon
  pixels miss. Menus differ by System: press-drag-release under System 6, while one 7.5.5
  Finder ignored press-drag and took double-clicks.
- Log the KeyMap the game actually consumed, not the keys requested. An ADB delay seen on the
  reference (one game read its first key unpressed, then held) must be kept in the port's
  replay.
- **Never load an emulator save state into a route**: loading one broke ADB input
  continuity, and identical held keys did not restore it. Use fresh runs from a fixed seed, or
  the game's own saves.
- Enable the full emulated keyboard in the machine's cfg. Scroll Lock toggles MAME's UI keys
  for interactive play.

## Determinism

- **Fix the random seed at the game's seeding call.** One way rewrites only the clock-seeded
  argument of the original `SetRndSeed`, after byte-checking the routine. The other writes a
  fixed seed into the game's seed global on both sides. The original instructions and their
  seed assignment still execute.
- **Clocks.** Mac ticks run on emulated time. The RTC and PRAM come from the pinned image
  copied into each run. When comparing memory snapshots, zero only fields proven to be
  residue, keeping the raw captures. Examples are a cursor-idle timestamp, a Time Manager
  countdown and the high word of a volume date. Compare game state, not frame numbers: CPU
  speeds and presentation timing differ.

## The trap log

The trap log is the port's work list: every A-line trap the original executes, in order,
normalised to (segment, offset, trap) and selector.

- **System 6, ROM dispatcher.** A read tap on the Line-A vector (`$28`) never fires: MAME's
  68k core does not fetch vectors through tapped accessors, and RAM reads and Lua's own
  reads don't fire taps either. Tap the dispatcher's opcodes where `$28` points instead.
  The vector moved three times during one boot, as the ROM, the System and MacsBug patched
  it: poll it every frame and re-arm the tap when it changes.
- `install_read_tap` needs a 4-byte-aligned start. Keep its returned handle in a Lua
  variable: the garbage collector otherwise removes the tap, and the log goes silent as if
  the game took no traps.
- **System 7.5.5 moves the Line-A entry into RAM at `$DD60`.** ROM read taps miss the
  application's traps there. Check the entry's bytes (`2F0A2F02246F000A`), then set a
  debugger execution breakpoint, and record only while CurApName names the game.
- **The frame.** The Mac runs the application in supervisor mode on one stack. A Mac II's
  68020 or 68030 pushes an 8-byte frame (SR, PC and a format word reading `$0028`), so the
  parameters start at SP+8. The stacked PC points at the trap word.
- **Attribution.** Find each segment live, from the jump table and the CODE resources'
  headers: Finder and System code can occupy addresses the game used earlier. "In RAM" is
  not "the game". The System's patch block just under the top of RAM (`$7Cxxxx` with
  8 MB), the low system heap and the ROM are the Toolbox calling itself on the game's
  behalf. Counting them once put thousands of `SetHandleSize` and `EraseRect` calls on a
  work list. Verify the original opcode at each resolved segment offset.
- **Keep the log stable**: drop volatile registers, pointers and ticks, so two fresh disks
  give identical logs.

## Addresses and the debugger

- In 24-bit addressing mode, mask master pointers and handles to 24 bits. Keep the NuBus
  framebuffer's high byte, though: its base (for example `$F9000A00`, or `$FC000A00` in
  slot C) is a 32-bit physical address.
- Read low memory through logical accesses (`readv`). Read the framebuffer at its physical
  address: translating the 32-bit video address while the CPU is in 24-bit mode reads
  unrelated RAM.
- An entry pointer taken from a locked handle in 24-bit mode can carry bit 31 (a sound
  driver's did). Break at that raw address, or at the original call sites: a breakpoint
  on the masked address missed both calls. On the IIci, physical RAM is offset (`$50000` in one setup): discover the offset before watching
  physical memory. One observer watched a logical address as physical and saw nothing.
  MAME logs watchpoint widths in bits.
- **MAME debugger expressions read bare `a0`–`a7` and `d0`–`d7` as registers**, so an
  unprefixed hex offset such as `a0` silently reads a register. Prefix every generated
  literal with `0x`, and enforce that with a lint over every maintained Lua script. The
  ports' `check_mame_literals.py` also compiles each script with MAME's `loadfile` before
  the run.

## Captures

- **Take the framebuffer from the card**: the live indexed framebuffer and the card's
  device palette (`pen_color` of the read-only video palette), not MAME's cached screen and
  not the logical GDevice CLUT. The logical CLUT holds the Mac's RGB16 requests, while the
  card applies a colour transfer to them. Rendered with the device palette, a capture
  matched MAME's snapshot on all 307,200 pixels.
- The transfer depends only on each channel's high byte: a 256-entry table per channel,
  measured once. (On a 4-bit setup the card's transfer measured like a gamma of about 1.435.)
- On MAME 0.289, `screen:pixel(x, y)` disagreed with the snapshot and `screen:pixels()`
  (the packed bitmap) agreed byte for byte. Check rendered state as well as input globals:
  a consumed Escape does not prove a menu opened.
- `-wavwrite` records audio. Pair the sound driver's calls with game state through
  debugger probes.
