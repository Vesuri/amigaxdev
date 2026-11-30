#!/bin/bash
# Build the scripted DOSBox-X reference emulator in a source tree:
#
#   build.sh [--patches DIR]... [--prefix DIR] [--install] [--reset] SOURCE
#
# SOURCE is a git checkout of the commit in patches/BASE, fetched there when missing. Its path
# must have no spaces (autoconf fails on them): keep a project's tree under
# ~/.local/src/<project>-dosbox-x, outside a game-named repo. A clean checkout gets the shared
# series (patches/ORDER), then each --patches DIR's own ORDER, in the order given. A tree that
# already carries patches must equal that series exactly; --reset discards the tree's changes
# and untracked files, build output included, and applies the series again.
#
# Configures with SDL2 (--prefix, default SOURCE/local), builds at nice 10 with $AMIGA_JOBS
# jobs (half the CPUs), and checks the tree (amigaxdev.dos.dosbox_x verify). The binary is
# SOURCE/src/dosbox-x; --install also runs make install into the prefix.
set -euo pipefail
HERE="$(cd "$(dirname "$0")" && pwd)"
CHECK="$HERE/../pylib/amigaxdev/dos/dosbox_x.py"
[ -d /opt/homebrew/bin ] && PATH="/opt/homebrew/bin:$PATH"

die() { printf 'dosbox-x build: %s\n' "$*" >&2; exit 1; }
apply_order() { # DIR: apply DIR's patches in its ORDER
  local p
  for p in $(cat "$1/ORDER"); do git -C "$src" apply "$1/$p" || die "$1/$p does not apply"; done
}

patch_args=(); prefix=""; install=0; reset=0; src=""
while [ $# -gt 0 ]; do
  case "$1" in
    --patches) [ $# -ge 2 ] || die "--patches needs a directory"
               patch_args+=(--patches "$(cd "$2" && pwd)"); shift 2 ;;
    --prefix)  [ $# -ge 2 ] || die "--prefix needs a directory"; prefix="$2"; shift 2 ;;
    --install) install=1; shift ;;
    --reset)   reset=1; shift ;;
    -*)        die "unknown option $1" ;;
    *)         [ -z "$src" ] || die "one SOURCE only"; src="$1"; shift ;;
  esac
done
[ -n "$src" ] || die "usage: build.sh [--patches DIR]... [--prefix DIR] [--install] [--reset] SOURCE"
[ -n "$prefix" ] || prefix="$src/local"
case "$src$prefix" in *' '*) die "SOURCE and --prefix must not contain spaces (autoconf fails on them)" ;; esac

row=$(grep -v '^#' "$HERE/patches/BASE" | head -1)
tag=$(printf '%s' "$row" | cut -f1); commit=$(printf '%s' "$row" | cut -f2); url=$(printf '%s' "$row" | cut -f3)

if [ ! -d "$src/.git" ]; then
  [ ! -e "$src" ] || die "$src exists and is not a git checkout"
  echo "dosbox-x build: fetching $tag ($commit) into $src"
  git init -q "$src"
  git -C "$src" remote add origin "$url"
  git -C "$src" fetch -q --depth 1 origin "$commit"
  git -C "$src" checkout -q --detach FETCH_HEAD
fi
[ "$(git -C "$src" rev-parse HEAD)" = "$commit" ] || die "$src is not at $tag ($commit)"
if [ "$reset" = 1 ]; then
  git -C "$src" reset -q --hard "$commit"
  git -C "$src" clean -fdxq
fi

if [ -z "$(git -C "$src" status --porcelain --untracked-files=all -- . ':!*.in')" ]; then
  python3 -I "$CHECK" digest ${patch_args[@]+"${patch_args[@]}"} >/dev/null  # every ORDER resolves
  apply_order "$HERE/patches"
  i=1
  while [ $i -lt ${#patch_args[@]} ]; do apply_order "${patch_args[$i]}"; i=$((i + 2)); done
else
  python3 -I "$CHECK" verify "$src" ${patch_args[@]+"${patch_args[@]}"} --no-binary \
    || die "the tree is not the series applied to $commit; rerun with --reset"
fi

cd "$src"
[ -f configure ] || ./autogen.sh
if [ ! -f Makefile ] || ! ./config.status --config | grep -q -- "'--prefix=$prefix'"; then
  ./configure --enable-sdl2 --disable-sdl2test --disable-sdl --disable-sdltest --prefix="$prefix"
fi
jobs="${AMIGA_JOBS:-$(( ($(sysctl -n hw.ncpu 2>/dev/null || getconf _NPROCESSORS_ONLN) + 1) / 2 ))}"
nice -n 10 make -j"$jobs"
python3 -I "$CHECK" verify "$src" ${patch_args[@]+"${patch_args[@]}"}
[ "$install" = 0 ] || make install
echo "BUILD PASS: $src/src/dosbox-x"
