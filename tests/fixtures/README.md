# Hardware H.264 test fixtures

These short GC2145 captures were recorded from the project's BK7258 prototype
during the 28 November 2026 tests. They let a fresh checkout run host decoder,
RTP and player tests without a board or untracked artifacts.

- `h264-release-clip.h264`: four frames from the configurable H.264 build,
  used by RTP/RTSP, browser and muxer tests.
- `fpv-board-rtp-verified.h264`: four frames received through the board's RTP
  loopback path before the SPS modification, used to verify the header rewrite
  preserves decoded pixels.

Generated test binaries, reconstructed streams and MP4 files belong in the
ignored `artifacts/` directory. These fixtures establish decoding and transport
behaviour in host tests; they do not measure current Wi-Fi performance.
