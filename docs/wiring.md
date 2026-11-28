# Corrected NiceMCU-WB5E / GC2145 wiring

Power off before moving wires. Use the **P labels printed in the supplied
board pinout**, not the module-symbol pin numbers or header row numbers.
Board orientation: antenna at top, USB-C at bottom, component side facing you.

![Corrected BK7258 NiceMCU-WB5E to GC2145 wiring diagram](images/bk7258-gc2145-wiring.png)

Open the [full-size PNG](images/bk7258-gc2145-wiring.png) or
[editable SVG](images/bk7258-gc2145-wiring.svg). The PNG is rendered from the SVG.
The experimental AI edits displayed in chat contain small-label errors and
must not be used as wiring references.

| GC2145 FPC pin | Signal | Original drawing | Correct BK7258 board label |
| --- | --- | --- | --- |
| 19 | D0 | P4 | **P32** |
| 21 | D1 | P5 | **P33** |
| 22 | D2 | P6 | **P34** |
| 20 | D3 | P7 | **P35** |
| 18 | D4 | P8 | **P36** |
| 16 | D5 | P9 | **P37** |
| 14 | D6 | P12 | **P38** |
| 12 | D7 | P13 | **P39** |
| 13 | MCLK | P17 | **P27** |
| 17 | PCLK | P14 | **P29** |
| 9 | HSYNC / HREF | P15 | **P30** |
| 7 | VSYNC | P16 | **P31** |
| 3 | SDA | P21 | P21 |
| 5 | SCL | P22 | P22 |
| 6 | RESET | P23 | P23 |
| 8 | PWDN | P24 | P24 |

**P36 is on the right outer header column** in your photograph. P32–P35,
P37–P39 and P27/P29/P30/P31 are on the left outer column. P21–P24 are on
the left inner column. Follow labels rather than counting holes from an edge.

## Camera power

These FPC numbers are transcribed from your connector drawing; verify the
actual camera module pinout and connector contact orientation before applying
power. A reversed FPC cable can swap the physical contacts.

| GC2145 FPC pin | Supply | Connection |
| --- | --- | --- |
| 4 | AVDD | Regulated 2.8 V |
| 11 | DOVDD | Regulated 2.8 V |
| 10 | DVDD | Regulated 1.8 V |
| 2, 15 | GND | Common ground with BK7258 and regulators |
| 1, 23, 24 | Unconnected in your drawing | Leave unconnected as drawn |

The board's 3V3 or 5V pins are not direct substitutes for these camera rails.
Use the two regulators shown in the supplied drawing and verify their outputs.
Match SCCB/I²C pull-up voltage to DOVDD (2.8 V); confirm the camera module's
input tolerance if RESET/PWDN are driven at the board's GPIO voltage.

## Firmware agreement

This project's simulated I²C uses ID 2 with
`CONFIG_SIM_I2C_HW_BOARD_V3` disabled,
`CONFIG_SIM_I2C0_SDA_GPIO=21`, and `CONFIG_SIM_I2C0_SCL_GPIO=22`.
Setting the I²C pin fields in the application alone is insufficient: this SDK's
simulated bus selects its physical pins through those Kconfig settings.
RESET=P23, PWDN=P24. Safe 10 and 15 FPS profiles use **15 MHz**, sensor
`F8=84`, and sync `86=03`. They measure approximately 10.2 and 15.6 FPS.
MJPEG and H.264 are selected in the browser. Faster profiles are experimental:
25 FPS occurred briefly with adjusted sampling timing, but repeated starts
were unreliable on the connected 10 cm Dupont wiring. A higher rate selection
is not a verified higher capture rate. See README for the profile table.

The DVP GPIO assignments come from Beken's
[BK7258 hardware pin map](https://github.com/bekencorp/bk_avdk_smp/blob/release/v3.1.1.11/ap/middleware/soc/bk7258_ap/soc/gpio_map.h).
The eight data inputs and clock/sync inputs have dedicated alternate functions;
the original P4–P17 mapping cannot be used for this capture path.
