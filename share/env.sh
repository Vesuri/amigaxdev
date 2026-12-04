# Shared Amiga development environment, installed by AmigaXDev (`make setup`).
# Source it from a project's amiga/env.sh:
#
#     . "${AMIGA_ENV:-$HOME/.local/share/amiga/env.sh}"
#
# Every variable keeps a value that is already set, so a project (or the caller) overrides a
# default by setting it before sourcing this file.  Missing files are reported, not fatal: not
# every project needs every file.  AmigaXDev docs/environment.md describes each variable.

AMIGA_PREFIX="${AMIGA_PREFIX:-$HOME/.local}"
export AMIGA_SHARE="${AMIGA_SHARE:-$AMIGA_PREFIX/share/amiga}"

# Cross toolchain (amiga-debug): m68k-amiga-elf-gcc/gdb/objdump, vasm, elf2hunk, FS-UAE with the
# Barto gdb stub (x86_64), and the NDK headers that come with the compiler.
export AMIGA_TOOLCHAIN="${AMIGA_TOOLCHAIN:-$AMIGA_PREFIX/opt}"
export VASM="${VASM:-$AMIGA_PREFIX/vasmm68k_mot}"
export NDK="${NDK:-$AMIGA_TOOLCHAIN/m68k-amiga-elf/sys-include}"
# Native arm64 FS-UAE with the gdb stub (lldb cannot attach to it; see the playbook §5).
export FSUAE_ARM="${FSUAE_ARM:-$AMIGA_SHARE/fs-uae-arm/fs-uae}"
# The same with the exact-cycle profiler (`monitor aprof start` / `monitor aprof stop FILE`).
export FSUAE_APROF="${FSUAE_APROF:-$AMIGA_SHARE/fs-uae-aprof/fs-uae}"
# Unicorn 2.1.4 with the arm64 constant-subtract fix (lib/libunicorn.2.dylib, include/), for
# projects that opt in; Homebrew's unicorn dies with SIGILL there (patches/, README.md).
export AMIGA_UNICORN="${AMIGA_UNICORN:-$AMIGA_SHARE/unicorn}"
# The scripted DOSBox-X for DOS references: the shared patch series on the pinned commit
# (docs/reference/dos-reference.md). A project with game-specific patches builds its own tree
# with $AMIGA_DOSBOX_X_BUILD instead.
export AMIGA_DOSBOX_X="${AMIGA_DOSBOX_X:-$AMIGA_SHARE/dosbox-x-ref/bin/dosbox-x}"
export AMIGA_DOSBOX_X_BUILD="${AMIGA_DOSBOX_X_BUILD:-$AMIGA_SHARE/dosbox-x/build.sh}"

# Kickstarts: the host ROMs, and the images (with .RTB) that WHDLoad's KickEmu slaves boot.
export KICKSTART="${KICKSTART:-$AMIGA_SHARE/Kickstarts/kick40063.A600}"
export KICKSTART_A1200="${KICKSTART_A1200:-$AMIGA_SHARE/Kickstarts/kick40068.A1200}"
export KICK13="${KICK13:-${KICKSTART13:-$AMIGA_SHARE/Kickstarts/kick34005.A500}}"
export KICKSTART13="${KICKSTART13:-$KICK13}"
export RTB="${RTB:-$KICK13.RTB}"

# Workbench 2.04 boot floppy (C: and Libs:), and SetPatch from Workbench 3.1.
export WORKBENCH_ADF="${WORKBENCH_ADF:-$AMIGA_SHARE/Workbenchv2.04rev37.67Workbench.adf}"
export SETPATCH="${SETPATCH:-$AMIGA_SHARE/SetPatch}"

# Latest pinned WHDLoad developer package (Include/, Src/ KickEmu, C/WHDLoad).
# Commodore's Installer 43.3, for install scripts.
export WHDLOAD="${WHDLOAD:-$AMIGA_SHARE/WHDLoad}"
export WHDLOAD_BINARY="${WHDLOAD_BINARY:-$WHDLOAD/C/WHDLoad}"
# lvo/<library>.i as WHDLoad's sources and slaves name it; the NDK ships lvo/<library>_lib.i.
# Assemble with -I$AMIGA_INCLUDE -I$WHDLOAD/Include -I$WHDLOAD/Src/sources -I$NDK.
export AMIGA_INCLUDE="${AMIGA_INCLUDE:-$AMIGA_SHARE/include}"
export INSTALLER43="${INSTALLER43:-$AMIGA_SHARE/Installer43/Installer}"

# Reference: the Amiga Developer CD 2.1's Reference/ (ROM_Kernel_Manuals/Hardware_Manual and the
# other RKMs as AmigaGuide, HTML/ the same as web pages, autodocs, Amiga Mail), and the AGA
# register guide.
export ADCD="${ADCD:-$AMIGA_SHARE/adcd21/Reference}"
export AGA_GUIDE="${AGA_GUIDE:-$AMIGA_SHARE/AGA.Guide}"

# Process helper for run scripts (pid-scoped kills, a gdb-stub port per directory), and
# LHa for UNIX, which creates release archives.
export FSUAE_COMMON="${FSUAE_COMMON:-$AMIGA_SHARE/fsuae_common.sh}"
export LHA="${LHA:-$AMIGA_SHARE/lha-compressor/src/lha}"

# Shared tools: the amigaxdev Python package (on the shared venv's path already), the Ghidra
# scripts (-scriptPath "ghidra_scripts;$AMIGA_GHIDRA_SCRIPTS"), and the
# canonical framework the ports compare their copies with.
export AMIGA_PYLIB="${AMIGA_PYLIB:-$AMIGA_SHARE/pylib}"
export AMIGA_GHIDRA_SCRIPTS="${AMIGA_GHIDRA_SCRIPTS:-$AMIGA_SHARE/ghidra_scripts}"
export AMIGA_FRAMEWORK="${AMIGA_FRAMEWORK:-$AMIGA_SHARE/framework}"

# Parallel jobs for tests and validations: half the logical CPUs, at least one, so other
# projects and sessions keep the rest of the machine. Set AMIGA_JOBS to override.
if [ -z "${AMIGA_JOBS:-}" ]; then
  _amiga_ncpu="$(sysctl -n hw.ncpu 2>/dev/null || getconf _NPROCESSORS_ONLN 2>/dev/null || echo 2)"
  AMIGA_JOBS=$((_amiga_ncpu / 2))
  [ "$AMIGA_JOBS" -ge 1 ] || AMIGA_JOBS=1
  unset _amiga_ncpu
fi
export AMIGA_JOBS

# Priority for tests and validations, so the user's foreground work stays smooth; children
# inherit it. amiga_run CMD...: nice 10, for every test, validation and build.
# amiga_batch CMD...: also the macOS background class (efficiency cores, throttled I/O), for
# long unattended work with no timing in it; never for real-time runs, timing measurements
# or anything with a host deadline, which it can stretch many times over under load.
amiga_run() { nice -n 10 "$@"; }
amiga_batch() {
  if command -v taskpolicy >/dev/null 2>&1; then
    taskpolicy -b nice -n 10 "$@"
  else
    nice -n 10 "$@"
  fi
}

# PATH: the shared Python environment (Pillow, numpy, capstone, amitools), the cross tools,
# vasm and friends, and the native arm64 FS-UAE.  Each is added once.  The x86_64 FS-UAE
# that comes with amiga-debug is left off PATH (and removed if an older env.sh put it there):
# a project that wants it names it in FSUAE.
_amiga_dir="$AMIGA_PREFIX/fs-uae"
_amiga_path=":$PATH:"
while case "$_amiga_path" in *":$_amiga_dir:"*) true ;; *) false ;; esac; do
  _amiga_path="${_amiga_path%%":$_amiga_dir:"*}:${_amiga_path#*":$_amiga_dir:"}"
done
_amiga_path="${_amiga_path#:}"
PATH="${_amiga_path%:}"
for _amiga_dir in "$(dirname "$FSUAE_ARM")" "$AMIGA_PREFIX" "$AMIGA_TOOLCHAIN/bin" "$AMIGA_SHARE/python/bin"; do
  case ":$PATH:" in *":$_amiga_dir:"*) ;; *) PATH="$_amiga_dir:$PATH" ;; esac
done
export PATH
unset _amiga_path _amiga_dir

for _amiga_file in "$VASM" "$AMIGA_TOOLCHAIN/bin/m68k-amiga-elf-gdb" "$KICKSTART" "$KICK13" \
                   "$WORKBENCH_ADF" "$WHDLOAD_BINARY" "$FSUAE_COMMON"; do
  [ -e "$_amiga_file" ] || echo "amiga env: missing $_amiga_file (run make setup in AmigaXDev)" >&2
done
unset _amiga_file
