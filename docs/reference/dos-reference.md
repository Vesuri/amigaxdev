# The DOS reference under DOSBox-X

How a DOS port runs its original as ground truth: a pinned, patched DOSBox-X that installs
the game with its own installer and then runs it headless, deterministically and traced to
named milestones. The playbook's [§4](../playbooks/new-port-playbook.md#4-build-the-reference-loop-first)
says why the loop comes first; [validation harness](validation-harness.md) holds the general
method. The x86 facts the translator and its oracles need are in [x86 real mode](x86-real-mode.md),
and what the port's runtime models in its place in [the runtime under translated DOS code](dos-runtime.md).

AmigaXDev installs the scripted DOSBox-X for reference runs (`make dosbox-x`, `$AMIGA_DOSBOX_X`)
and stock `dosbox-x` and `dosbox-staging` (`Brewfile.extras`) for manual play and comparisons.

## The emulator build

- **The shared build.** `make dosbox-x` (part of `make setup`) applies the shared patch series
  (`share/dosbox-x/patches`, installed as `$AMIGA_SHARE/dosbox-x/patches`) to the pinned
  commit (tag `dosbox-x-v2026.08.31`, commit `4f19017c5f565dc40d01fede0f1382892e7243d7`,
  `patches/BASE` and `manifest/git.tsv`), builds it in `tmp/build/dosbox-x`, runs a traced
  test program and installs `$AMIGA_DOSBOX_X`. A port without game-specific patches runs
  that binary. Before every run, `python3 -m amigaxdev.dos.dosbox_x installed` checks that it
  is the build of the installed series and that the binary is unchanged.
- **Pin the series in the project**: `python3 -m amigaxdev.dos.dosbox_x digest [--patches
  tools/patches]` in its manifest, beside the AmigaXDev commit. A changed shared series then
  shows as a changed digest, and the project reproduces its milestone pins before it adopts it.
- **Game-specific patches stay in the project**, in `tools/patches/` with their own `ORDER`,
  applied after the shared series: `"$AMIGA_DOSBOX_X_BUILD" --patches tools/patches
  ~/.local/src/<project>-dosbox-x`. Keep the tree outside the repo (autoconf fails on a path
  with a space, and game names have them) and link it from the ignored `tools/vendor/dosbox-x`.
  The builder fetches the commit, applies the series to a clean checkout, refuses a tree that
  differs from it (`--reset` starts again), builds at nice 10 within `$AMIGA_JOBS` and runs the
  tree check. Write game patches against the shared `DOSREF_` names, with `*.patch -text` in
  `.gitattributes` (some DOSBox-X sources are CRLF). A patch that turns out to be generic
  belongs in the shared series.
- **Check the tree before every run**: `python3 -m amigaxdev.dos.dosbox_x verify TREE
  --patches tools/patches` passes only if HEAD is the pinned commit, every file the series
  touches equals the series applied to that commit (in a scratch index), no other tracked
  file changed and the binary is newer than every patched file. A stale binary or an
  unrecorded edit otherwise produces a reference that nobody can rebuild.
- **A port moving onto the shared series** renames its prefix to `DOSREF`, drops its copies of
  the shared patches, sets `DOSREF_ROOT` and `DOSREF_DATE` (and `DOSREF_IMAGE_BYTES` or
  `DOSREF_CODE_FILES` where its constants differed from the header's), rebases its game
  patches on the series, and switches only when its milestone pins reproduce unchanged.
- The reference build has no debugger. A second, unpatched build of the same commit with
  `--enable-debug=heavy` is the tie-breaker oracle where Unicorn deviates
  ([x86 real mode](x86-real-mode.md#unicorn-x86-16-as-an-oracle)); never use it for reference
  runs. If the default macOS SDK fails to link it (`ld: tapi error`), set `SDKROOT` to the
  previous SDK under `/Library/Developer/CommandLineTools/SDKs/`.

## The patch set

Each patch does one thing, and everything but the trace itself is off until its setting is
given. `DOSREF_TRACE=1` arms the trace at the first instruction of the root program, at the
entry CS:IP that DOS_Execute takes from its MZ header, and needs:

| Setting | Means |
|---|---|
| `DOSREF_ROOT=NAME` | the root program's file name (`GAME.EXE`); the trace configures itself only when DOS executes it, so programs run first (an installer, a driver) never see the poll gate |
| `DOSREF_DATE=YYYY-MM-DD` | the DOS date set at arming, also the host file clock's date |
| `DOSREF_IMAGE_BYTES=n` | the root image's size when it is not the header's load module: a packed program whose stub expands it in place (the default is the header's size, last-page bytes included). The pinned build does not unpack EXEPACK: its unpacker is compiled only into OSFREE builds, so the `dos exepack` setting has no effect and the stub runs as on a PC. The trace arms at the stub's entry, as for any packer, with this setting giving the unpacked size. A stub loaded below 64 KiB with A20 on fails (`Packed file is corrupt`); DOSBox-X's `autoa20fix` and `autoloadfix` retry such a load silently, so turn both off and load with `loadfix -a` (plain `loadfix` can leave too little conventional memory for the game) |
| `DOSREF_CODE_FILES=.OVL,.EXE` | extensions of files whose DOS reads attribute bytes to the file (add a game's driver extension, such as `.ADV`) |
| `DOSREF_TRACE_DIR=DIR` | where the outputs go |

| Patch | Settings | Does |
|---|---|---|
| trace | `DOSREF_SNAPSHOTS=name@MODULE+HEX[#N][/K],...`, `DOSREF_EXIT_AFTER`, `DOSREF_KEYS=MODULE+HEX[#N]=key,...`, `DOSREF_KEY_HOLD`, `DOSREF_BIOS_TICKS`, `DOSREF_SERVICES=1`, `DOSREF_POLLS=FILE` | attributes every paragraph to the module whose bytes the last DOS read put there (works for any loader); writes executed-instruction bitmaps (`executed-MODULE.bin`; its length, the `size` column of `modules.csv`, runs to the highest executed offset plus 16 bytes, not to the module's size: bytes past it never ran, and `residency.csv` gives what the module owns), edges, interrupt, port and VGA aggregates, code writes, file events (`open`, `close`; `create` for INT 21h AH=3Ch, 5Ah, 5Bh, and 6Ch when it creates or truncates, with `ok`, `handle`, `attr` and `func`, naming the handle as `open` does; `read` and `write`, each with the file's name or `?` for a handle not opened or created while armed, such as stdout, then `handle`, the guest `linear` buffer, the file `pos` before the transfer, `req` and `got` bytes; `seek` with the resulting `pos`) and snapshots; input on guest-instruction visits; the service log (every software interrupt from the guest's own code with all registers and FLAGS at entry, `svc`, and return, `svc_ret`: the oracle for the runtime's services); hardware interrupts only at the translator's poll points; full EIP in 32-bit code segments |
| mouse, key-chords, release-visits | key-script actions `mx+N`, `my-N`, `mbN`; `shift+`, `ctrl+`, `alt+` | mouse input and modifier chords on visits; releases timed by visits as well |
| joystick, joystick-irq, joystick-irq-at | `DOSREF_JOYSTICK=1` | joystick A axes and buttons as key-script actions; gameport reads as runs (`joystick.csv`): a run ends when its access, width or value changes or a hardware interrupt is taken. Its `irq` column names the vectors taken since the previous 201h access (`08`, `08x3;09`), so the read a tick landed after is the run's offset since the last write; for the last one listed, whatever its vector (a keyboard IRQ after the tick is the last), `irq_at` is the instruction it was taken before (`MODULE+0xOFFSET`) and `irq_gap` the instructions from its entry to the run's first access, the handler included. Together they place a tick in the gap between two accesses, where the game saves or compares its tick count, when it is the last interrupt in that gap |
| sound | `DOSREF_OPL=1`, `DOSREF_PROBES=MODULE+HEX:N=name,...` | OPL writes with emulated time; call probes with their stack words |
| time-limit | `-time-limit SECONDS` | ends the run cleanly at an emulated deadline, in seconds of emulated time (fractions allowed). DOSBox-X writes its outputs from `atexit`, so a run killed from outside loses them |
| read-watch | `DOSREF_READ_WATCH=MODULE+HEX[-HEX],...` or `@HEX[-HEX]` (linear; inclusive ranges), `DOSREF_CODE_READS=1`, `DOSREF_READ_WATCH_EVENTS=N` | every guest data read overlapping a range, by reading instruction, target, width and count (`read-watch.csv`); data reads that land in a paragraph that has run an instruction (`code-reads.csv`: checksums over the program's bytes, data kept in code); the first N of each kind as `read_watch` and `code_read` events with the value read, CS:IP, DS, ES, SS and emulated ms. Instruction fetches are excluded in the normal core only, the reference core; reads a DOS service makes in DOSBox's own code count at the guest's INT. Settles what a scan for an address operand cannot: indirect, string and override reads |
| read-data | | keeps the bytes of every DOS read (`reads.bin`) for the image proof |
| date, host-clock | `DOSREF_DATE`, `DOSREF_FIXED_FILE_CLOCK=1` | pin the DOS date at arming and the host file clock (below) |
| rep-chunks | `DOSREF_REP_CHUNKS=1` | records where DOSBox-X cuts a REP at the end of its cycle slice, so a host run can cut at the same iteration |
| irq0-backlog | with `DOSREF_POLLS` | keeps an IRQ0 that the gate holds back and raises it at the next opening, instead of merging it with the next edge |
| modules | | maps programs loaded with INT 21h AX=4B03 (DOSBox-X reads those files itself, so the guest issues no DOS read the trace could attribute); the event log through gzip (`events.csv.gz`); code writes with the target module at the time of the write |
| script | `DOSREF_SCRIPT=FILE`, `DOSREF_SCRIPT_LOG`, `DOSREF_SCREEN_LOG` | an installer or front end driven by a script that waits on emulated time, the 80×25 text screen or the BIOS video mode (`0040:0049`), then presses keys, swaps floppy images, takes shots or dumps VGA state, ticked once per emulated millisecond |
| retrace | `DOSREF_RETRACE=1` | records the guest's reads of 3DAh as runs of one value per service interval, so a host run answers its own reads the same way |
| key-wait | with `DOSREF_POLLS` | a key whose trigger is a blocking key read at a poll point (INT 21h AH=01h/07h/08h, INT 16h AH=00h/10h) is pressed before the call, which then waits for IRQ1: no poll point inside the read would let it in |
| watch | `DOSREF_WATCH=HEX` | logs the guest's reads of an interrupt-vector-table byte, for games that read the IVT as data |
| sb | `DOSREF_SB=1` | Sound Blaster DSP and DMA controller traffic (`sound.csv`), DMA transfers (`dma.csv`) and, with the retrace log, the DSP and OPL status reads (`dsp-status.csv`) |
| idle-irq | with `DOSREF_POLLS` | opens the gate during DOS's INT 28h idle HLT, or a console read stalls every interrupt |

Patches a project adds when its game needs them:

| Patch | Need |
|---|---|
| overlay events | the game's own overlay manager: its call, load and return events, at the manager's addresses |
| overlay ownership | overlays read from the root's own file or moved through an EMS cache, attributed to their file offsets |
| protection bypass | the copy-protection screen skipped at its call site, with the port's own steps, when the owner chooses a bypass |
| snapshot additions | state a game's checks need: CRTC start and line offset for unchained pages, memory above 1 MiB and the descriptor tables for extender code |

## The machine

- **A 386 normal core at fixed cycles** for every reference run (`core=normal`,
  `cputype=386`, `cycles=fixed N`), whatever CPU the game asks for. A 286 personality
  differs only where interrupts arrive and in PUSHF's bits 12–15, which reach RAM when a
  manager saves FLAGS (7202h on the 386, 0202h on the 286); use it only as a second
  personality. Choose N once, early: visit counts do not transfer across cycle settings.
- `turbo` removes only the real-time throttle; runs stay deterministic.
- Memory, EMS and XMS as the game's minimum machine asks; the machine shape also decides
  which sound driver the game loads.
- **Keep the mixer running** and silence the host with `SDL_AUDIODRIVER=dummy`.
  `mixer nosound=true` keeps the devices but a Sound Blaster's digitized output then never
  completes: a game waiting for its DMA block's end hangs (an introduction stayed on its
  first picture for 400,000 polls). **Never `-silent`**: it sets the Sound Blaster type to
  none and also forces `nosound` and turns off the PC speaker, the GUS and MIDI. Check that
  the sound driver detects the card and plays before recording any long reference: a
  silent card changes the trajectory, and every reference made without it is re-recorded.
- With a Sound Blaster, DOSBox-X adds `BLASTER` to the environment, and the longer
  environment moves the program's load segment (822h to 824h on one game). Read the load
  segment from each run, and keep the machine's devices fixed across references.
- `quit warning = false` avoids a macOS dialog.
- Headless: `SDL_VIDEODRIVER=dummy`, `SDL_AUDIODRIVER=dummy`, `-nogui -nomenu -fastlaunch
  -time-limit`.
- **DOSBox-X ignores SIGTERM.** Record its pid in the run directory and stop only that pid
  through the shared `fsuae_kill_recorded` (`$FSUAE_COMMON`), never by name.

## Install and configure with the original installer

- The oracle is the tree the original installer writes ([playbook §3](../playbooks/new-port-playbook.md#3-extract-the-original-data)).
  Extract the user's images from their archive into `tmp/`, check each against the
  manifest, make them read-only, and run the installer from fresh copies.
- Mount every floppy image on A: and swap by script. When no file name repeats across the
  disks and every volume label is equal, one union directory can serve as A: with no swaps.
- **Never `autotype`.** It sleeps in host wall time, and keys were lost or arrived early.
  Drive the installer with the script patch, waiting on screen state and emulated time.
- Success comes only from a positive marker: the script's DONE line, or a batch line after
  the installer exits that writes a marker file. A time limit or an emulator exit is never
  success. Then the installed tree must equal its manifest, and a second independent
  install must hash the same. Keep a negative control (a launch from the wrong directory,
  a missing disk) that fails.
- Unpacking is CPU-bound: give it `cycles=max` or `turbo` and a generous emulated limit.
- **The configuration is a separate step.** An installer may write no configuration until
  its setup menu runs, and without one a game can load no sound driver and stay silent.
  Run the configure step on the reference machine and pin its output files separately.
- Some games must start from their own directory (`cd \GAME` then `GAME`); a launch from
  elsewhere can fail to open its resources and return to DOS.
- macOS `openrsync` ignores `--chmod`: make each disposable copy writable explicitly.

## Runs

- Each run gets a new directory and a fresh copy of the configured tree. Exit status is
  distinct per reason: 0 the named milestone was reached, 2 time limit, 3 guest fault
  (INT 0 or INT 6), 4 emulator failure or host deadline.
- Addresses in every output are `(module, offset)`: the root by its load-image offset, an
  overlay or driver by the offset in its file or image, `-` for unowned memory (BIOS, DOS,
  emulator callbacks). Never an emulator linear address.
- Snapshots hold `ram.bin` (1 MiB, with the EMS frame read through its mapped pages),
  `vram.bin`, `dac.bin`, the registers, residency, and `writes.csv` (the last CPU writer of
  every module-owned byte since its load). The trace's code-write capture records stores
  into paragraphs that have already executed, so code a routine plants before a region
  first runs (a `ret` placed at a run-time width) shows only in `writes.csv`: check every
  executed byte's last writer too. The capture is per paragraph: data kept in the bytes of an
  executed paragraph before its first instruction (a ring buffer ending where code starts)
  shows as code writes, so classify each written byte against the executed bitmaps: a write
  to bytes that never execute is data, and only a write to executed bytes is self-modified
  code. Patched operands whose sites come from a table in the program are a static site set:
  read them live (`@OFFSET+LEN`) even when the values change at every set-up. DOSBox-X stores chained mode-13h byte `a` at
  `vram[((a & ~3) << 2) | (a & 3)]`.
- Event logs grow fast: a mouse polled in a busy loop can be 200,000 calls an emulated
  second. Compress the event log as it is written.

## Input

- **Trigger every input on the Nth visit of a guest instruction**, counted from the
  previous key's release: a poll site such as the game's `kbhit`, its INT 33h AX=3 mouse poll
  or its once-per-frame call. Hold keys for a fixed number of instructions. Alias the poll
  sites by name (`menu`, `frame`).
- **Snapshots** use the same form, `name@MODULE+HEX[#N][/K]`, and are taken in the order
  given: only the first one not yet taken counts, and only while it is eligible. Without
  `/K` it is eligible once the whole key script has fired and no key is held. With `/K` it
  is eligible once K entries of the script have been released, even while a later key is
  held, and `/0` from arming; a mouse or joystick entry counts as released when it fires.
  Use `/K` for the milestones between key presses (a question screen, then the answer
  typed, then the result) and for those reached while a key is held. N counts visits from
  when the snapshot becomes eligible: from the instruction after the previous snapshot,
  or from the instruction that releases its Kth key (the same visit the next key counts
  from; without `/K`, the instruction after the last release), whichever is later. A K
  above the number of keys stops the run, and so does a K below the previous snapshot's
  (without `/K`, the number of keys): a snapshot cannot count before the previous one is
  taken, so a smaller K could never take effect.
- Menus that poll every few fields drop short presses; a key held past the emulated
  keyboard's typematic delay repeats. While a Sound Blaster plays, a press held for 10
  polls was often lost: one game needed 100–300 polls held and about 80 between actions.
- A gameport position reaches a game as the count of its reads of 201h before a one-shot
  drops, which DOSBox-X times in emulated time: script joystick input by position and
  record the one-shots the reference saw.
- DOSBox-X's mouse does not count like a real one: in mode 13h horizontal mickeys count
  double, and vertical motion has its own ratio. Measure the ratio from a snapshot, and give
  the port's INT 33h the reference's semantics.

## Determinism

- At arming, pin the BIOS tick count (which fixes DOS time, INT 1Ah and any RNG seeded from
  them), the DOS date and the host file clock. They are separate inputs: DOSBox uses DOS
  time on write-close and the host file clock on creation and on write-seek-close. Record
  both with the run.
- **The run name's length reaches the guest** (the path is in its environment): compare
  only runs whose names have equal length; references keep a fixed prefix.
- **Mount C: by a relative path** from the run directory. An absolute host path left a
  path-dependent byte of shell residue in guest RAM, so pins taken in one checkout failed
  in another.
- A game that calibrates a delay loop at start-up measures the emulated CPU: find the
  calibration before choosing the cycle setting, and keep the setting fixed.
- Without a sync gate, where interrupts land varies with host scheduling while the state at
  a milestone does not: trigger milestones on guest-handler entry counts or code visits,
  and report instruction counts without comparing them. With the gate (hardware interrupts
  taken only at the translator's sync points, plus irq0-backlog) a run repeats to the
  instruction.
- **The sync set keeps loop heads.** Deferring ticks to fewer points (only where the
  interrupt handler's footprint allows) moved the original's own trajectory: one demo run
  took 2.05 G instructions instead of 349 M. Fix the sync set before recording long
  references, and record its fingerprint (`polls=`) with every re-recording: each change
  re-records all of them.
- Copy-protection questions depend on the clock and on when the key arrives. Under the
  pinned clock and visit triggers every run asks the same question; answer it from the
  script and keep a wrong-answer control. A bypass is an owner decision with its own oracle
  at the screen's return, and later references are recorded with the same bypass applied in
  the reference at the same call, because the game reads state the skipped screen leaves.
- The game's own debug switches (found in its argument parser) can shorten deterministic
  routes without patching it.

## Milestones and the image proof

- A table (`reference/milestones.csv`): name, the milestone it continues from, time limit,
  keys, snapshots, the modules that must be resident, the video mode, a frame relation and
  any files to pin. A milestone's keys are its predecessor's followed by its own.
- Checks per milestone: every snapshot reached; residency and mode as listed; consecutive
  snapshots differ; the image proof holds on every snapshot; the frame relation holds
  (`=NAME`, `!=NAME@rect`); every `svc` has its `svc_ret` except those still pending; RAM,
  VRAM and DAC equal their pins.
- **The image proof**: rebuild every resident row from the files and the loader model
  (MZ load image and relocations, overlays, drivers). Every byte must equal the model, or
  have a CPU writer since its load, or be the byte the last DOS read put there. Until it
  holds, every address derived from the files is provisional.
- **Check the scene at every route's last snapshot** (the player alive, the pose or view
  expected): a long scripted route can lose the player's health and still reach its
  visit counts. Shorten or re-route rather than drop the milestone silently.
- Choose gameplay milestones by coverage: each new one should run code no earlier
  milestone ran, measured from the traces' executed bitmaps.
- Pin in one invocation and reproduce in a second. Exclude text-mode VRAM: DOSBox-X's own
  messages name the run directory.
- Before the release, exit to DOS, saving and loading, and every input device the port
  supports are milestones too.
- A file the owner supplies (a recorded film, a save) can seed a milestone: pin it, and
  place it beside the installation with one fixed modification time in every harness
  ([behaviour against the reference](validation-harness.md#9-behaviour-against-the-reference)).
