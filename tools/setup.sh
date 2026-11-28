#!/usr/bin/env bash
set -euo pipefail
TASK_ROOT="$(cd "$(dirname "$0")/.." && pwd)"
source "$TASK_ROOT/tools/versions.sh"
SDK_PATH="$TASK_ROOT/vendor/bk_avdk_smp"
for TASK_COMMAND in git python3 docker; do
    command -v "$TASK_COMMAND" >/dev/null || {
        echo "Missing $TASK_COMMAND; see QUICK_START.md for prerequisites." >&2
        exit 1
    }
done
if [ "$(uname -s)" != Darwin ] || [ "$(uname -m)" != arm64 ]; then
    echo "This setup includes a macOS arm64 flasher; see QUICK_START.md for host support." >&2
    exit 1
fi
docker info >/dev/null 2>&1 || {
    echo "Start Docker Desktop and wait for its engine, then rerun tools/setup.sh." >&2
    exit 1
}
mkdir -p "$TASK_ROOT/vendor" "$TASK_ROOT/artifacts"
if [ ! -d "$SDK_PATH/.git" ]; then
    if [ -e "$SDK_PATH" ]; then
        echo "SDK path already exists without a Git checkout: $SDK_PATH" >&2
        exit 1
    fi
    git init -q "$SDK_PATH"
    git -C "$SDK_PATH" remote add origin "$IPCAM_SDK_URL"
fi
# An interrupted first fetch can be retried without resetting an existing SDK.
if ! git -C "$SDK_PATH" rev-parse --verify HEAD >/dev/null 2>&1; then
    git -C "$SDK_PATH" fetch --depth 1 origin "$IPCAM_SDK_COMMIT"
    git -C "$SDK_PATH" checkout --detach FETCH_HEAD
fi
if [ "$(git -C "$SDK_PATH" rev-parse HEAD)" != "$IPCAM_SDK_COMMIT" ]; then
    echo "SDK commit differs from the version validated for this project." >&2
    echo "Expected $IPCAM_SDK_COMMIT; preserve local changes before replacing vendor/bk_avdk_smp." >&2
    exit 1
fi
python3 -m venv "$TASK_ROOT/.venv"
"$TASK_ROOT/.venv/bin/python" -m pip install -r "$TASK_ROOT/requirements.txt"
python3 "$TASK_ROOT/tools/setup_flasher.py"
docker pull --platform linux/amd64 "$IPCAM_BUILD_IMAGE"
