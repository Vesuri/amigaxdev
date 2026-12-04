# Open work

Shared work items. Use the [task index](index.md) for implemented capabilities and their
validation limits. Project-specific gameplay, release and hardware qualification remain in
each project's own backlog.

Add new shared work with a concrete reproduction, the affected component and an
acceptance check. Keep implementation contracts in their canonical reference.

1. **A shared run driver for DOS references.**
   Reproduction: every DOS port writes its own run wrapper around the shared scripted
   DOSBox-X ([the DOS reference](reference/dos-reference.md#runs)): a fresh run directory and
   installation copy, the `DOSREF_` settings, a recorded pid stopped through
   `fsuae_kill_recorded`, a host deadline and the exit statuses.
   Component: the `amigaxdev` package (`amigaxdev.dos`).
   Acceptance: a port's milestone runs through the shared driver reproduce their pins; a run
   past its host deadline is stopped by its recorded pid and reports status 4.
2. **A shared OPL2→Paula re-hoster and its host oracle.**
   Reproduction: the re-hoster ([Paula audio](reference/amiga-hardware.md#paula-audio)) is plain
   C with no Amiga headers, and its Nuked OPL checker and renderer are host C++, yet each DOS
   port copies them and applies the others' fixes by hand.
   Component: `share/` (re-hoster, checker, renderer, a vendored Nuked OPL with its licence).
   Acceptance: two ports build the shared copy byte-identically to their own, and the checker's
   level (3 dB) and pitch (10 cent) tolerances fail on planted defects. Item 7's audio modules
   do this.
3. **RELOC32 block splitting in the shared tools.**
   Reproduction: Kickstart 3.1's LoadSeg refuses a RELOC32 block of 65,536 or more offsets
   ([linking](reference/port-toolchain.md#linking-and-elf2hunk)), and `elf2hunk` writes one
   block per target hunk; nothing shared splits or checks them.
   Component: the `amigaxdev` package (split and check modes), the release checks.
   Acceptance: a synthetic hunk with a 65,839-offset block is split into blocks of at most
   65,535 that relocate identically, the check mode fails on the unsplit file, and a stripped
   release executable compares equal to its full build apart from symbol and debug hunks.
4. **A FAT12 image reader for the install-data helpers.**
   Reproduction: a native installer that reads the user's DOS floppy images must add its own
   FAT12 reader beside the shared `share/install-data` I/O.
   Component: `share/install-data`.
   Acceptance: host and freestanding 68020 builds list and read every file of a set of 1.44 MB
   images byte-identically to a host FAT reader, and refuse a truncated image and a bad FAT
   chain.
5. **A shared Unicorn x86-16 oracle binding.**
   Reproduction: each DOS port carries its own ctypes binding over `$AMIGA_UNICORN` and its own
   workarounds for the quirks in [x86 real mode](reference/x86-real-mode.md#unicorn-x86-16-as-an-oracle),
   plus a live DOSBox-X single-step tie-breaker.
   Component: the `amigaxdev` package.
   Acceptance: the binding reproduces each listed quirk's workaround in a test (TB flush after
   writes, one REP iteration, engine reopened after an exception), and the tie-breaker agrees
   with the checked real-mode results. Step 4 of item 6 does this.
6. **One shared x86 translator**, planned in [the plan](shared-x86-translator.md). The first
   phase is under way, built against exports of the existing ports with a new port as its first
   user; their migrations start only when the owner says so.
   Reproduction: each x86 port carries its own copy of the translator and its test harnesses.
   Each copy came from a sibling and has changed since, so a fix or speed-up made in one port
   reaches the others only by hand. Some game facts sit in translator code.
   Component: `share/x86-translator/`, `amigaxdev.x86tr`, AmigaXDev's checks.
   Acceptance: every x86 port's `translator/` verifies against one AmigaXDev commit, and each
   migration left its port's generated bodies and executables byte-identical. The canonical tree
   holds no game fact. Its tests generate, assemble and run every option on the synthetic port,
   and fail on the sabotage plants.
7. **One shared DOS-port runtime**, planned in [the plan](shared-dos-runtime.md), in the same
   two phases as item 6.
   Reproduction: each DOS port carries its own copy of the runtime (DOS and BIOS services, EMS,
   interrupt delivery, the PIT, keyboard, gameport, VGA, OPL and Sound Blaster, the platform
   layer); every copy of every file differs, and fixes made in one reach the others by hand.
   Component: `share/dos-runtime/`, `amigaxdev.dosrt`, AmigaXDev's checks.
   Acceptance: every real-mode port's `src/runtime/` verifies against one AmigaXDev commit, each
   migration left its executables byte-identical, the tree holds no game fact, and its tests
   build and run every option on the synthetic port and fail on their plants.
