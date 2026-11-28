#!/usr/bin/env bash
set -euo pipefail
TASK_ROOT="$(cd "$(dirname "$0")/.." && pwd)"
TASK_PORT="${1:-/dev/cu.usbserial-110}"
TASK_BACKUP="$TASK_ROOT/artifacts/factory-flash.bin"
TASK_FLASHER="$TASK_ROOT/vendor/tyutool/tyutool_cli"
test -x "$TASK_FLASHER" || { echo 'Run python3 tools/setup_flasher.py first.' >&2; exit 1; }
test ! -e "$TASK_BACKUP" || { echo 'Factory backup already exists; keeping it.' >&2; exit 1; }
mkdir -p "$TASK_ROOT/artifacts"
"$TASK_FLASHER" --plain read -d t5ai -p "$TASK_PORT" -b 460800 \
    -s 0x0 -l 0x800000 -f "$TASK_BACKUP" \
    2>&1 | tee "$TASK_ROOT/artifacts/flash-backup.log"
test "$(wc -c < "$TASK_BACKUP" | tr -d ' ')" = 8388608
shasum -a 256 "$TASK_BACKUP" | tee "$TASK_BACKUP.sha256"
