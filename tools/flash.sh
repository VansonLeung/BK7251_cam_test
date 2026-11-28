#!/usr/bin/env bash
set -euo pipefail
TASK_ROOT="$(cd "$(dirname "$0")/.." && pwd)"
TASK_PORT="${1:-/dev/cu.usbserial-110}"
TASK_IMAGE="$TASK_ROOT/artifacts/ipcam-all-app.bin"
TASK_BACKUP="$TASK_ROOT/artifacts/factory-flash.bin"
TASK_FLASHER="$TASK_ROOT/vendor/tyutool/tyutool_cli"
test -x "$TASK_FLASHER" || { echo 'Run python3 tools/setup_flasher.py first.' >&2; exit 1; }
test -s "$TASK_IMAGE" || { echo 'Build firmware first.' >&2; exit 1; }
test -s "$TASK_BACKUP.sha256" || { echo 'A verified factory backup and its SHA-256 are required.' >&2; exit 1; }
test "$(wc -c < "$TASK_BACKUP" | tr -d ' ')" = 8388608 || {
    echo 'Factory backup must contain the full 8 MB flash.' >&2; exit 1;
}
shasum -a 256 -c "$TASK_ROOT/artifacts/firmware.sha256"
shasum -a 256 -c "$TASK_BACKUP.sha256"
"$TASK_FLASHER" --plain write -d t5ai -p "$TASK_PORT" -b 460800 \
    -s 0x0 -f "$TASK_IMAGE" 2>&1 | tee "$TASK_ROOT/artifacts/flash-write.log"
