#!/bin/bash
# Run the Blargg cpu_instrs individual ROM tests through the headless recompiler build.
# usage: tests/run_blargg.sh /path/to/cpu_instrs/individual [style: functions|flat]
set -e
ROMS="${1:?path to individual/*.gb directory required}"; STYLE="${2:-functions}"
HERE="$(cd "$(dirname "$0")/.." && pwd)"; TMP="$(mktemp -d)"
cmake -S "$HERE" -B "$TMP/tool" >/dev/null && cmake --build "$TMP/tool" >/dev/null
for rom in "$ROMS"/*.gb; do
  n=$(basename "$rom" .gb | tr -c 'a-zA-Z0-9\n' _)
  "$TMP/tool/n0rec-gb" "$rom" -o "$TMP/$n" --target gb --style "$STYLE" >/dev/null
  cmake -S "$TMP/$n" -B "$TMP/$n/b" -DN0REC_FRONTEND=headless >/dev/null && cmake --build "$TMP/$n/b" >/dev/null
  if "$TMP/$n/b/game" --frames 2500 "$rom" 2>/dev/null | grep -q Passed; then echo "ok   $n"; else echo "FAIL $n"; fi
done
rm -rf "$TMP"
