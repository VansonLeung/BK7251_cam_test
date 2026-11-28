# BK7258 GC2145 WiFi FPV test results

Updated 2026-11-28, Hong Kong time.

The BK7258 NiceMCU-WB5E and GC2145 form a working low-latency Wi-Fi FPV
prototype. The strongest overall result is browser H.264 over HTTP/TCP at
640×480 and a requested 15 FPS: the user reported approximately 100 ms delay
and no visible hiccups in the latest comparison. EasyPlayer RTSP provides very
low perceived delay over RTP/UDP, with occasional brief interruptions.
The user subsequently reported colour degradation and hiccups almost every
second with the requested 20 FPS profile; retain 15 FPS as the baseline.

**Test hardware**

![BK7258 and GC2145 prototype with camera adapter, breadboard and jumper wiring](images/IMG_5815.JPG)

The user-supplied photograph records the physical prototype, including the
camera adapter, development board, breadboard and jumper wiring. Individual
pin connections and supply voltages should be checked against the
[corrected wiring guide](wiring.md); the photograph alone does not verify them.

The assembly uses approximately 10 cm Dupont camera wires and a direct
connection from the iPhone to the board's `BK7258-Camera` Wi-Fi network.
The stable 15 FPS baseline uses a 15 MHz camera clock. Browser playback is
available at
`http://192.168.4.1/`; the RTSP address is
`rtsp://192.168.4.1:554/live`.

**Playback results**

| Receiver and video path | User-observed delay | Playback result |
| --- | --- | --- |
| iPhone browser, H.264 over HTTP/TCP, 640×480, requested 15 FPS | Approximately 100 ms | Clear and continuous; no hiccups observed in the latest comparison |
| iPhone EasyPlayer RTSP, H.264 over RTP/UDP | Almost immediate by perception; no numerical measurement | Occasional sudden skips, appearing as one missing frame between otherwise smooth frames |
| iPhone VLC, H.264 over RTP/UDP | Initially about 2 seconds; about 1 second after low-delay changes, with Lowest latency selected | Smooth, but visibly delayed |
| Requested 20 FPS profile; viewer and transport not separately identified for this observation | Not measured | Colour degradation and hiccups almost every second; unsuitable as the current FPV baseline |
| Experimental higher-rate profiles | No dependable operating point established | A transient 25 FPS result did not start reliably after reboot; reliable 25/30 FPS remains unachieved |

The latency figures are user estimates, with no controlled camera-to-screen
measurement method recorded. EasyPlayer's qualitative result cannot be ranked
numerically against the browser's approximately 100 ms estimate. In this build,
RTSP negotiates RTP over UDP; RTP interleaved over RTSP/TCP is not implemented.

The EasyPlayer skip description is a visual observation, not a counted frame
loss measurement. It distinguishes a brief discontinuity in otherwise smooth
motion from a prolonged playback freeze. The actual capture/display FPS at the
20 FPS setting was not recorded, so the selected rate must not be treated as
20 delivered FPS. The [follow-up observations](evidence/playback-followup.json)
record these distinctions separately from the earlier firmware counters.

**Firmware and decoder evidence**

- At the requested 15 FPS setting, the firmware measured approximately
  **15.6 capture FPS**. A diagnostic snapshot recorded **8,599 captured frames
  with zero frames flagged invalid** by the firmware. These checks do not
  establish that every frame reached or displayed on the phone.
- Captured hardware H.264 samples passed strict decoder checks. Four frames
  from the preceding build with the same SPS modification decoded correctly;
  decoded pixel hashes before and after that modification were identical.
  The stream signals zero frame reordering and a one-frame decoded buffer.
- Recorded software checks passed: nine HTTP cases, six RTP/RTSP cases, three
  H.264 header cases, eight local-send-budget scenarios, and the browser check
  that the first frame is submitted without waiting for the next frame.
- The last recorded, already-closed RTP session contained 364 complete access
  units, nine local send failures and 27 recovered packets. The receiver was
  unconfirmed. These counters demonstrate local send pressure, not measured
  over-air loss or a proven cause of EasyPlayer's interruptions.

Evidence snapshots are preserved in the [current validation record](evidence/validation-fpv-retry.json),
[H.264 header and decoder validation](evidence/validation-fpv-sps.json), and
[earlier configurable-camera validation](evidence/validation-configurable.json).
Full logs and firmware backups remain in the local, Git-ignored `artifacts/`
directory; the snapshots retain the recorded counters and artifact names.

**Engineering assessment**

The results support a credible proof of concept for responsive Wi-Fi video
and justify controlled trials on a slow RC toy car. Browser H.264/15 FPS is
the current baseline because it combines low reported delay with the best
reported continuity.

The 20 FPS observation fails both image-quality and continuity expectations.
Possible causes include sensitivity to the faster sensor/DVP timing, encoder
or sender pressure, and receiver handling of damaged or late pictures. The
colour change alone cannot distinguish these causes or establish a Wi-Fi
fault. Compare the same scene and receiver at 15 versus 20 FPS while recording
capture health, sender pressure and decoded samples before choosing a remedy.

At 15.6 FPS, each frame interval is approximately 64 ms. An overall delay around
100 ms is technically plausible with short processing and playback queues;
it is not a verified maximum. The substantial difference between VLC and
EasyPlayer strongly suggests that receiver buffering contributes materially
to delay, rather than H.264 imposing an unavoidable one-second latency.

The browser's smoother TCP result is consistent with TCP's reliable, ordered
delivery and retransmission. Recovery can also stall playback on a degraded
link. RTP does not itself guarantee delivery quality. Because these tests
used different receiving applications, they do not isolate transport as the
only cause of the difference. [TCP specification](https://www.rfc-editor.org/rfc/rfc9293.html),
[RTP specification](https://www.rfc-editor.org/rfc/rfc3550.html).

**Suggested improvements for RTP over UDP**

| Order | Action to evaluate | Expected benefit and trade-off |
| --- | --- | --- |
| 1 | Use one active viewer; fully close browser video while testing EasyPlayer | Removes competing video traffic and makes measurements easier to interpret |
| 2 | Reduce encoded bitrate incrementally while retaining 640×480/15 FPS | Creates transmit-buffer and bandwidth headroom, at some cost to image detail; may require firmware controls |
| 3 | Add short, bounded packet pacing and compare sender counters | May reduce packet bursts and local buffer exhaustion; pacing must remain within the frame deadline |
| 4 | Try a small receiver jitter buffer, if the app exposes it | An initial 20–50 ms experiment may absorb brief timing variation, while adding delay; this is a tuning range, not a guaranteed optimum |
| 5 | Verify loss recovery through a fresh IDR and available SPS/PPS parameter sets | Restores a valid decoding reference after loss; excessive IDR frequency can increase bursts and bandwidth |
| 6 | Compare antenna placement and motor-off versus motor-on operation | Helps distinguish RF interference, power disturbances and camera capture faults from streaming faults |

Local UDP buffer pressure makes bitrate headroom and bounded pacing worthwhile
first firmware experiments. Correlate the time of each visible interruption
with local send errors, frame age and receiver packet-loss reports where
available. A clean camera capture counter alone cannot identify network or
decoder failures.

An apparent single-frame skip can result from a missing or late encoded
picture, decoder recovery, or the player's decision to discard a late picture
to stay live. It does not establish that exactly one RTP packet was lost:
one H.264 picture may span many packets. Compare RTP sequence gaps with
decoder/display counters to distinguish these possibilities. A larger jitter
buffer may smooth timing variation but cannot recreate lost data by itself.

Current protections already include a maximum UDP payload of 1,200 bytes,
an eight-frame GOP, stale-frame checks, RTCP PLI handling, and retries of
locally unaccepted packets for up to 8 ms per packet. Access-unit age checks
use a 120 ms limit. These limits describe application handling; driver queues,
radio delivery and receiver playback remain outside that timing bound.
Accepted datagrams are not retransmitted by this application. Preserve these
protections while tuning rather than indiscriminately enlarging buffers or
increasing FPS.

H.264 prediction can propagate damage beyond a lost packet. RTCP Picture Loss
Indication can request a decoder refresh, and SPS/PPS parameter sets must be
available for the fresh IDR. Actual recovery depends on receiver support and
successful delivery. [H.264 RTP recovery procedures](https://www.rfc-editor.org/rfc/rfc6184.html#section-8.5),
[RTCP Picture Loss Indication](https://www.rfc-editor.org/rfc/rfc4585.html#section-6.3.1).

FEC or selective retransmission would require compatible receiver support and
additional bandwidth. Consider them only after measuring loss and available
headroom. Retransmission is useful only if the repaired data can arrive before
its playback deadline; FEC is not a drop-in setting for the current EasyPlayer
path.

**Choosing a configuration for the application**

| Usage or condition | Suggested direction | Deciding factors |
| --- | --- | --- |
| Slow RC toy car nearby, with clean Wi-Fi | Current browser H.264/TCP at 15 FPS | Best demonstrated balance of response and continuity |
| Toy car using EasyPlayer with occasional interruptions | Retain 15 FPS; evaluate bitrate reduction, bounded pacing and modest receiver buffering | Hiccup frequency, delay variation, recovery time and image detail |
| Congested Wi-Fi or increasing distance | Reduce video load and compare both paths at the intended range | Worst stalls and return to live, rather than average latency alone |
| Monitoring or recording | Allow more buffering when continuity matters more than immediate response | Picture detail, uninterrupted playback and storage needs; recording requires an external receiver or further implementation |
| Drone with a secondary observation camera | Evaluate this prototype experimentally | Antenna orientation, coverage, vibration, power and motor interference |
| Drone flown primarily through the video feed | Current build is not yet qualified | Bounded picture age, dependable motion updates, fast loss recovery and validated coverage |
| Fast RC car or racing drone | Evaluate a purpose-built FPV link | Reliable 15 FPS and unmeasured worst-case stalls currently limit this prototype |

**WFB-ng limitations on iOS and macOS**

Stock iOS and macOS cannot serve as supported native WFB-ng radio endpoints
using their built-in Wi-Fi. This is a radio-driver and software-support
limitation, not an H.264 decoding limitation. WFB-ng's supported stack is
Linux-based, with compatible Wi-Fi hardware and drivers. Its radio link uses
raw 802.11 frames without normal access-point association, with monitor-mode
reception and packet injection for transmission. Receive-only operation does
not itself require injection. [WFB-ng supported platforms](https://github.com/svpcom/wfb-ng/releases),
[radio hardware requirements](https://github.com/svpcom/wfb-ng/wiki/WiFi-hardware),
[PX4 radio-link explanation](https://docs.px4.io/main/en/companion_computer/video_streaming_wfb_ng_wifi).

For an ordinary iOS app, Apple's public Wi-Fi APIs provide defined accessory,
network-joining and peer-networking functions, rather than the arbitrary
monitor/injection control needed for this radio stack. Wi-Fi Aware or Apple
peer-to-peer networking is not WFB-ng. My engineering conclusion is that an
iPhone should remain an IP video receiver in this design, rather than being
treated as the raw-radio endpoint. [Apple iOS Wi-Fi API overview](https://developer.apple.com/documentation/technotes/tn3111-ios-wifi-api-overview).

macOS does provide low-level Wi-Fi capture for diagnostics on supported
hardware. That capability does not supply a supported WFB-ng port or the
Linux radio-driver stack. Merely installing a player, attaching a generic USB
Wi-Fi dongle, or running Docker with ordinary virtual networking does not
establish WFB-ng radio compatibility. This is a current support assessment,
not a claim that all future ports or custom hardware are impossible.
[Apple Wi-Fi packet tracing](https://developer.apple.com/documentation/network/recording-a-wi-fi-packet-trace).

An iPhone or Mac can still display video from an external Linux WFB-ng ground
receiver that forwards the recovered stream over ordinary IP, using a
compatible player and stream format. The extra forwarding and playback path
needs its own latency test. A Linux VM with a compatible adapter passed
directly to it would likewise be a separate Linux-radio arrangement, not
native macOS support, and has not been validated here.

The BK7258 firmware currently implements a conventional Wi-Fi AP and IP
streaming, not a WFB-ng transmitter. Adopting WFB-ng would therefore require
compatible equipment on the vehicle side as well as the ground side. For the
present phone-direct toy-car design, retain ordinary Wi-Fi with the tested
browser or RTSP paths.

For an RC FPV app, display loss of live video clearly instead of silently
presenting a frozen picture as current. Keep command handling independent of
video processing and prevent stale commands from accumulating. If control
shares Wi-Fi, reserve capacity and scheduling priority for it. A car needs a
defined response to command loss, such as stopping; a drone needs an independent
flight-controller failsafe. Motor, steering and flight control are outside
this video firmware.

Vehicle speed changes the consequence of delay: at an assumed 2 m/s, a car
moves 20 cm during 100 ms; at 10 m/s, a vehicle moves 1 m. These calculations
exclude operator reaction and braking. A brief freeze can therefore matter
more than a small improvement in average delay.

**Next qualification tests**

Use the [latency timer](../tools/latency_target.html) and photograph the direct
timer alongside the receiving display. Repeat samples to estimate median,
95th-percentile and worst observed picture delay. Record interruptions per
minute, longest freeze, delivered FPS and time to return to live after a brief
obstruction. Compare one change at a time with the receiver and route fixed.

Repeat continuous playback with motors running, then at increasing distance
and different antenna orientations. These tests should establish the useful
operating range before making driving or primary-flight claims. Reliable
25 FPS remains a separate sensor and wiring qualification task.

The local tested firmware backup is `artifacts/known-good/fpv-easyplayer/firmware.bin`,
with SHA-256 `bcd509be72a92596d5e5caa05740096b08e6cd6b9d8a772a531a2c1a11370882`.
