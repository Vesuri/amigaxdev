#!/bin/bash
# The installed Ghidra decompiles 68000 code: share/ghidra_scripts/ExportDecompiled.java
# on a raw binary holding two functions, one in the range and one outside it.
#   scripts/test_ghidra_decompile.sh [GHIDRA_DIR]
# A Ghidra without its native decompiler (os/mac_arm_64/decompile) fails it.
set -euo pipefail
REPO="$(cd "$(dirname "$0")/.." && pwd)"
ghidra="${1:-}"
if [ -z "$ghidra" ]; then
  ghidra=$(ls -d "$HOME"/.local/share/ghidra/ghidra_*_PUBLIC 2>/dev/null | sort -V | tail -1)
fi
[ -x "$ghidra/support/analyzeHeadless" ] || { echo "no Ghidra at '$ghidra'" >&2; exit 1; }
export JAVA_HOME="${GHIDRA_JAVA_HOME:-$(brew --prefix openjdk@21)/libexec/openjdk.jdk/Contents/Home}"

d=$(mktemp -d); trap '[ -n "${KEEP:-}" ] && echo "$d" >&2 || rm -rf "$d"' EXIT
# 0x00: add: move.l 4(sp),d0; add.l 8(sp),d0; rts
# 0x0a: neg: move.l 4(sp),d0; neg.l d0; rts            (outside the range)
printf '\x20\x2f\x00\x04\xd0\xaf\x00\x08\x4e\x75\x20\x2f\x00\x04\x44\x80\x4e\x75' > "$d/code.bin"
cat > "$d/Entries.java" <<'EOF'
import ghidra.app.script.GhidraScript;
public class Entries extends GhidraScript {
    public void run() throws Exception {
        for (long a : new long[] {0, 0xa}) { disassemble(toAddr(a)); createFunction(toAddr(a), null); }
    }
}
EOF
"$ghidra/support/analyzeHeadless" "$d" proj -import "$d/code.bin" -processor 68000:BE:32:default \
  -scriptPath "$d;$REPO/share/ghidra_scripts" -postScript Entries.java \
  -postScript ExportDecompiled.java "$d/out.c" 0x0 0x9 >"$d/log" 2>&1 || { tail -20 "$d/log" >&2; exit 1; }

fail() {
  echo "ghidra decompile: $*" >&2
  sed -n '1,40p' "$d/out.c" >&2 2>/dev/null || true
  grep -E "ERROR|decompiler does not start" "$d/log" | head -5 >&2 || true
  exit 1
}
[ -s "$d/out.c" ] || fail "no output"
grep -q '^/\* FUNC .* 00000000 - 00000009 \*/' "$d/out.c" || fail "no FUNC line for the function at 0"
grep -q 'return .*+' "$d/out.c" || fail "the function at 0 does not decompile to a return of a sum"
grep -q 'decompile failed' "$d/out.c" && fail "a function failed"
grep -q '0000000a' "$d/out.c" && fail "the function at 0xa is outside the range but was exported"
grep -q '(1 functions decompiled, 0 failed)' "$d/log" || fail "the count line is missing"
exit 0
