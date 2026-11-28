# BK7258 GC2145 WiFi FPV test results

Updated 2026-11-28, Hong Kong time.

The BK7258 NiceMCU-WB5E and GC2145 form a working low-latency Wi-Fi FPV
prototype. The strongest overall result is browser H.264 over HTTP/TCP at
640×480 and a requested 15 FPS: the user reported approximately 100 ms delay
and no visible hiccups in the latest comparison. EasyPlayer RTSP provides very
low perceived delay over RTP/UDP, with occasional brief interruptions.

**Test hardware**

![BK7258 and GC2145 prototype with camera adapter, breadboard and jumper wiring](images/IMG_5815.JPG)

The user-supplied photograph records the physical prototype, including the
camera adapter, development board, breadboard and jumper wiring. Individual
pin connections and supply voltages should be checked against the
[corrected wiring guide](wiring.md); the photograph alone does not verify them.

The tested configuration uses approximately 10 cm Dupont camera wires, the
stable 15 MHz camera clock, and a direct connection from the iPhone to the
board's `BK7258-Camera` Wi-Fi network. Browser playback is available at
`http://192.168.4.1/`; the RTSP address is
`rtsp://192.168.4.1:554/live`.

**Playback results**

| Receiver and video path | User-observed delay | Playback result |
| --- | --- | --- |
| iPhone browser, H.264 over HTTP/TCP, 640×480, requested 15 FPS | Approximately 100 ms | Clear and continuous; no hiccups observed in the latest comparison |
| iPhone EasyPlayer RTSP, H.264 over RTP/UDP | Almost immediate by perception; no numerical measurement | Occasional brief hiccups |
| iPhone VLC, H.264 over RTP/UDP | Initially about 2 seconds; about 1 second after low-delay changes, with Lowest latency selected | Smooth, but visibly delayed |
| Experimental higher-rate profiles | No dependable operating point established | A transient 25 FPS result did not start reliably after reboot; reliable 25/30 FPS remains unachieved |

The latency figures are user estimates, with no controlled camera-to-screen
measurement method recorded. EasyPlayer's qualitative result cannot be ranked
numerically against the browser's approximately 100 ms estimate. In this build,
RTSP negotiates RTP over UDP; RTP interleaved over RTSP/TCP is not implemented.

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

Specialized Wi-Fi FPV links can use a different architecture from an ordinary
phone-connected access point. PX4 documents WFB-ng using raw Wi-Fi transport;
adopting it would require compatible hardware and receiver software, rather
than changing an RTSP option on this board.
[PX4 Wi-Fi video link documentation](https://docs.px4.io/main/en/companion_computer/video_streaming_wfb_ng_wifi).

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
