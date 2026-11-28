# BK7258 GC2145 quick start

Build and run the NiceMCU-WB5E Wi-Fi camera from a fresh source checkout.
The validated host is **macOS on Apple Silicon**; the board has **8 MB flash**.
The current reliable video profile is 640×480 H.264 at a requested 15 FPS
(approximately 15.6 capture FPS). Higher-rate options remain experimental.
The requested 20 FPS profile produced user-reported colour degradation and
hiccups almost every second; it is not the recommended operating profile.

**1. Prepare the Mac**

Install Apple's Command Line Tools if Git or `cc` is missing:

```sh
xcode-select --install
```

Install [Python 3 for macOS](https://www.python.org/downloads/macos/) with
`venv` and `pip`, and install
[Docker Desktop for Apple Silicon](https://docs.docker.com/desktop/setup/install/mac-install/).
Start Docker Desktop and wait for its engine to be ready. From the checkout's
root directory, verify:

```sh
git --version
python3 --version
docker info
```

The prebuilt firmware toolchain is Linux amd64, run through Docker's emulation
on Apple Silicon. No custom Dockerfile or native Beken compiler installation
is needed. Downloads require Internet access; the board need not be connected
to build the firmware.

**2. Fetch vendor source and tools**

```sh
./tools/setup.sh
```

This fetches the exact Beken SDK commit
`a4a71ea1482d4c42d0e1bfc4f983b30f529b7be4` into `vendor/bk_avdk_smp`, creates
`.venv`, installs `pyserial==3.5`, and installs checksum-verified tyutool 3.2.10
for macOS arm64. There are no submodules in this SDK revision.

It also pulls `bekencorp/armino-idk:1.5` for `linux/amd64`, pinned to image
digest `sha256:5c85a6428490220c796a77a2d72bd7371be409b55e0f9a1e844a7b7a8066c1ed`.
These versions are shared by setup and build through `tools/versions.sh`.
Setup preserves an existing SDK checkout and refuses a different revision.

**3. Build the firmware**

```sh
./tools/build.sh
shasum -a 256 -c artifacts/firmware.sha256
```

The script generates the embedded web assets, applies the checked SDK I²C
patch, and compiles in Docker. Firmware is copied to
`artifacts/ipcam-all-app.bin`; diagnostics are in `artifacts/build.log`.
Run the same build command after source changes. To force a fresh build,
remove only the generated `projects/ipcam/build/` directory first.

**4. Check wiring and preserve the original flash**

Follow the [corrected wiring guide](docs/wiring.md) before powering the camera.
Connect the board's USB-C port to the Mac with a data cable. Close other serial
consoles, then find the CH340/CH341 port:

```sh
.venv/bin/python tools/serial_console.py --list
```

Use the port reported on your Mac in both commands below. This example uses
`/dev/cu.usbserial-10`; the name can change when reconnecting.

```sh
./tools/backup.sh /dev/cu.usbserial-10
./tools/flash.sh /dev/cu.usbserial-10
```

If the tool waits for the board, press and release RESET/EN while it listens.
Backup reads the full 8 MB and writes `artifacts/factory-flash.bin` plus its
checksum. It refuses to overwrite an existing backup. Flashing requires that
backup and checksums, then writes the built image starting at address zero.
Keep the original backup separately; `artifacts/` is excluded from Git.

On this already-flashed project board, the original backup may already exist.
Keep it and proceed to flashing only if you intend to install the newly built
image. Rebuilding alone does not change the board.

**5. Open live video**

On your phone, join Wi-Fi **BK7258-Camera**, password **camera7258**, and keep
the connection when warned that it has no Internet access.

- Browser: open **http://192.168.4.1/**, select **H.264 / 15 FPS**, then save
  and restart if the active setting differs. Rejoin the Wi-Fi if needed.
- RTSP player: select H.264 first, close browser video, and open
  **rtsp://192.168.4.1:554/live** using **UDP/RTP**. EasyPlayer on iPhone gave
  very low perceived delay, with occasional apparent single-frame skips
  between otherwise smooth frames. RTP over RTSP/TCP is not
  implemented in this build.

The browser uses HTTP/TCP and currently gives the best reported combination
of continuity and responsiveness: approximately 100 ms user-estimated delay.
See the [test results and FPV recommendations](docs/testing-results.md) for
the prototype photo, limitations, UDP tuning ideas and RC car/drone choices.
That report also explains why native WFB-ng radio operation is unsupported on
stock iOS/macOS and how an external Linux receiver can feed an Apple viewer.

**Optional host checks**

Install Node.js and FFmpeg for the browser and decoder checks, and ensure
`cc`, `node` and `ffmpeg` are on `PATH`. No board connection is needed:

```sh
python3 tools/embed_assets.py
python3 tests/test_http.py
python3 tests/test_rtp.py
python3 tests/test_h264_low_delay.py
node tests/test_player.js
cc -std=c11 -Wall -Wextra -Werror -Iprojects/ipcam/ap tests/test_send_budget.c \
  projects/ipcam/ap/rtp_send_budget.c -o artifacts/test-send-budget
artifacts/test-send-budget
```

For build, flash and serial troubleshooting, see [README.md](README.md).
