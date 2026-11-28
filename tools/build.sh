#!/usr/bin/env bash
set -euo pipefail
TASK_ROOT="$(cd "$(dirname "$0")/.." && pwd)"
source "$TASK_ROOT/tools/versions.sh"
test -f "$TASK_ROOT/vendor/bk_avdk_smp/Makefile" || {
    echo "Run tools/setup.sh first." >&2; exit 1;
}
if [ "$(git -C "$TASK_ROOT/vendor/bk_avdk_smp" rev-parse HEAD)" != "$IPCAM_SDK_COMMIT" ]; then
    echo "SDK commit differs from $IPCAM_SDK_COMMIT; run tools/setup.sh." >&2
    exit 1
fi
docker info >/dev/null 2>&1 || {
    echo "Start Docker Desktop before building." >&2; exit 1;
}
mkdir -p "$TASK_ROOT/artifacts"
python3 "$TASK_ROOT/tools/embed_assets.py"
TASK_PATCH="$TASK_ROOT/tools/patches/sim-i2c-return-errors.patch"
if git -C "$TASK_ROOT/vendor/bk_avdk_smp" apply --check "$TASK_PATCH" 2>/dev/null; then
    git -C "$TASK_ROOT/vendor/bk_avdk_smp" apply "$TASK_PATCH"
else
    git -C "$TASK_ROOT/vendor/bk_avdk_smp" apply --reverse --check "$TASK_PATCH"
fi
docker run --rm --platform linux/amd64 \
    -v "$TASK_ROOT/vendor/bk_avdk_smp:/armino" \
    -v "$TASK_ROOT/projects:/projects" \
    -w /projects/ipcam \
    "$IPCAM_BUILD_IMAGE" make bk7258 SDK_DIR=/armino \
    2>&1 | tee "$TASK_ROOT/artifacts/build.log"
FIRMWARE="$TASK_ROOT/projects/ipcam/build/bk7258/ipcam/package/all-app.bin"
test -s "$FIRMWARE"
cp "$FIRMWARE" "$TASK_ROOT/artifacts/ipcam-all-app.bin"
shasum -a 256 "$TASK_ROOT/artifacts/ipcam-all-app.bin" | tee "$TASK_ROOT/artifacts/firmware.sha256"
