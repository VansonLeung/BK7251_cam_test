# BK7258 + GC2145 Wi-Fi IP camera

Firmware for the NiceMCU-WB5E, using Beken Armino SMP `release/v3.1.1.11`
(`a4a71ea1482d4c42d0e1bfc4f983b30f529b7be4`). The board creates its own
Wi-Fi network and serves a browser viewer, MJPEG or H.264 video, and JPEG
snapshots in MJPEG mode.

Start with [QUICK_START.md](QUICK_START.md) for a fresh macOS Apple Silicon
checkout, vendor download, Docker setup, build, backup and first viewing steps.

Follow the [corrected wiring guide](docs/wiring.md) for the BK7258 pin mapping,
camera power connections and wiring diagram.

See the [testing results and FPV recommendations](docs/testing-results.md)
for the prototype photograph, playback comparisons, engineering assessment,
RTP/UDP hiccup improvements, and RC car versus drone usage considerations.

**Configurable camera, 2026-11-28:** the page now lets you select **MJPEG or
H.264** and a requested rate of **10, 15, 20, 25 or 30 FPS**. Save and restart
stores the configuration in the AP's EasyFlash partition. The AP credentials
and address stay the same. Settings can also be changed over USB.

**Previous browser build verification:** safe 10 FPS timing produces about 10.2 FPS; safe 15 FPS
timing produces about 15.6 FPS. H.264 at 15 FPS was captured over USB and decoded
as Baseline H.264, 640×480, without decoder errors and with normal colours.
The same hardware clip was converted using the actual browser muxer and decoded
successfully as fragmented MP4. Two consecutive MCU resets restored H.264 at
about 15.6 FPS with zero rejected frames. The user confirmed that H.264 plays
clearly and continuously on their phone. The browser uses capture timestamps
for playback.

**25 FPS remains experimental on this assembly.** A 20 MHz / PLL85 / FPS30
profile briefly produced 25 FPS with adjusted sampling timing, but this did not
start reliably after reboot. Other faster tests produced no usable frames or
oversized corrupted output. Changing pad drive and the video-engine clock did
not resolve it. The 20/25/30 options are labelled experimental; selecting a
number does not establish that actual capture rate. Use 10 or 15 FPS to recover.
Long-duration and power-cycle reliability have not been established.

The user subsequently tested the requested **20 FPS** profile and reported
**colour degradation and hiccups almost every second**. Actual delivered FPS
was not measured in that observation. Keep **15 FPS** as the current baseline.

The original full 8 MB flash backup and SHA-256 remain in
`artifacts/factory-flash.bin` and `artifacts/factory-flash.bin.sha256`.
USB serial is currently `/dev/cu.usbserial-10`; its name can change after
reconnecting. Subsequent updates write only the AP partition at `0x165000`
after checking that the bootloader/CP prefix is unchanged. The normal
`tools/flash.sh` script still writes the complete camera image.

Previous browser build validation: `artifacts/validation-configurable.json`. That build also
restored H.264 at 15.6 FPS after reset (251 frames, zero rejected).

Evidence: `artifacts/h264-release-clip.h264`, `artifacts/h264-release-ffprobe.json`,
`artifacts/h264-release-player.mp4`, `artifacts/h264-15-frame.png`,
`artifacts/h264-25-edge-probe.log`, `artifacts/h264-25-sync87-boot.log`, and
`artifacts/engine480-probe.log`. The earlier validated 10 FPS binary is preserved
in `artifacts/known-good/ipcam-mjpeg-10fps.bin` with its checksum and validation
record. Its camera configuration is independent of the new stored settings.

The connected USB device was detected as CH340/CH341 `1a86:7523` at
`/dev/cu.usbserial-110`. A reset produced the factory SparkleIOT `Ready` message
at 115200 baud. The bootloader reported primary chip ID `72360101` (shared by
the BK7236/BK7258 family) and JEDEC flash ID `1765c8` (8 MB).

## Wi-Fi FPV and H.264 over RTP

The FPV update provides **`rtsp://192.168.4.1:554/live`**. RTSP negotiates
an H.264 stream carried by **unicast UDP/RTP**. Select H.264 and 15 FPS on the
camera page first; this remains the reliable sensor profile for the present
10 cm Dupont wiring. MJPEG and the browser viewer remain available.

On the phone, join **BK7258-Camera** (`camera7258`), open that RTSP address in
your player, select **UDP**, and reduce the player's network cache to the lowest
value that still plays continuously. RTSP over TCP/interleaved RTP is rejected
with 461. Close or pause the browser video while driving to avoid sending two
copies of the video over Wi-Fi. One RTSP viewer is supported at a time.

The board check received **4 live frames / 39 RTP packets** through lwIP
loopback. All four reconstructed H.264 frames decoded without errors; maximum
application capture-to-send age was 17 ms in that short check. This does not
measure radio or display latency. The user confirmed continuous RTSP playback in iPhone VLC, with about two
seconds of visible delay before receiver-cache tuning. During that Wi-Fi
session, a diagnostic snapshot showed a maximum application send age of 10 ms
and 47 local access-unit send failures over 715 transmitted access units.
Receiver caching and the effect of those send failures require further testing.
See `artifacts/validation-fpv.json` for firmware hash, scope and evidence.

**iPhone VLC latency investigation:** reducing VLC's network cache alone still
left approximately 1–2 seconds of delay, according to the user. The original
BK7258 SPS advertised Baseline level 4.1 with no bitstream restriction. VLC's
H.264 parser can consequently infer a 16-frame reorder depth; its VideoToolbox
path uses that value ([decoder code](https://github.com/videolan/vlc/blob/3.0.x/modules/codec/videotoolbox.m),
[DPB inference](https://github.com/videolan/vlc/blob/3.0.x/modules/packetizer/h264_nal.c)). This is a source-based explanation to test on the phone,
not a measured breakdown of the observed delay.

The latency update explicitly signals `max_num_reorder_frames=0` and
`max_dec_frame_buffering=1` in every supported SPS, matching this encoder's
progressive I/P stream with one reference. It preserves the original level,
timing, HRD, PPS and compressed slices. Strict FFmpeg decoding and per-frame
pixel hashes match the original clip. Unsupported/truncated SPS data is rejected
rather than being assigned unverified limits. A fresh hardware clip also confirms the new VUI values and decodes four frames
without errors. The user reported lower delay after this change, still about one second on
iPhone VLC. A live session also showed local UDP `ENOMEM` failures; this
update adds a bounded retry of locally unaccepted packets.
Current build evidence: `artifacts/validation-fpv-retry.json`; the header-only
build is recorded in `artifacts/validation-fpv-sps.json`; the preceding working
RTP image is preserved at `artifacts/known-good/fpv-rtp-first/firmware.bin`.

The subsequent sender update recovered three packets from local buffer
pressure in one short live iPhone VLC session. That sample recorded 116 complete
access units, one unrecovered local failure, 15.6 FPS capture with zero invalid
frames, and 13 ms maximum application send age. The user reported smooth video
but still about one second of visible delay. The user then compared the same camera in Safari and confirmed it was
noticeably faster. EasyPlayer RTSP was subsequently reported to feel almost
immediate (see below). These observations point to the VLC receive/playback
path as a major remaining source of delay; they do not provide a numerical
ranking of Safari versus EasyPlayer.
Current build evidence: `artifacts/validation-fpv-retry.json`. The user subsequently reported approximately 100 ms browser delay at H.264 /
15 FPS; the measurement method was not specified. A controlled timer test can
make that estimate repeatable.

**iPhone FPV receiver results:** the user subsequently tested **EasyPlayer
RTSP** with `rtsp://192.168.4.1:554/live` and reported almost zero perceived
latency, with occasional brief hiccups. The user clarified that each hiccup
looks like a sudden single-frame skip between otherwise smooth frames,
rather than a prolonged freeze. The missing-frame count and numerical
glass-to-glass latency have not been measured. Keep H.264 / 15 FPS.
The low-latency firmware is preserved with its checksum and validation at
`artifacts/known-good/fpv-easyplayer/`.

The user later reported **approximately 100 ms delay in the browser with
H.264 / 15 FPS**, making the browser a practical option for this FPV setup.
This is the user's approximate observation; the measurement method was not
specified. The latest user comparison found no visible hiccups in browser
H.264/TCP, making it the current baseline for the toy car. EasyPlayer remains
an alternative RTP receiver with very low perceived latency and occasional
hiccups. Keep the current firmware and sensor settings for subsequent
comparisons.

WFB-ng is not a native radio-link option for this stock iPhone/macOS setup;
its supported stack uses Linux and compatible raw Wi-Fi hardware/drivers.
An external Linux receiver can forward recovered video to an Apple device
over ordinary IP. See the [platform explanation and receiver choices](docs/testing-results.md)
for the distinction between native radio support and using a phone or Mac as
a display.

The camera diagnostic after that report showed 15.6 FPS and zero invalid frames
(8,599 captured). The last recorded RTP session was closed at observation and
showed 364 complete access units, nine local send failures and 27 recovered
packets. These failures could produce hiccups, but the receiver attribution and
the timing of the user's hiccups are unconfirmed. Do not attribute every pause
to Wi-Fi, or claim a particular latency from these counters. Retain the working
settings until a live test can isolate the remaining stutter.

In iPhone VLC, use **Settings → Network → Network caching Level → Lowest
latency**, with **Use RTP over RTSP (TCP)** off. Stop and reopen the stream after
changing settings or updating firmware. VLC iOS 3.7.0 maps Lowest latency to
333 ms and defaults to 999 ms ([settings source](https://github.com/videolan/vlc-ios/blob/3.7.0/Resources/iOS/Settings.bundle/Root.inApp.plist)). Newer source also includes a Custom option with
a 100 ms minimum; use it if present. These cache values do not include the
sensor, decoder or display delay.

Sources: [VLC iOS 3.7.0 cache options](https://github.com/videolan/vlc-ios/blob/3.7.0/Resources/iOS/Settings.bundle/Root.inApp.plist),
[VLC H.264 DPB inference](https://github.com/videolan/vlc/blob/3.0.x/modules/packetizer/h264_nal.c),
[VideoToolbox reorder configuration](https://github.com/videolan/vlc/blob/3.0.x/modules/codec/videotoolbox.m).

The firmware sends each encoded access unit immediately, with a 90 kHz RTP
clock, payload type 96, single-NAL packets or FU-A fragmentation, and a maximum
UDP payload of 1200 bytes. There is no RTP retransmission queue. If a UDP datagram has not been accepted
locally because of buffer pressure, the sender yields and retries within an
8 ms per-packet window, still bounded by the 120 ms access-unit age checks.
Accepted datagrams are never resent. An unrecovered local send failure
abandons the remaining access unit and waits for an IDR; RTCP PLI also
requests an IDR. Periodic RTCP SR/SDES and teardown BYE are included. RTCP NTP
uses uptime because the camera has no wall-clock synchronization. The H.264
payload follows [RFC 6184](https://www.rfc-editor.org/rfc/rfc6184).

Buffer reductions:

- Encoded-frame history reduced from eight to three frames; consumers never
  wait for that history to fill. Frames older than 120 ms at application copy
  time are skipped and decoding resumes at a fresh IDR.
- GOP shortened from 25 to eight frames (about half a second at 15.6 FPS), with
  on-demand IDRs rate-limited to one every 250 ms.
- RTP uses nonblocking send attempts with an access-unit age check before each
  packet and a short local-buffer retry budget.
  TCP browser streams use TCP_NODELAY and a 200 ms send timeout.
- Browser muxing submits each frame immediately, removing one frame of
  lookahead. Its append queue is bounded at three fragments, and the player
  seeks toward live if its buffered lead exceeds 250 ms.

These are application limits, **not a 120 ms glass-to-glass latency claim**.
The sensor, encoder, Wi-Fi driver, receiver jitter buffer, decoder and display
also contribute delay. The page's capture FPS and RTP send-age counters are
not end-to-end measurements. Reliable 25/30 FPS has not been achieved on this
assembly. RC steering/motor control is outside this video firmware.

The packetizer follows [RFC 6184](https://www.rfc-editor.org/rfc/rfc6184);
RTP/RTCP header and reporting fields follow [RFC 3550](https://www.rfc-editor.org/rfc/rfc3550).
This is a small live-video server, not a complete RTSP/RTCP implementation.

For a computer already connected to the camera AP, start with this FFplay
comparison command. Keep **H.264 / 15 FPS** selected and close other video
viewers before testing:

```sh
ffplay -rtsp_transport udp -fflags nobuffer -flags low_delay \
  -max_delay 0 -reorder_queue_size 0 \
  -analyzeduration 0 -probesize 32768 \
  -an -sync video -framedrop \
  'rtsp://192.168.4.1:554/live'
```

The previous command without `-sync video` produced up to approximately one
second of delay by user report, despite disabling RTP reordering. `-an`
disables audio, and `-sync video` selects video as the playback clock. FFplay
can otherwise fall back to an external clock for a video-only stream and slow
playback when its queues are thin. This is a plausible contributor to test;
the revised command has not yet been confirmed to reduce delay on this setup.
[FFplay clock implementation](https://github.com/FFmpeg/FFmpeg/blob/n8.1.2/fftools/ffplay.c#L1384-L1428).

Fully close and reopen FFplay for each comparison. Check motion immediately
after opening and after about 30 seconds to distinguish an initial offset
from delay that grows during playback.

After establishing the baseline delay, try this **30 ms RTP reordering
window** to compare hiccup frequency against responsiveness:

```sh
ffplay -rtsp_transport udp -fflags nobuffer -flags low_delay \
  -max_delay 30000 -reorder_queue_size 64 \
  -analyzeduration 0 -probesize 32768 \
  -an -sync video -framedrop \
  'rtsp://192.168.4.1:554/live'
```

`-max_delay` is in microseconds: use `20000`, `30000` or `50000` for a
20, 30 or 50 ms experiment. `-reorder_queue_size 64` permits up to 64 RTP
packets, not 64 frames. This allows a short wait for missing sequence numbers;
it does not impose a fixed playback delay or bound total camera-to-screen
latency. It may help late or out-of-order packets, but cannot recover packets
that never arrive. `-framedrop` still permits dropping late video frames to
stay in sync. [FFmpeg RTSP options](https://ffmpeg.org/ffmpeg-protocols.html#rtsp),
[FFplay frame dropping](https://ffmpeg.org/ffplay.html#Advanced-options).

For a repeatable latency measurement, open `tools/latency_target.html` in a
browser on this computer (`open tools/latency_target.html`), then put that
running millisecond timer in the
camera's view and photograph the original timer and receiving screen together.
Compare multiple samples, including during steering movement and after a brief
Wi-Fi obstruction. Verify that the player returns to live rather than replaying
old video. Do this before judging the video suitable for driving the car.

USB diagnostics (no Mac Wi-Fi changes):

```sh
# Report capture counters and RTP sender counters/application send age:
.venv/bin/python tools/serial_console.py --port /dev/cu.usbserial-10 \
  --command 'ap_cmd cam_diag' --seconds 3

# Receive four real camera frames through the board's RTSP/RTP loopback path,
# reconstruct Annex-B, then export through USB for decoding:
.venv/bin/python tools/capture_h264.py --port /dev/cu.usbserial-10 \
  --rtp-loopback --output artifacts/fpv-board-rtp.h264
ffmpeg -v error -xerror -i artifacts/fpv-board-rtp.h264 -f null -

# Host packet/RTSP tests, including FFmpeg decoding a real camera clip via UDP:
python3 tests/test_rtp.py
```

The loopback check exercises the camera, packetizer and lwIP socket path. It
does not exercise Wi-Fi reception. `/status` includes `rtp_active`, `rtp_frames`,
`rtp_packets`, `rtp_dropped`, `rtp_max_send_age_ms`, `rtp_send_errors`,
`rtp_age_drops`, `rtp_last_errno`, `rtp_send_retries` and `rtp_recovered_packets`
for the current/last RTSP
session. A dropped count is a local send failure, not measured over-air loss.
The previous working configurable H.264 binary and source snapshot are in
`artifacts/known-good/configurable-h264/`.

## Correct the wiring first

The supplied schematic uses the wrong pins for the BK7258 DVP hardware.
Follow [the corrected wiring guide](docs/wiring.md). Software I²C keeps
SDA=P21 and SCL=P22. RESET=P23 and PWDN=P24 also stay as drawn.
Power off before moving wires.

## Intended first-run behavior

After a successful build and flash:

1. Power the board and connect to Wi-Fi **BK7258-Camera**.
2. Enter password **camera7258**.
3. Open **http://192.168.4.1/** in a browser. Accept staying connected to a
   Wi-Fi network without Internet if the phone asks.

| URL | Function |
| --- | --- |
| `/` | Live view, pause/resume and snapshot link |
| `/stream` | HTTP multipart MJPEG |
| `/snapshot.jpg` | One JPEG frame; 409 in H.264 mode, 503 if no frame arrives in 5 seconds |
| `/status`, `/config` | JSON configuration, measured FPS and counters |
| `/stream.h264` | Raw Annex-B H.264 over HTTP, when H.264 is selected |
| `/stream.avc` | Framed H.264 with capture timestamps for the browser player |
| `POST /config?codec=...&fps=...` | Save settings and restart |

Capture is fixed at **640×480**; codec and frame-rate timing are selected in
the page and applied by restarting the camera. The old 50 ms HTTP delay was
removed. MJPEG sends the newest frame; H.264 keeps an ordered three-frame history,
starts viewers at an IDR, and resynchronizes at an IDR if a viewer falls behind.
Network clients use private copies and socket timeouts. At most three HTTP
connections are accepted.

H.264 browser playback uses MediaSource/ManagedMediaSource and a local Annex-B
to fragmented MP4 muxer. No Internet scripts are required. Browsers without a
compatible H.264 MediaSource implementation should use MJPEG or a compatible
external player. Raw Annex-B has no transport timestamps; the browser's framed
endpoint carries actual capture timestamps. RTSP over UDP/RTP is available at `/live` on port 554. ONVIF, audio and
recording to flash are not implemented.

### Configuration API and USB recovery

```sh
# From a computer connected to the camera AP:
curl -X POST 'http://192.168.4.1/config?codec=h264&fps=15'
curl http://192.168.4.1/status

# USB recovery without changing this Mac's Wi-Fi:
.venv/bin/python tools/serial_console.py --port /dev/cu.usbserial-10 \
  --command 'ap_cmd cam_config mjpeg 10' --seconds 12
```

`POST /config` validates the codec and rate, saves once, returns HTTP 202, and
restarts after about 1.2 seconds. Reconnect to the same AP if necessary. Invalid
settings return 400; saving/restart failures return 503. `GET /config` reports
the active configuration with the same fields as `/status`: `codec`,
`target_fps`, measured `fps_x10`, `frames`, `invalid`, `camera_error`, dimensions,
and sensor clock values. A saved setting becomes active after reboot.

| Rate selection | Sensor table | MCLK | PLL / sync | Hardware result |
| --- | --- | --- | --- | --- |
| 10 | FPS20 | 15 MHz | 84 / 03 | ~10.2 FPS |
| 15 | FPS30 | 15 MHz | 84 / 03 | ~15.6 FPS |
| 20 | FPS30 | 16 MHz | 85 / 87 | User reports colour degradation and hiccups almost every second |
| 25 | FPS30 | 20 MHz | 85 / 87 | Transient 25 FPS; unreliable startup |
| 30 | FPS30 | 24 MHz | 85 / 87 | Experimental; not verified |

These are empirical profiles for this camera, not universal GC2145 settings.
The software I²C error-reporting patch remains applied. The selected H.264 VUI
rate is restored after encoder recovery; measured rate is reported separately.

The Wi-Fi password is a development default in `ipcam.h`. HTTP has no separate
login. This version is intended for direct local Wi-Fi viewing.

## Build on this Mac

The supported setup and flashing scripts target **macOS on Apple Silicon**.
Install Git and the C compiler through Apple's Command Line Tools
(`xcode-select --install`, if missing),
[Python 3 for macOS](https://www.python.org/downloads/macos/) with `venv`/`pip`, and
[Docker Desktop for Apple Silicon](https://docs.docker.com/desktop/setup/install/mac-install/).
Start Docker Desktop and wait until `docker info` succeeds. The firmware
toolchain runs inside a Linux x86 container using `--platform linux/amd64`;
it is not installed into the host Python environment. No custom Docker image
build or host SDK setup script is required.

From the repository root:

```sh
git --version
python3 --version
docker info
./tools/setup.sh
./tools/build.sh
```

`tools/setup.sh` performs all dependency downloads:

- Fetches Beken's Armino SMP source into `vendor/bk_avdk_smp` at commit
  `a4a71ea1482d4c42d0e1bfc4f983b30f529b7be4`, validated from
  `release/v3.1.1.11`. It fetches the exact commit rather than following a
  moving branch. This SDK revision has no Git submodules to initialize.
- Creates `.venv` and installs `pyserial==3.5` from `requirements.txt`.
- Downloads the macOS arm64 tyutool 3.2.10 release, verifies its archive
  SHA-256, and installs it at `vendor/tyutool/tyutool_cli`.
- Pulls the validated `bekencorp/armino-idk:1.5` Linux amd64 image, pinned to
  digest `sha256:5c85a6428490220c796a77a2d72bd7371be409b55e0f9a1e844a7b7a8066c1ed`.

Shared versions are defined in `tools/versions.sh`. Setup needs Internet
access to GitHub, PyPI and Docker Hub. It can be rerun with the correct SDK
already present; it refuses a different SDK revision without resetting local
changes. Preserve any vendor modifications before replacing a mismatched
checkout. Other hosts need a matching flasher installer and have not been
validated by these setup scripts.

On 28 November 2026, setup and the complete Docker build passed from a clean
snapshot of the staged repository files, with a fresh SDK fetch and virtual
environment. Host HTTP, RTP/RTSP, H.264, UDP send-budget and browser checks
also passed using tracked fixtures. See the [build validation record](docs/evidence/build-validation.json).
This validation did not flash the board.

`tools/build.sh` verifies the SDK revision, generates `web_assets.h` from the
HTML/JavaScript sources, applies `tools/patches/sim-i2c-return-errors.patch`
idempotently, and runs `make bk7258 SDK_DIR=/armino` in Docker. The SDK is
mounted at `/armino` and this repository's `projects/` at `/projects`.
The build produces:

| Output | Purpose |
| --- | --- |
| `projects/ipcam/build/bk7258/ipcam/package/all-app.bin` | SDK package |
| `artifacts/ipcam-all-app.bin` | Firmware copy used by `flash.sh` |
| `artifacts/firmware.sha256` | Firmware checksum |
| `artifacts/build.log` | Build diagnostics |

The script stops on build errors. A successful compile does not establish
camera capture quality or phone playback performance. To force a fresh build,
remove only the generated `projects/ipcam/build/` directory and rerun
`./tools/build.sh`; this does not erase the board or its saved settings.

If Docker reports `exec format error`, confirm Linux amd64 emulation works
in Docker Desktop. If macOS denies a bind mount, allow Docker to access the
repository directory. Do not run the vendor Linux environment installer with
`sudo` on macOS; the container already supplies the firmware build environment.

The AP and CP configurations and partition layout start from Beken's
`dvp_example`. This layout expects **8 MB flash**. Confirm the physical module
variant and PSRAM before flashing. The final flash sectors at `0x7fe000` and
`0x7ff000` contain RF/network data in this layout.

## Flash and inspect

This workspace uses the vendor-supported
[tyutool T5AI/BK7258 backend](https://github.com/tuya/tyutool/blob/v3.2.10/docs/cli.md),
version 3.2.10, on macOS arm64. `tools/setup_flasher.py` verifies its release
archive SHA-256 before installing the binary under `vendor/tyutool/`.
Transfer speed is 460800 baud; the initial bootloader handshake is 115200 baud.

Read a full backup before flashing, while the serial console is closed:

```sh
.venv/bin/python tools/serial_console.py --list
# Replace the port below with the CH340/CH341 port reported on your Mac.
./tools/backup.sh /dev/cu.usbserial-10
./tools/flash.sh /dev/cu.usbserial-10
```

The scripts' fallback port is `/dev/cu.usbserial-110`; passing the current
port explicitly avoids relying on that historical device name. If the download
tool waits for the board, press and release RESET/EN while it is listening.

The T5AI reader checks each sector against the device CRC. `flash.sh` requires
the full 8 MB backup, verifies both file hashes, and writes only the camera
image's address range from zero. It does not perform a whole-chip erase.
Keep the original backup; it can contain device-specific factory data.

After the first boot, a readback of `0x7fe000..0x7fffff` differs from the factory
backup in 16 bytes, all at previously erased locations: ten bytes at
`0x7fee00..0x7fee09` and six at `0x7ff000..0x7ff005`. All other bytes in these
sectors match. These changes occurred outside the firmware write range after
boot; the complete original data remains in the factory backup. Evidence is
in `artifacts/calibration-after.bin` and `artifacts/calibration-read.log`.

Beken documents [BKFIL web flashing](https://connect.aclsemi.com/) and its
[local BKFIL tool](https://dl.bekencorp.com/tools/bkfil/v4). The SDK README links
these tools for `all-app.bin` packages. Back up the original flash and calibration
data first; use the BK7258 target and retain the calibration sectors. The camera firmware has been written with the T5AI backend described above.

The CH340 serial bridge uses BK7258 UART0 (RX=P10, TX=P11), separate from DVP.
This project's console is configured for UART0. Existing factory firmware can
use a different UART; a silent CH340 connection does not establish a board fault.

```sh
.venv/bin/python tools/serial_console.py --list
.venv/bin/python tools/serial_console.py --seconds 30
.venv/bin/python tools/serial_console.py --reset --seconds 45 --output artifacts/ipcam-boot.log
```

Press board RESET during capture to obtain a boot log. The capture tool leaves
DTR/RTS deasserted by default, writes no flash and sends no CLI command unless
`--command` is supplied. `--reset` pulses RTS for 300 ms while already listening,
so early boot messages can be captured. Close the serial console before flashing.


USB-only diagnostics (close other serial tools first):

```sh
.venv/bin/python tools/serial_console.py --port /dev/cu.usbserial-10 --command 'ap_cmd cam_diag' --seconds 3
.venv/bin/python tools/capture_jpeg.py --output artifacts/camera-check.jpg
```

`capture_jpeg.py` finds a single CH340/CH341 automatically, requires a fresh
frame and validates the serial transfer’s byte count and JPEG markers. It does
not change the Mac’s Wi-Fi. `cam_dump` exports a private copy in paced Base64
chunks. `cam_diag [sync-hex]`, `cam_clock 24|20|16|15`, `cam_reg reg [value]`,
and `cam_pins`, `cam_engine 120|240|480`, and `cam_config` are development commands accessible over USB serial. Sensor
register writes are limited to reversible timing, drive, format and test-pattern
settings. Reset restores the saved configuration. `cam_config mjpeg 10` restores
the safe MJPEG profile even when a faster profile produces no frames.

`tools/build.sh` applies the checked patch
`tools/patches/sim-i2c-return-errors.patch` idempotently. The SDK's non-V3
simulated I²C memory wrappers otherwise discard transfer failures and always
return success. The camera logs failed sensor writes through a linker wrapper;
this diagnostic does not alter register values or retry transfers.

## Tests and implementation

Host tests require Apple's Command Line Tools (`cc`), Python 3, Node.js and
FFmpeg on `PATH`. Node.js and FFmpeg are optional for building firmware, but
required for the browser/decoder tests below. The small hardware H.264 fixtures
are tracked in `tests/fixtures/`; tests generate their outputs in `artifacts/`.

```sh
python3 tools/embed_assets.py
python3 tests/test_http.py
```

The tests compile the **actual firmware HTTP server** with a POSIX thread/socket
shim and synthetic frame bytes. They cover fragmented requests, HTTP routes,
snapshot lengths, multipart boundaries, concurrent status requests and missing
camera responses. They do not verify Wi-Fi, the Beken RTOS, valid JPEG encoding,
sensor detection or physical capture.

`ap_main.c` starts the access point and application; `camera.c` uses the vendor
GC2145 driver and JPEG or H.264 encoder, drains the bounded DVP frame queue,
and keeps the latest JPEG or bounded H.264 frame history. `http_server.c` and
`rtsp_server.c` serve private frame copies so network clients cannot hold the
camera's DMA buffers. The imported `dvp_frame_list.c/.h`
retain Beken's Apache-2.0 notice. The CP starts the AP multimedia cores.

## Sources

- [Beken Armino SMP SDK](https://github.com/bekencorp/bk_avdk_smp/tree/release/v3.1.1.11)
- [BK7258 GPIO alternate-function map](https://github.com/bekencorp/bk_avdk_smp/blob/release/v3.1.1.11/ap/middleware/soc/bk7258_ap/soc/gpio_map.h)
- [DVP camera configuration and default pin assignments](https://github.com/bekencorp/bk_avdk_smp/blob/release/v3.1.1.11/ap/include/components/dvp_camera_types.h)
- [GC2145 driver](https://github.com/bekencorp/bk_avdk_smp/blob/release/v3.1.1.11/ap/components/bk_peripheral/src/dvp/dvp_gc2145.c)
- [Vendor DVP example](https://github.com/bekencorp/bk_avdk_smp/tree/release/v3.1.1.11/projects/dvp_example)

H.264 USB validation (close other serial tools and leave the phone settings
unchanged until export finishes):

```sh
.venv/bin/python tools/capture_h264.py --frames 8 --output artifacts/check.h264
ffmpeg -v error -xerror -err_detect explode -i artifacts/check.h264 -f null -
node tests/test_mux.js artifacts/check.h264 artifacts/check.mp4 15
ffmpeg -v error -xerror -err_detect explode -i artifacts/check.mp4 -f null -
```

The USB clip is bounded to 256 KiB. Select a short frame count for busy scenes;
incomplete clips and serial transfers are rejected. The HTTP tests exercise the
real C server with synthetic camera frames, including configuration validation,
codec conflicts and H.264 packet framing. The muxer test uses real H.264 data;
neither host test measures Wi-Fi throughput or phone rendering speed.

For a browser muxer check without a connected board:

```sh
mkdir -p artifacts
node tests/test_mux.js tests/fixtures/h264-release-clip.h264 artifacts/fixture.mp4 15
ffmpeg -v error -xerror -i artifacts/fixture.mp4 -f null -
```

FPV transport checks:

```sh
mkdir -p artifacts
python3 tests/test_rtp.py
python3 tests/test_h264_low_delay.py
cc -std=c11 -Wall -Wextra -Werror -Iprojects/ipcam/ap tests/test_send_budget.c \
  projects/ipcam/ap/rtp_send_budget.c -o artifacts/test-send-budget
artifacts/test-send-budget
node tests/test_player.js
# Real sensor -> encoder -> board RTSP/RTP -> loopback receiver -> USB Annex-B:
.venv/bin/python tools/capture_h264.py --port /dev/cu.usbserial-10 \
  --rtp-loopback --output artifacts/fpv-board-rtp-verified.h264
ffmpeg -hide_banner -loglevel error -xerror -f h264 \
  -i artifacts/fpv-board-rtp-verified.h264 -f null -
```

The loopback probe temporarily takes the sole RTSP slot; close the phone RTSP
player before running it. It is a diagnostic, not a substitute for a wireless
latency test. The preceding working configurable H.264 image and its validation
are saved under `artifacts/known-good/configurable-h264/`.

## Repository contents

Git tracks the application source, SDK patch, scripts, test fixtures, wiring
guide, prototype photograph and test summary. `vendor/`, `.venv/`, generated
web assets, `projects/ipcam/build/`, and `artifacts/` are ignored. Setup fetches
vendor dependencies; the build regenerates web assets and firmware.

Historical validation snapshots are retained under `docs/evidence/`. The full
logs, firmware images, local research and device-specific factory backup under
`artifacts/` remain local and are not included in a clone. Archive factory
backups separately; a fresh clone cannot restore another board's factory data.
