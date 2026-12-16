# Plane PCB review: issue list

Review date: 2026-12-04. Four read-only checks: microcontroller pinouts, sensor modules, power/discrete parts, and copper vs. schematic.
Starting point: commit `a311b3a`. ERC had 63 violations; DRC (with schematic parity) had 0 unconnected items and 22 parity issues.

**How we work through this list:** one issue at a time. Claude presents the issue and proposes a fix → the user decides → Claude makes only that change (with KiCad closed) → Claude runs ERC/DRC → the user checks it in KiCad → tick the box and note the decision.

Status: `[ ]` open · `[x]` done · `[-]` won't fix / accepted · `[~]` postponed

---

## Critical

- [x] **23. Short: Net-(U2-B) (SBUS transistor base) touches /GND_MAIN**
  - **Problem:** found 2026-12-05. Commit bbbd4a0 widened the B.Cu GND track (198.83,74.46)→(202.84,78.47) to 1 mm; it now overlaps U2 pad 2 (201.57,78.70). This would hold the transistor base at GND and kill the SBUS signal. The same commit widened other GND tracks to 1 mm that now violate clearance: F.Cu (213,74.5)→(213,77.5)→… against /5V, and B.Cu (216.5,95.46)→(223.46,88.5) against ADS1115 pad 1 (/3V3). Also (found after commit a23392c): the hand-routed GND track from JP3 pad 2, (236.9,126.54)→(238.05,125.39)→(238.05,104.05) on B.Cu, is only 0.05 mm from JP3 pad 1 (/BAL_GND).
  - **Fix:** narrow those segments back or reroute them around U2 / the /5V track / ADS1115 pad 1.
  - Decision: (2026-12-05) Rerouted, keeping the 1 mm width where possible. U2: B.Cu GND now (198.83,74.46)→(200.98,74.46)→(202.8425,76.3225)→ straight down into U2 pad 1, 0.245 mm from the base pad. SBUS GND F.Cu: (213,74.5)→(213.5,75)→(213.5,78)→(224,88.5), 0.63 mm from the 1.5 mm /5V track. ADS1115: B.Cu (216.5,95.46)→(217.5,95.46)→(223.46,89.5) into H2, clear of pad 1 (/3V3). JP3 GND track moved from x=238.05 to x=238.6: (236.9,126.54)→(238.6,124.84)→(238.6,104.6)→(235,101) on Power1.2. DRC 29 → 22: no clearance, short or mask-bridge errors left.

- [x] **24. Balance connector pinout reversed: the pack's B- wire lands on pad 4, not pad 1**
  - **Problem:** found by the user 2026-12-05. With the keyed JST-XH plug inserted, ground was on the CELL3 position. Rotating the footprint would not help, since the plug rotates with the housing.
  - Decision: (2026-12-05) Pin mapping reversed, no vias. Connector pin 1 = CELL3, pin 2 = CELL2, pin 3 = CELL1, pin 4 = BAL_GND (to JP3). Each pin goes straight on F.Cu to the divider next to it: CELL3 → R17 → AIN0, CELL2 → R19 → AIN1, CELL1 → R21 → AIN2 (divider labels in the schematic swapped to match). Firmware: channelMux in Battery.cpp reversed to {MUX_2, MUX_1, MUX_0}; comments in Battery.cpp/.hpp updated. Pad shapes: pad 4 (GND) is now the rounded rectangle, pad 1 is oval. This gives a lib_footprint_mismatch warning, and "Update footprint from library" would undo the shapes. The JST silkscreen pin-1 marker was later moved to pad 4 (mirrored inside the footprint). BAL_GND B.Cu 0.5 mm from pad 4 via (236.9,117.9) to JP3.1. ERC 0, DRC 29 (28 earlier + the footprint mismatch warning), 0 unconnected, 0 parity.

- [x] **1. Saved GND zone fill shorts 5V to GND_MAIN**
  - **Problem:** the stored F.Cu fill of the GND_MAIN zone runs over five 0.5 mm /5V tracks:
    - (238,102.5)→(238,117)
    - (238,117)→(232.5,122.5)
    - (232.5,122.5)→(224.5,122.5)
    - (224.5,122.5)→(221.5,125.5)
    - (221.5,145.5)→(215,152)
  - **Evidence:** these are the DRC zone clearance violations with "actual 0.0000 mm". The sixth violation, track (221.5,125.5)→(221.5,145.5) at 0.1886 mm, comes from the same stale fill. A copper connectivity check groups the 5V and GND pads as one net (Power1.1 with Power1.2, C4.1 with C4.2).
  - **Cause:** the 5V branch to the GPS and LoRa side was routed after the last zone refill.
  - **Risk:** Gerbers use the stored fill, so a board made from them has a dead short across the power input.
  - **Fix:** refill all zones (B), save, re-run DRC.
  - **Verified:** a refill on a scratch copy gave 0 clearance violations, 0 shorts and 0 opens.
  - Decision: the user refilled in KiCad on 2026-12-04. The DRC re-run shows 0 clearance violations and 0 unconnected items.

## Major

- [x] **2. USB back-powers the /5V rail: lora1 pin 20 (5V), Arduino_Nano1 pin 19 (5V), Power1**
  - **Problem:** both boards' 5V pins sit directly on the BEC rail.
    - Heltec: its datasheet §3.2 says to use only one supply at a time, either USB or the 5V pin.
    - Nano: USB feeds the 5V pin through a Schottky diode.
  - **Risk:** with the BEC on, plugging in USB puts two supplies against each other. With the BEC off, the PC's USB port tries to power the servos.
  - **Fix options:**
    - **a)** Schottky diode (SS14 or 1N5819, SMA package) in series with the Heltec 5V pin. The Heltec then gets about 4.6–4.7V, which is fine for its regulator. *Recommended*, plus a silkscreen note about the Nano.
    - **b)** Solder jumper or 2-pin header in series with the Heltec and/or Nano 5V pin, opened while flashing over USB.
    - **c)** Silkscreen warning only, e.g. "Disconnect BEC/servos before USB".
  - Decision: (2026-12-04) Added JP1, a 2-pin header with a jumper cap, between the servo/C4 5V and the rest of the circuit. New net /5V_SERVO = C4.1 and J1–J4.2. Power1, the SBUS receiver, R8, the Nano, the Heltec and the level shifter stay on /5V. On the PCB, JP1 is inline in the 1.5 mm track between the SBUS header and C4, at (201–203.5, 72.5). Silkscreen warning near the bottom-right mounting holes: "USB: unplug BEC and remove JP1 (Servo 5V)". Remaining caveat: BEC and Heltec USB are still on the same /5V, so unplug the BEC before USB.

- [-] **3. Barometer footprint is 4-pin (BMP180/GY-68 from Fritzing): is the real board a 6-pin BMP280?**
  - **Problem:** the 6-pin GY-BMP280 needs CSB tied high and SDO tied to GND (address 0x76, which the firmware expects, `Barometer.cpp:24`). The current footprint has no holes for those two pins. The unused part `fritzing_source/BMP280_Breakout_Board.fzpz` has the 6-pin layout.
  - **Also (firmware):** the espressif `bme280` driver only accepts chip ID 0x60 (BME280). A real BMP280 reports 0x58, so init would fail.
  - **Fix:** if the board is the 6-pin BMP280, switch to a 1x06 footprint and strap CSB→3V3 and SDO→GND. Check the driver separately.
  - **Needs from user:** which barometer board is physically used?
  - Decision: (2026-12-04) Ignored by user decision.

- [-] **4. Magnetometer: which board and chip?**
  - **Problem:**
    - **KiCad:** U1 is a 5-pin GY-271 (VCC GND SCL SDA DRDY) with a 1x05 footprint.
    - **Fritzing:** the part is Adafruit #1746, with 6 pins: VIN 3Vo GND SCL SDA DRDY.
    - **Firmware:** set to `CONFIG_MAGNETOMETER_DRIVER_HMC5883L` (0x1E). Most GY-271 boards today carry a QMC5883L (0x0D) or QMC5883P (0x2C).
  - **Fix:** confirm the board and the chip marking, then fix the footprint and/or the Kconfig.
  - **Needs from user:** which magnetometer board, and what does the chip say?
  - Decision: (2026-12-04) Ignored by user decision.

- [-] **5. U2 (2N2222A, SBUS inverter): pin order depends on the make**
  - **Problem:** symbol Q_NPN_EBC, footprint TO-92_Inline and nets agree: pad 1 = GND_MAIN (E), pad 2 = base, pad 3 = UART_RX (C).
    - PN2222A (Fairchild/onsemi) is EBC.
    - P2N2222A (onsemi) is CBE, so E and C would be swapped and the SBUS signal would be unreliable.
  - **Fix:** name an exact part (PN2222A, 2N3904 or BC547B, all EBC) and check its datasheet. Optional: rename U2 to Q1, and use TO-92_Inline_Wide for easier hand soldering.
  - Decision: (2026-12-04) Ignored by user decision.

- [x] **6. Servo ground return runs through 0.2 mm tracks and thermal spokes**
  - **Problem:** the 5V path to the servos is 1.5 mm, but the GND_MAIN tracks are 0.2 mm, e.g. Power1.2→(218.58,101) and the J1–J4 pin-1 run at y=74.46. The ground return relies on the zone's 0.5 mm thermal spokes.
  - **Fix:** widen GND from Power1.2 to C4.2 and J1–J4.1 to 1–1.5 mm, and/or give these pads a solid zone connection.
  - Decision: (2026-12-04) GND tracks widened to 1.0 mm: F.Cu servo pin-1 row (J4→J1, y≈74.46), B.Cu (181.75→194.5, 74.46) and the C4.2 stub, and Power1.2→(218.58,101). Solid zone connection (no thermal relief) on J1–J4.1, C4.2, Power1.2 and SBUS_Empfaenger1.1. Zones refilled.

- [x] **7. `sbus.kicad_sch` is an orphan sheet**
  - **Problem:** no sheet references it, so it is not in the netlist or on the PCB. The working SBUS inverter is in the main sheet (R7, R8, U2). The orphan has a Q_NPN_BEC and wrong 220R resistors, so reusing it would bring in the wrong values.
  - **Fix:** delete or archive it.
  - Decision: (2026-12-04) Deleted sbus.kicad_sch. Also deleted the 5 stale plane_pcb-unsaved-export-*.kicad_prl files (gitignored).

## Minor

- [x] **8. Board-only footprints have no proper references (12 extra_footprint + 10 duplicate_footprints parity issues)**
  - **Problem:**
    - 7× MountingHole_3.2mm_M3_Pad, ref `REF**`, all on GND_MAIN
    - 1× TestPoint_Pad_D2.5mm, ref `REF**`, at (167,79.5) on /5V
    - 4× loose pads with an empty lib id and empty ref, which would show up as blank lines in the BOM and position file:
      - (232.5,88.5) GND_MAIN
      - (219.5,104) ADS1115-A0
      - (219.5,108.5) ADS1115-A1
      - (219.5,114.5) ADS1115-A2
  - **Fix:** give them unique refs (H1–H7, TP1–TP5), set "Not in schematic" and exclude from BOM/position files, or add symbols for them to the schematic.
  - Decision: (2026-12-04) References: mounting holes H1–H7 (top-left to bottom-right), TP1 = 5V test point, TP2 = GND pad (232.5,88.5), TP3/TP4/TP5 = 1S/2S/3S pads (values GND/1S/2S/3S). All 12 now have attr board_only + exclude_from_pos_files + exclude_from_bom. References stay hidden, so the silkscreen is unchanged. The 4 loose pads still have an empty footprint lib id. DRC parity: 22 → 0.

- [-] **9. Mounting holes at (227,138.75) and (232,138.75) are only 5 mm apart**
  - **Problem:** their 6.4 mm copper rings overlap. This causes the courtyard overlap and the 2 "PTH inside courtyard" DRC errors, and two M3 screw heads won't fit side by side.
  - **Fix:** check whether this is intentional; otherwise remove one or move them apart.
  - Decision: (2026-12-04) Ignored by user decision.

- [x] **10. Nano D0/RX (`/UART_RX`) is shared with the Nano's USB-serial chip**
  - **Problem:** the SBUS inverter drives D0, which the USB-serial chip also drives through 1k. With the receiver connected, sketch upload fails. This matches the firmware (`SBUS sbus(Serial)`, `motor_controller/src/main.cpp:22`).
  - **Fix:** add a jumper or header in series with the line, or document "unplug the receiver to flash".
  - Decision: (2026-12-04) Added JP2, a 2-pin header with a jumper cap, between the SBUS inverter and Nano D0. New net /SBUS_RX = U2.3 (collector), R8.1 (pull-up) and JP2.1. /UART_RX = Nano pin 2 and JP2.2. On the PCB, JP2 is at (194–196.5, 81.5), left of U2. Remove the jumper to flash the Nano over USB.

- [-] **11. Total I2C pull-up on the 3.3V bus is about 1.1–1.2 kΩ**
  - **Problem:** R5/R6 (4k7 to 3V3) in parallel with the pull-ups already on the breakouts (GY-521, GY-271, BMP, ADS1115, level shifter low-voltage side). That is about 3 mA sink current, right at the I2C limit. R3/R4 (4k7 to 5V) on the high-voltage side stack the same way.
  - **Fix:** mark R5/R6 (and possibly R3/R4) as do-not-fit, or measure the actual module pull-ups first.
  - Decision: (2026-12-04) Ignored by user decision.

- [x] **12. GPS RX is not connected; firmware sets `CONFIG_GPS_PIN_TX=6`**
  - **Problem:** lora1.17 (GPIO6) and GPS_Modul1.4 (RX) are both unconnected (`flight_controller/sdkconfig:3853`), so the ESP can't send UBX configuration (rate, baud).
  - **Fix:** route GPIO6 to GPS RX, or set the Kconfig to -1.
  - Decision: (2026-12-04) GPS RX connected, then RX/TX swapped on the MCU side so the tracks don't cross. Now /GPS_TX = GPS pin 3 → lora1.17 (GPIO6, ESP RX) and /GPS_RX = GPS pin 4 ← lora1.10 (GPIO39, ESP TX). Both pins checked: no strapping or flash function, not used on the Heltec board; GPIO39 is a JTAG pin, which only matters if JTAG is routed to GPIOs (default is USB-JTAG). PCB: both F.Cu, no via. GPS_TX goes pad 17 → (211.18,129.29) → pad 3. GPS_RX uses the old y=130.5 track, ending diagonally in pad 4. Firmware: Kconfig defaults and flight_controller/sdkconfig set to RX=6, TX=39. base_station and vision_controller sdkconfig keep their explicit 39/6.

- [x] **13. MPU6050 AD0 (imu1 pad 7) is floating**
  - **Problem:** it relies on the GY-521's own pull-down to get address 0x68, which matches the firmware.
  - **Fix:** tie AD0 to GND.
  - Decision: (2026-12-04) AD0 pulled to GND through R22 = 10k (1206), not tied directly, giving address 0x68. Schematic: imu1.7 → R22 → GND_MAIN. PCB: R22 at (203.5,107.92), left of the /3V3 track, because F.Cu next to the IMU header is boxed in by /SCL (x=210.65) and /3V3 (x=207.25). Route: imu1 pad 7, then B.Cu to a via at (206.3,107.92), then F.Cu to R22 pad 1. R22 pad 2 connects to the F.Cu GND fill.

- [x] **14. Two ERC power_pin_not_driven errors: Arduino_Nano1 pin 16 (VIN) and pin 29 (3V3)**
  - **Problem:** both pins are unused, but typed power_in. Harmless.
  - **Fix:** add no-connect flags, or change pin 29 to power_out in the symbol.
  - Decision: (2026-12-04) No-connect flags on Nano VIN (pin 16) and 3V3 (pin 29). The symbol is unchanged.

- [x] **15. The other ERC pin_not_connected warnings are all unused signal pins**
  - **Problem:** none of them is a missing power connection (the agent's classification).
  - **Fix:** add no-connect flags so ERC is clean and real problems stand out.
  - Decision: (2026-12-04) No-connect flags on the 56 other unused pins (Nano, Heltec, ADS1115 ALRT/A3, IMU XDA/XCL/INT, magnetometer DRDY, GPS PPS, level shifter channels 1/2). ERC 61 → 0.

- [x] **16. C4 (470µF) has no voltage rating**
  - **Fix:** specify at least 10V (e.g. 8×11.5 mm).
  - Decision: (2026-12-04) C4 has a new "Voltage" = "10V" field in the schematic and on the PCB footprint (hidden). Fit a 470µF ≥10V part, 8 mm diameter, 3.5 mm pitch.

- [x] **17. Battery balance dividers drain the cells constantly and unevenly**
  - **Problem:** about 440 / 370 / 220 µA on cells 1 / 2 / 3. With the board unpowered, CELL3 back-feeds ADS1115 A2 through 47k (about 0.26 mA, safe).
  - **Fix:** document "unplug the balance lead for storage", or add a switch or MOSFET.
  - Decision: (2026-12-05) Documented in the root README.md (Schematics section): unplug the balance lead for storage. README_de.md not updated.

- [x] **18. Battery ground reaches the board twice: balance lead pin 1 and the BEC ground on Power1**
  - **Problem:** part of the servo return current can flow through the thin balance wire.
  - **Fix:** accept and document, or route the ground deliberately.
  - Decision: (2026-12-05) Added JP3, a 2-pin header in series with the balance lead ground. Schematic: Battery_Balancer1.1 → new net /BAL_GND → JP3.1; JP3.2 = GND_MAIN. JP3 at (165.1,152.4) in the schematic. PCB: JP3 at (236.9,124), below the balance connector. The old F.Cu 0.5 mm link from balancer pad 1 to Power1.2 is removed. /BAL_GND goes B.Cu 0.5 mm from pad 1 via (236.9,108.5) to JP3.1. JP3.2 goes B.Cu 0.5 mm via (234.5,126.54) to (234.5,121) into the GND fill, which does not reach the JP3 corner. Trade-off documented in README.md.

- [x] **19. ADS1115 gain is ±6.144 V (`Battery.cpp:33`) while the input maximum is about 2.21 V**
  - **Fix (firmware):** ±4.096 V gives about 1.5× better resolution.
  - Decision: (2026-12-05) Battery.hpp: new `adcGain = ADS111X_GAIN_4V096` constant. Battery.cpp uses it for both set_gain and the voltage scaling.

- [x] **20. Heltec courtesy outline is about 0.6–0.7 mm off-centre**
  - **Problem:** the real board overhangs about 2.9 mm at the USB end and about 4.5 mm at the antenna end.
  - **Fix:** shift the outline toward the antenna end. Cosmetic.
  - Decision: (2026-12-05) Outline shifted +0.61 mm toward the antenna end (pin 1 = USB end): rect x −24.49…25.71, i.e. 2.9 mm overhang at the USB end and 4.1 mm at the antenna end, width unchanged. Changed in the library footprint, the plane board (lora1), the base station board, and gen_footprints.py (new board_dx parameter).

- [x] **21. Library and documentation housekeeping**
  - **Problem:**
    - Heltec symbol header names J2/J3 are swapped compared with Heltec's naming. Wiring is unaffected.
    - The Nano symbol's description says the footprint is the stock `Module:Arduino_Nano`, but the custom numbering differs for pins 16–30 (VIN … D13, reversed). Swapping to the stock footprint would scramble those pins.
    - `tools/README.md` (around line 211) says the magnetometer isn't in the KiCad projects. Out of date.
    - `tools/README.md` says level converter "Pin 1 (HV) is top-left". Pin 1 is HV1; HV is pin 3.
  - **Fix:** update the descriptions and the README.
  - Decision: (2026-12-05) Heltec symbol description now names the headers (pins 1–18 = Heltec J3, 19–36 = J2); there were no header names in the symbol before, so nothing was actually swapped. Nano description now says to keep auto_flight:Arduino_Nano because pins 16–30 are reversed vs. the stock footprint. Updated in auto_flight.kicad_sym, both schematics, the plane board field, and gen_symbols.py. tools/README.md: level shifter pin 1 = HV1 (HV supply = pin 3), magnetometer is in the plane project (U1), Heltec outline offset and J2/J3 note, and the outdated transistor note (now U2, Q_NPN_EBC, pads 1=E 2=B 3=C).

- [x] **26. DRC cleanup (21 old silkscreen/courtyard items + footprint mismatch)**
  - Decision: (2026-12-05)
    - Level shifter: silkscreen outline drawn 0.3 mm further out per side (15×13.8 mm), so it no longer runs over its pads; R5 label moved left of R5, R6 label above R6, both inside the outline. Changed in the library footprint, the board, and gen_footprints.py.
    - "−" silkscreen marker moved from old GND pad 1 to pad 4 (239.1,116); "Battery Balancer" text anchor moved from y=117.5 to y=113.
    - Balance connector now uses its own footprint `auto_flight:JST_XH_B4B-XH-A_1x04_P2.50mm_Vertical_Pin4Marked` (stock JST XH copy with the rectangular pad and pin marker on pad 4), so there's no lib_footprint_mismatch and a library update won't undo it. Schematic footprint field updated.
    - New `plane_pcb.kicad_dru`: courtyard overlap allowed only for J1–J4 against each other (3.5 mm spacing, 0.1 mm overlap) and H4/H5 (item 9). Normal DRC exclusions in the .kicad_pro were not applied by kicad-cli, so a rule file is used instead.
    - Result: ERC 0, DRC 0 violations, 0 unconnected, 0 parity issues.

- [-] **25. Base station board is out of sync with its schematic (found 2026-12-05, not touched)**
  - **Problem:** `kicad-cli pcb drc --schematic-parity` on base_station_pcb: 22 parity issues already at HEAD. The Heltec pads 1–18 carry the nets in reverse order compared with the schematic (pad 1 has GPIO7's net, pad 18 has GND), BMP280 and GPS footprints are missing, there are 2 extra footprints, and there's no Edge.Cuts outline. Its Heltec footprint also already differed from the library before today.
  - **Fix:** run "Update PCB from Schematic" in KiCad for the base station before routing it.
  - Decision: (2026-12-05) Won't fix: the user says the base station PCB is not needed.

- [-] **22. I2C_Bus1 JST order (3V3, GND, SCL, SDA) is not Qwiic order (GND, 3V3, SDA, SCL)**
  - **Problem:** this is only a problem if Qwiic cables or modules will be plugged in.
  - Decision: (2026-12-05) Won't fix: the user is ignoring the Qwiic order for now.

- [x] **27. 1S/2S/3S silkscreen labels at the ADC test points were reversed after item 24 (found 2026-12-05)**
  - **Problem:** after the ADC channel order was reversed, A0 (TP3) measures CELL3/pack+ and A2 (TP5) measures CELL1, but the silkscreen still said 1S at TP3 and 3S at TP5.
  - Decision: (2026-12-05) "1S" and "3S" texts swapped (positions unchanged); the TP3/TP5 Value fields (Fab layer) swapped to match. 2S/TP4 was already right.

- [x] **28. Revision text still said Rev1.3 after the pinout change (found 2026-12-05)**
  - Decision: (2026-12-05) Front and back silkscreen changed to "Rev1.4 (05.12.26)". README balance-lead note says Rev1.4 introduced JP3, the pin-4 = B- order and the matching firmware channel order.

- [-] **29. No bottom-layer ground fill (found 2026-12-05, wrong finding)**
  - Checked again: the GND_MAIN zone already covers both F.Cu and B.Cu. The first scan only read the zone's first layer. The cut-out in the lower right (x > 221, y > 122.75) is in the zone outline on both layers and looks intentional. No change.

## New features

- [~] **30. Connector for the BETAFPV BTF01 (Pro) optical flow + range sensor (requested 2026-12-06)**
  - **Purpose:** height above ground for the landing flare (about 5 m outdoors for the BTF01, up to 10 m for the Pro). Optical flow is of little use at plane speeds; GPS already gives ground speed.
  - **Sensor facts (from the user):** 5 V supply. Protocols MSP / MAVLink_PX4 / MAVLink_APM, selected with the S1/S2 solder pads. Comes with a 70 mm JST-SH 1.0 mm 4-pin cable.
  - **Proposal:**
    - Connector: `Connector_JST:JST_SH_SM04B-SRSS-TB_1x04-1MP_P1.00mm_Horizontal` (SMD, top side, cable leaving parallel to the board) at about (200–207, 157) on the bottom edge, right of I2C_Bus1, cable opening toward the edge.
    - Nets: `/5V`, `/GND_MAIN`, `/FLOW_TX` (sensor TX → 1206 series resistor → lora1 pad 30, GPIO33, the ESP's RX), `/FLOW_RX` (lora1 pad 29, GPIO34, the ESP's TX → sensor RX). The connector pin order must match the sensor's pin order and the cable (straight or crossed).
    - Series resistor: 1 kΩ if sensor TX idles at 3.3 V. If it idles at 5 V, add a 2.2 kΩ resistor to GND to make a divider. **Measure TX before connecting it to the ESP.**
    - GPIO33/34: no strapping or Heltec on-board function; the ESP32-S3FN8 has no PSRAM. Check against the Heltec V3.2 pinout.
    - Firmware (separate step): UART1, Kconfig `FLOW_PIN_RX=33` / `FLOW_PIN_TX=34`, MSP v2 parser for MSP2_SENSOR_RANGEFINDER (0x1F01) and MSP2_SENSOR_OPTIC_FLOW (0x1F02), probably at 115200 baud (check both against the BTF01 manual).
  - **Needs from user:** the sensor's pin order (as printed on its board) and whether the cable is straight-through.
  - **Value:** low while takeoff and landing are flown manually. Worth it only for autoland or as a near-ground height reference (e.g. to evaluate barometer or vision altitude).
  - Decision: (2026-12-06) **Do later**, both hardware and firmware. Nothing changed. Re-open if autoland or a ground-truth height becomes part of the thesis.

- [x] **31. Real module sizes: barometer wider, level shifter rows closer (found by the user 2026-12-07 on a 3D print)**
  - **Problem:** the GY-BMP280 module is 13.1 mm along its pin row (modelled as 11.5 mm, and the footprint had no module outline at all). The level shifter's pin rows are 11.0 mm apart, not 11.5 mm.
  - Decision: (2026-12-07)
    - **Level shifter:** pads moved from y = ±5.75 to ±5.5 in `auto_flight:I2C_Level_Converter` (library + board); silkscreen outline 15×13.3 mm (0.3 mm beyond the pads). The 29 track points on the pads moved by the same 0.25 mm. "Level Shifter" silkscreen label moved from the left side (vertical, now squeezed against the barometer outline) to horizontal below the outline. gen_footprints.py, parts_catalog.py and tools/README.md updated. gen_footprints.py was not re-run, because it also rewrites the hand-edited Heltec/Nano library files; the library footprint was edited directly.
    - **Barometer:** new footprint `auto_flight:GY-BMP280_1x04_P2.54mm` (stock 1x04 header + silkscreen, courtyard and fab outline of the module: x −1.3…9.2, y −2.74…10.36 relative to pin 1, i.e. 10.5 mm to the right of the pins × 13.1 mm centred on them). Assumed: 13.1 mm is along the pin row, 10.5 mm across is unchanged. Schematic footprint field updated. Pads, nets and tracks unchanged.
    - **3D models:** GY-BMP280_4pin.step (13.1 mm) and I2C_Level_Converter.step (rows ±5.5) regenerated with gen_3d_models.py (only those two).
    - Result: zones refilled, ERC 0, DRC 0 violations, 0 unconnected, 0 parity issues.
    - **Follow-up (2026-12-07):** test prints with 11.0 mm still did not fit. Rows set to the 2.54 mm grid: **10.16 mm (4 × 2.54)**, pads at y = ±5.08, in the library footprint, the board (LevelShifter1 at the user's new position 186.4/110.75) and the 3D model. Silkscreen outline now follows the 15×13.2 mm board edge. 32 track points on the pads moved 0.42 mm with them. gen_footprints.py, gen_3d_models.py, parts_catalog.py and tools/README.md updated. DRC: only item 32 (already in the committed board), 0 unconnected, 0 parity.

- [x] **32. Starved thermal relief on imu1 pad 2 (GND), B.Cu (found 2026-12-07)**
  - **Problem:** after a zone refill, the B.Cu GND spoke of imu1 pad 2 (209.5, 120.62) only reaches an isolated copper island. Already present in commit dc08454 (after the user's part moves), not caused by item 31. The pad is still connected through F.Cu (0 unconnected items).
  - **Fix options:** reroute/move the track that cuts off the B.Cu fill there, or give the pad a solid zone connection.
  - Decision: (2026-12-09) Resolved as a side effect of the item 34 /BAL_GND reroute (y=120.5 → 121); after the zone refill DRC no longer reports imu1 pad 2.

- [x] **33. Switch from Heltec WiFi LoRa 32 V3 to V4 (requested 2026-12-07)**
  - **Source:** Heltec "WiFi LoRa 32 V4" datasheet Rev 1.1.0 (Sep. 2025): pin-compatible with V3 (J2/J3 tables identical in position and GPIO), outline 51.69 × 25.4 mm, plus "2*2*2.54 Header Pins" = GPIO18/17/16/15 at the antenna end.
  - Decision: (2026-12-07)
    - New footprint `auto_flight:Heltec_WiFi_LoRa_32_V4`, made from the board copy of the V3 footprint (keeps the user's back-silkscreen pin labels and the socket 3D models). Value "Lora32" unchanged.
    - New symbol `auto_flight:Heltec_WiFi_LoRa_32_V4` (copy of the V3.2 symbol, body 3.81 mm taller): pins 37 GPIO15, 38 GPIO16 on the J3 side above GPIO7, pins 40 GPIO18, 39 GPIO17 on the J2 side above GND. Mapping from the datasheet pin map (top view, antenna end up, left to right: GPIO15, GPIO16 | GPIO17, GPIO18): pad 37 (y −5.84) = GPIO15, 38 (−3.30) = GPIO16, 39 (+3.30) = GPIO17, 40 (+5.84) = GPIO18. lora1 switched to it, no-connect flags on the four new pins. The V3.2 symbol stays in the library. gen_symbols.py does not generate the V4 symbol (hand-made).
    - Pads 37–40 (1.7 mm, 1.0 mm drill, no net) at x = +24.13 (one pitch past pin 18), y = −5.84 / −3.30 / +3.30 / +5.84 relative to the footprint centre. The datasheet does not dimension them; positions scaled from its drawing, about ±0.2 mm. Check with a test print.
    - Silkscreen outline replaced by the V4 shape: x −24.92 (USB end, 2.16 mm chamfers) to +22.96, then the antenna nose to +26.77 (half-width 8.9 → 5.09 mm).
    - 3D model is still the V3 STEP (no nose, no extra pins).
    - Result: zones refilled, ERC 0, 0 unconnected, 0 parity. DRC 4, all already present before this change (item 32 + three silkscreen warnings near JP3/ADS1115 and the "−" balance marker after the part moves).
  - **Firmware (not changed):** the V4 adds a LoRa front-end (28 dBm PA). GPIO2 = FEM_EN and GPIO7 = VFEM_Control are used on the board itself, so the LoRa driver probably has to switch the front-end on, or TX/RX may be weak or dead. GPIO38/39 also go to the V4's on-board SH1.25 GNSS connector (GPIO39 is our GPS TX; harmless as long as nothing is plugged in there). flight_controller/platformio.ini still says `board = heltec_wifi_lora_32_V3`. Flash is 16 MB, PSRAM 2 MB (ESP32-S3R2).

## Review 2026-12-09

Four read-only checks: Heltec/Nano pinouts, other footprints and connectors, routing and copper, conventions/silkscreen/mechanics/fab output. Starting point: commit `11cc954`, KiCad 10.0.8 (the board file is now KiCad 10 format). ERC 0; DRC 7 violations (3 starved_thermal, 2 silk_overlap, 1 silk_edge_clearance, 1 courtyards_overlap), 0 unconnected, 0 parity. Saved zone fill matches a fresh refill, and `../plane_pcb_export` Gerbers/drills match the saved board.

### Major

- [x] **34. /BAL_GND track is back to 0.2 mm (regression from items 18/24)**
  - **Problem:** B.Cu (237,116)→(232.5,120.5)→(217.275,120.5) is 0.2 mm wide, about 21.6 mm long (≈50 mΩ). Items 18/24 recorded 0.5 mm. With JP3 closed, part of the servo return current flows through this track and the balance lead; at 1 A it rises ≈19 °C and shifts the cell readings by tens of mV.
  - **Fix:** widen to 0.5–1.0 mm (free space on B.Cu around y=120.5, x 217–232).
  - Decision: (2026-12-09) The user rerouted it by hand at 0.5 mm: B.Cu (237,116)→(232,121)→(217.775,121)→(217.275,120.5). The saved zone fill was stale after the reroute (2 clearance errors, GND fill over the track, would have shorted BAL_GND to GND in the Gerbers); zones refilled with kicad-cli during item 36. DRC afterwards: 6 (2 starved thermals = item 38, R22 courtyard = item 39, 3 silk), 0 unconnected, 0 parity. Item 32 resolved as a side effect.

- [-] **35. Servo current path limited by Power1 (JST-XH) and the JP1 jumper cap**
  - **Problem:** all servo current goes through Power1 (JST-XH 2-pin, ≈3 A per contact) and JP1 (2.54 mm header + jumper cap, typically 2–3 A). Servo peaks of 2–5 A exceed both. The copper is fine (1.5 mm trunk; GND return ≈1.6 mΩ, ≈8 mV at 5 A).
  - **Fix:** JP1 → solder bridge or wire link; Power1 → XT30, solder pads or 3.96 mm VH, or two pins per rail. Check which plug the BEC actually has (often a JR servo plug).
  - Decision: (2026-12-09) Accepted, no change. The servos used draw well below the JST-XH / jumper-cap ratings.

- [x] **36. Heltec silkscreen and 3D model still say V3.2 after item 33**
  - **Problem:** lora1 front silk reads "Heltec Lora32 V3.2", the 3D model is `Heltec_WiFi_LoRa_32_V3.2.step` (no V4 nose, no 2×2 pins), and the cockpit STL is generated from it. V4 pads 37–40 (GPIO15–18) have no back-side labels. The footprint also has no F.CrtYd/F.Fab, so DRC can't catch parts under the module or its antenna nose.
  - **Fix:** text "Heltec LoRa32 V4", labels for GPIO15–18, V4 3D model (or check V3.2 model against V4 size), courtyard following the V4 outline.
  - Decision: (2026-12-09) In `auto_flight:Heltec_WiFi_LoRa_32_V4` (library) and the lora1 board copy: front text "Heltec LoRa32 V4"; B.SilkS labels "15"–"18" (0.8/0.15 mm, centred at x=26 beside pads 37–40); F.CrtYd polygon 0.25 mm outside the V4 outline. New simplified 3D model `Heltec_WiFi_LoRa_32_V4.step` from `gen_3d_models.py` `heltec_v4()` (outline with nose, 2×18 male headers, unpopulated 2×2, USB-C, PRG/RST, OLED, FEM shield, two IPEX, battery SH1.25 underneath), placed at offset (0,0,11), rotation 0, same as the Nano on 8.5 mm sockets. Only that model was regenerated. Pads, nets and tracks unchanged. ERC 0; DRC 6 (unchanged, none on lora1), 0 unconnected, 0 parity. The cockpit STL has not been regenerated yet.
  - Follow-up (2026-12-09): the two PinSocket_1x18 3D models were offset 1.18 mm / 0.90 mm inward from the pad rows and 0.09 mm in x (checked by STEP export). Offsets changed from (−21.5, 10.25) / (−21.5, −10.525) to (−21.59, ±11.43) in the library and on the board; the exported sockets are now centred on the rows. DRC unchanged (6).

- [~] **37. Firmware: V4 LoRa front-end not handled, TX power too high (firmware, not the board)**
  - **Problem:** nothing drives the V4 front-end pins (GPIO7 VFEM_Ctrl, GPIO2 FEM_EN, GPIO46 PA mode on V4.2, GPIO5 LNA/bypass on V4.3). `flight_controller/sdkconfig` has `CONFIG_LORA_TX_POWER=17`; with the PA active that is ≈27–28 dBm and ≈750 mA, over the EU868 limit (14 dBm ERP at 868.0 MHz). `platformio.ini` still says V3. PCB correctly leaves GPIO2/5/7/46 unconnected.
  - **Fix:** drive the front-end pins per board revision and lower SX1262 power so the output stays legal (check gain against Heltec's power table).
  - Decision: (2026-12-09) Postponed, firmware is out of scope for this PCB review. The board is a **V4.3** (KCT8103L: GPIO7 FEM power HIGH, GPIO2 CSD HIGH, GPIO5 CTX = HIGH in TX / LOW in RX, CPS on DIO2). Proposed later: Kconfig `LORA_HELTEC_V4_FEM` in lora_com, `setRfSwitchPins(RADIOLIB_NC, 5)`, chip power = antenna power − FEM gain (≈11 dB for GC1109; KCT8103L unmeasured), plane `LORA_TX_POWER=14`. Until then do not fly/transmit with the V4 at 17 dBm chip power.

### Minor

- [x] **38. Two more starved thermal reliefs (extends item 32) and fragmented ground pour**
  - **Problem:** U2 pad 1 (202.6,81.48) and LevelShifter1 pad 4 (187.67,105.67), both F.Cu GND, only reach isolated islands (still connected via B.Cu). F.Cu GND has 8 islands, B.Cu 5; the board has only one via. The B.Cu island near H3/imu1 (275 mm²) and the F.Cu island at 182–221 × 112–129 hang on one or two pads each.
  - **Fix options:** GND zone clearance 0.5 → 0.25 mm (tested on a copy: clears all three incl. item 32); solid zone connection on those pads; 4–6 GND stitching vias (0.6/0.3) in the islands.
  - Decision: (2026-12-09) GND_MAIN zone pad clearance 0.5 → 0.35 mm (0.4 still left U2.1 starved; 0.35 is the largest value that clears both). Seven GND stitching vias, 0.8/0.3 mm, each joining a weak island to the main pour on the other layer: (177.3,138.56) under the Heltec, (215.0,127.1) between level shifter and GPS, (183.75,108.5) under the level shifter, (185.85,103.35) above it, (211.1,111.8) next to the ADS1115, (222.95,79.4) under U1, (211.6,121.7) next to imu1. Zones refilled. ERC 0; DRC 6 → 4 (R22 courtyard + 3 silk), 0 unconnected, 0 parity, no starved thermals.

- [x] **39. R22 sits under the Nano (courtyards_overlap DRC error)**
  - **Problem:** R22 (209.5,95.05) lies inside the Nano courtyard below its ICSP holes. Must be soldered before the Nano; not reworkable afterwards; ICSP stubs could touch it if the Nano sits low.
  - **Fix:** move R22 out (e.g. x ≥ 212 or y ≥ 104), or accept and add a DRU exception. The DRU's H4/H5 rule is dead (holes removed).
  - Decision: (2026-12-09) R22 moved to the **bottom side** (B.Cu) at (206.2,107.92), rotation 180, directly left of imu1 pad 7: pad 1 (AD0) at (207.75,107.92) with a 1.75 mm 0.25 mm B.Cu track to imu1.7, pad 2 at (204.65,107.92) in the B.Cu GND pour. The top side had no room (imu pins, SCL at x=212.5, 3V3). Reachable from below even with the IMU and Nano fitted. Removed: the AD0 via (209.5,98.5), its F.Cu stub and three B.Cu segments, and the GND stub (209.5,93.5)→(206.5,93.5)→(204.58,91.58). Zones refilled. ERC 0; DRC 4 → 3 (silk only), 0 unconnected, 0 parity.

- [x] **40. Tracks 0.20 mm from header pads on the solder side**
  - **Problem:** B.Cu /3V3 (0.5 mm) at y=125.93 along the Heltec row (y=127.23), next to 13 pads incl. lora1.1 (GND → 3V3/GND short on a bridge). Also SCL y=117.0 vs LevelShifter1 7–10, SCL y=114.68 vs LevelShifter1.12, SDA y=119.23 vs imu1.3, SDA x=212.81 vs lora1.18, GND x=215.35 vs ADS1115.1 (3V3). F.Cu /5V x=165.2 is 0.2 mm from all four BMP280 pins.
  - **Fix:** keep ≥ 0.4 mm from hand-soldered pads.
  - Decision: (2026-12-09) Shifted parallel, all diagonals kept at 45°, no pad endpoint moved:
    - B.Cu /3V3 along the Heltec J3 row y 125.93 → 125.73 (0.20 → 0.40 mm; now 0.28 mm from the H3 mounting-hole ring, accepted).
    - B.Cu /SCL under the level shifter y 117.0 → 117.2 (0.22 → 0.42); /SCL above LevelShifter1.12 y 114.68 → 114.48 (0.20 → 0.40).
    - B.Cu /SDA between imu1 pins 2/3 y 119.23 → 119.35 and past lora1.18 / pads 37–38 x 212.81 → 212.93 (both centred, 0.32 mm each side, the most a 0.2 mm track gets between 2.54 mm-pitch pins). The short (212.58,119.23)→(212.81,119.0) jog was removed.
    - B.Cu /GND past ADS1115.1 x 215.35 → 215.15 (0.20 → 0.40).
    - B.Cu /GND between Nano pins 23 (A4) and 24 (A3) x 187.9 → 188.07, centred: A3 0.20 → 0.37, A4 0.54 → 0.37 (user request).
    - F.Cu /5V along the BMP280 pins x 165.2 → 164.95 (0.20 → 0.45; 1.2 mm from the board edge).
    - Left as is (top side, pins soldered from below): GPS GND vs GPS.1 0.2, F.Cu SCL vs lora1.10 0.2, GND vs I2C_Bus1.1 0.23, and a few at 0.29–0.37.
    - Zones refilled. ERC 0; DRC 3 (silk only), 0 unconnected, 0 parity.

- [x] **41. H2 screw head may sit under the ADS1115 corner**
  - **Problem:** H2 (224,88.5); an M3 head reaches y ≈ 91.3, the module edge is at y ≈ 90.4.
  - **Fix:** button-head/nylon screw, test fit, or move H2 / the ADS1115 ≈1.5 mm.
  - Decision: (2026-12-09) H2 moved up 1.5 mm to (224,87): an M3 head (Ø5.5) now ends at y ≈ 89.75, 0.65 mm short of the ADS1115 edge. GND tracks into H2 re-ended inside the ring: F.Cu 1 mm (213.5,78)→(222.5,87) (45°), F.Cu 0.2 mm (234.5,88.5)→(226,88.5); the 0.2 mm B.Cu stub (223.46,88.5)→(224,88.5) removed (the 1 mm B.Cu track still ends in the ring at (223.46,89.5)). The back-side QR code (G***) moved up 0.7 mm to (225.5,76.8), because H2's ring would otherwise clip it (silk_over_copper); its top is still 0.6 mm from the board edge. The 3V3 B.Cu track at y=82.04 keeps 1.5 mm clearance. Zones refilled. ERC 0; DRC 3 (silk only), 0 unconnected, 0 parity. Cockpit: `make mounts pcb3d` re-run, H2 boss now at (21.5, 28.25) in `plane_pcb_mounts.generated.scad`, `plane_pcb.generated.stl` re-exported (also picks up the item 36 Heltec V4 model). The print STLs (`make stl`) were not regenerated.

- [-] **42. TP3–TP5 (1S/2S/3S) and their labels are under the ADS1115 module**
  - **Fix:** move east of x ≈ 231, or accept as pre-assembly test points.
  - Decision: (2026-12-09) Accepted, no change. TP3–TP5 are pre-assembly test points (check the dividers before the ADS1115 is fitted).

- [x] **43. Silkscreen text below JLC limits**
  - **Problem:** back Nano/Heltec pin labels 0.8 mm / 0.12 mm stroke (JLC min stroke ≈0.15 mm); many front labels 0.8/0.15. `.kicad_pro` min_text_height 0.8 / min_text_thickness 0.08 hide this.
  - **Fix:** limits 1.0/0.15 (or 0.8/0.15 for dense back labels); resize texts.
  - Decision: (2026-12-09) Every visible silkscreen text set to ≥ 1.0 mm height / 0.15 mm stroke, as JLC recommends: on the board (66 back Nano/Heltec pin labels 0.8/0.12, 14 front labels 0.8–0.9/0.15, 6 back texts 0.8/0.15), in the library footprints `Arduino_Nano` and `Heltec_WiFi_LoRa_32_V4`, and in `gen_footprints.py` (pin label template). `.kicad_pro` min_text_height 0.8 → 1.0, min_text_thickness 0.08 → 0.15. ERC unchanged; DRC 3 → 26 (2 silk_edge_clearance, 13 silk_overlap, 11 silk_over_copper), 0 unconnected, 0 parity. **Open:** the user moves the labels in KiCad to clear the 23 new silk items (then copy the Nano/Heltec label positions back to the library footprints, or the board copies will differ from the library).
  - Follow-up (2026-12-09): the user re-placed most labels (DRC 26 → 9 silk + a value mismatch: board SBUS value shortened to "SBUS"). Claude placed the rest: SBUS pin labels moved above the header as "SIG 5V GND" (was "Serial\n 5V GND\n" below it, no room next to R7), SBUS value to the right of the header (217.3,74.5), JP1 reference below its outline (202.27,75.15), JP3 reference (216,123.1), "Power" baseline y 95.3, "Battery Balancer" baseline y 117.3, I2C legend baseline y 160.7 (same x, still under the pins). Schematic value of SBUS_Empfaenger1 "SBUS Empfaenger" → "SBUS" to match the board. ERC 0; **DRC 0**, 0 unconnected, 0 parity. Library footprints `Arduino_Nano` / `Heltec_WiFi_LoRa_32_V4` still have the resized labels at their old positions (not synced from the board).

- [x] **44. GPIO39 (ESP TX → GPS) is also GNSS_TX of the V4's onboard SH1.25 GNSS connector**
  - **Problem:** harmless while nothing is plugged into that port; two outputs would fight otherwise.
  - **Fix:** silkscreen/README note, or swap to GPIO39 = ESP RX and GPIO38 (pad 11) = ESP TX (Heltec convention; needs Kconfig change).
  - Decision: (2026-12-09) Option b, Heltec convention. Schematic: GPIO39 label → GPS_TX (GPS output → ESP RX), GPS_RX label + wire moved from GPIO6 to GPIO38, no-connect moved from GPIO38 to GPIO6. Board: lora1 pad 10 (GPIO39) = /GPS_TX, pad 11 (GPIO38) = /GPS_RX, pad 17 (GPIO6) unconnected. GPS_TX F.Cu GPS.3 (221,129.29) → y 129.29 → 45° into lora1.10; GPS_RX F.Cu GPS.4 → (219.67,130.5) → y 130.5 → via (197.15,130.5) 0.8/0.3 → B.Cu 45° into lora1.11 (one via, the lines cross). Silkscreen unchanged (the user had already shortened the label to "GPIO39"). Zones refilled. ERC 0; DRC 0, 0 unconnected, 0 parity.
  - Firmware (2026-12-09, user request): GPS pins changed to **RX=39 / TX=38** in `shared_components/gps/Kconfig` (defaults), `flight_controller/sdkconfig` and `base_station/sdkconfig`. Not changed: `vision_controller/sdkconfig` (RX=39 / TX=6), and a stale comment in `GPS_Reader.cpp:123` ("TX: IO4, RX: IO5").

- [x] **45. Divider resistors R16–R21 have no tolerance**
  - **Problem:** with 5 % parts the ratio can be off ≈±8 % (≈±1 V at 12.6 V); firmware uses a fixed 5.7 (Battery.hpp:59).
  - **Fix:** specify 1 % in the schematic, or add per-channel calibration.
  - Decision: (2026-12-09) Hidden field `Tolerance` = `1%` added to R16–R21 in the schematic (same pattern as C4's `Voltage` field); it shows up in the BOM export. Root README balance-lead note now says to use 1 % resistors. No board change. ERC 0, DRC 0, 0 parity.
  - Correction (2026-12-09): the schematic-only field caused 6 `footprint_symbol_field_mismatch` warnings (missed in the first DRC summary). The `Tolerance` field was added to the R16–R21 footprints on the board too; DRC now 0 violations, 0 unconnected, 0 footprint errors.

- [x] **46. Schematic has no title block; revision not logged**
  - **Problem:** Gerber job file says `"Revision": "rev?"`. Silk says Rev1.5 (08.12.26); this list only records up to Rev1.4.
  - **Fix:** title block with Rev1.5 in schematic and PCB, log the bump.
  - Decision: (2026-12-09) Title block added to the schematic and the board: title "auto_flight plane PCB", date 2026-12-08, rev "Rev1.5", company "Universegame", comment 1 = repo URL. Gerber job file now reports `"Revision": "Rev1.5"`. ERC 0, DRC 0.
  - Follow-up (2026-12-09, user request): single source for the revision. Project text variables `BOARD_REV` = "Rev1.5" and `BOARD_DATE` = "2026-12-08" in `plane_pcb.kicad_pro` (Project Settings → Text Variables). Schematic and board title blocks use `${BOARD_REV}` / `${BOARD_DATE}`; both silkscreen revision texts are `${REVISION}\n(${ISSUE_DATE})` (resolved from the board title block), so a revision bump is one edit. Date format now ISO; the front text moved from x=232 to x=229 to stay off the board edge. Gerber job file still reports "Rev1.5".
  - **Rev1.5 contents** (since Rev1.4, 2026-12-05): real module sizes (item 31: barometer outline, level shifter rows 10.16 mm), Heltec V4 footprint/symbol (item 33), component spacing and mounting-hole moves for the cockpit mount, JLC trace-distance fixes, wide vias. The 2026-12-09 review fixes (items 34–45: /BAL_GND 0.5 mm, Heltec V4 silk/courtyard/3D, GND clearance 0.35 + stitching vias, R22 to the bottom side, solder-side track spacing, H2 moved, silk text 1.0/0.15, GPS on GPIO39/38, 1 % dividers) are also under Rev1.5 with the 2026-12-08 date (user decision; no Rev1.6 bump).

- [-] **47. Module silkscreen: no body outlines / pin functions; Power1 label unclear**
  - **Problem:** imu1, GPS_Modul1, U1 and ADS1115 only have a pin-1 square, no outline or VCC/GND text. Power1 says only "Power + -" next to the 3S balance JST.
  - **Fix:** add body outlines (from the 3D models) and a VCC/GND marker; label Power1 "5V BEC IN".
  - Decision: (2026-12-09) Accepted, no change (user: not necessary).

### Nits

- [~] **48. Small cleanups (bundle)** (part A done 2026-12-09; rest postponed/accepted)
  - Silk DRC: "−" at (241.1,116) clipped by the edge (move to x=240.5); JP3 reference overlaps its outline (move to y≈123.2).
  - Junk copper: zero-length SBUS_RX segment at (200.198,82.698); 2 µm gap in 5V at (209.66,72.5); doubled GND (235,101)→(237,101) and 5V (168.5,99.5–100.5); overlapping GND stubs on H3; stubs ending inside pads (LevelShifter1.3/.5, SERVO4 at 171.25,85.69).
  - Rules: remove dead H4/H5 DRU rule; board min_clearance 0 → 0.2; min_via_annular_width 0.1 → 0.15; min_hole_to_hole 0.25 → 0.5; optional Power netclass for /5V, /5V_SERVO, /GND_MAIN.
  - Git: stale `hardware/circuits/plane_pcb.stl` (39 MB), `plane_pcb.3mf`, `plane_pcb.zip`, `plane.nets.json`, `plane.parts.json`. Export zip contains `__MACOSX/` and `.DS_Store` (re-zip with `zip -r -X`).
  - Refdes conventions (lora1, imu1, Power1, U2 for a transistor → Q1, …), J1–J4 values "J1"… → "Servo 1"…, German/English mix. Optional.
  - Silk wording: "Serial"→"SBUS", trailing newlines in 'Serial'/'GND' texts, JP2/JP3 function text, board name, date format.
  - Magnetometer ≈14 mm from the 1 mm GND return: calibrate with servos powered.
  - GT-U8 module size unverified: measure it (could reach H6 or overhang the right edge).
  - LevelShifter1 3D socket models still at old row spacing (±6.25/±5.5 vs pads ±6.35/±5.08).
  - /5V track under the GPS module inside the zone cut-out (fine for a top patch antenna).
  - Item 30 note: GPIO34 is VGNSS_Ctrl on V4 and the V4 has PSRAM; pick other pins when re-opened. Mark pad 33 (GPIO26) as PSRAM CS in the V4 symbol.
  - Optional: 10 µF on /3V3 near the GPS and on /5V before JP1; 10k base-emitter resistor on U2.
  - Firmware: `motor_controller/src/main.cpp` DEBUG_I2C/DEBUG_PLANE/VIRTUAL_DEBUG disable SBUS; turn off before flight.
  - Decision: (2026-12-09) Part A done:
    - Junk copper: zero-length SBUS_RX segment removed (neighbour snapped to (200.198,82.698)); micro gaps closed in /5V at (209.66,72.5) and /GND_MAIN at (225,112.55); doubled segments removed (GND 0.2 mm (235,101)→(237,101) inside the 1 mm track, /5V (168.5,99.5–100.5)).
    - Rules: dead H4/H5 rule removed from `.kicad_dru`; board min_clearance 0 → 0.2, min_via_annular_width 0.1 → 0.15, min_hole_to_hole 0.25 → 0.5 (board already complies).
    - LevelShifter1 PinSocket_1x06 3D models: offsets (∓6.25, ±5.5) → (∓6.35, ±5.08), checked by STEP export (centred on the pad rows); cockpit `make pcb3d` re-run.
    - V4 symbol Description (library, schematic, board footprint field): "Do not use pin 33 (GPIO26, PSRAM CS on the S3R2), pin 29 (GPIO34, VGNSS_Ctrl), pin 16 (GPIO5, V4.3 front-end CTX) or pins 13/18 (GPIO2/GPIO7, front-end enable/power)". Item 30's GPIO33/34 proposal is superseded: GPIO34 is VGNSS_Ctrl on the V4.
    - Already done earlier in the review: silk DRC items, "Serial"/newline wording, date format.
    - Not done (user: only part A): stale git files (`hardware/circuits/plane_pcb.stl`, `.3mf`, `.zip`, `plane.nets.json`, `plane.parts.json`), refdes renaming, optional capacitors / U2 base-emitter resistor, Power netclass. Notes only: magnetometer calibration, GT-U8 size, /5V under the GPS, motor_controller DEBUG defines.
    - Zones refilled. ERC 0; DRC 0 violations, 0 unconnected, 0 footprint errors; 0 parity.

- [x] **49. Battery dividers draw 0.44 / 0.37 / 0.22 mA from the cells (found 2026-12-14)**
  - **Problem:** 47k/10k dividers (8.25 kΩ source resistance) drain the pack noticeably whenever the balance lead is plugged in (see item 17). Pulling JP3 does not stop it: GND_MAIN then floats at the middle tap (≈8.4 V) and ≈74 µA still flows CELL3 → dividers → CELL1.
  - **Trade-off:** ADS1115 input impedance at ±4.096 V is only typ. 6 MΩ common-mode / 15 MΩ differential, so the loading error grows with source resistance: ≈0.2 % (now), ≈0.9 % (220k/47k), ≈1.9 % (470k/100k, ≈80 mV per cell). C1–C3 (100 nF) keep the input steady at 220k/47k (τ ≈ 39 ms).
  - Decision: (2026-12-14) R17/R19/R21 47k → 220k, R16/R18/R20 10k → 47k (1 %, 1206, same footprints) in schematic and board. Ratio 5.70 → 5.68; full 3S gives 2.22 V at the ADC (±4.096 V range unchanged). Drain now ≈94 / 79 / 47 µA. Firmware: `voltageDividerRatio = (220 + 47) / 47` in `shared_components/battery/Battery.hpp`; root README balance-lead note updated (storage advice stays). Revision BOARD_REV Rev1.6 → Rev1.6_1 (project text variable + board property). ERC 0; DRC 0 violations, 0 unconnected, 0 parity.

---

## Verified correct (no action)
- **Heltec V3.2:** symbol pins 1–36 match the official map. Footprint has 2.54 mm pitch, rows 22.86 mm apart, 1.0 mm drill, and is not mirrored.
- **Heltec GPIO use:** only GPIO47 (SDA), GPIO48 (SCL) and GPIO39 (GPS RX). No strapping pins or pins the board uses internally. Matches firmware.
- **Nano:** pin order and footprint are correct. Servos on D9–D12, I2C on A4/A5 (slave 0x42), SBUS on D0; all match `motor_controller/src/main.cpp`.
- **Sensor headers:** GY-521, ADS1115, GT-U8 and the level converter all have the correct pin 1 and pin order.
- **Level shifting:** low side on 3V3, high side on 5V. ESP SCL/SDA → LV3/LV4 → HV3/HV4 → Nano A5/A4. Nothing at 5V reaches an ESP pin directly.
- **I2C:** SDA/SCL are not swapped anywhere. Addresses don't conflict (0x68, 0x76, magnetometer, 0x48 with ADDR to GND).
- **Battery sensing:** 47k/10k dividers give a ratio of 0.1754, matching `Battery.hpp`. Maximum 2.21 V at 4.2 V per cell. Balance-connector pin order is standard.
- **SBUS inverter:** R7 4k7 to the base and R8 4k7 pull-up to 5V (correct, since it feeds the 5V Nano). The transistor switches fully on.
- **C4 polarity:** + is on /5V.
- **Servo headers:** J1–J4 and SBUS are all GND / +5V / signal.
- **PCB footprints:** all 33 schematic parts are on the PCB with the right lib IDs and pad counts, and their pad nets match the netlist (no stale nets).
- **Copper:** after a zone refill, no opens, no shorts, no dangling tracks.
- **Board outline:** closed. Vias are 0.6/0.3 mm. No copper breaks the edge-clearance rule.

---

## Change log
- **2026-12-04, batch approved by the user (items 2, 6, 7, 10):** JP1 and JP2 added to the schematic as Conn_01x02 with footprint PinHeader_1x02_P2.54mm_Vertical. C4 and SBUS value silkscreen moved to make room. After the change: ERC 63 (unchanged), DRC 21 violations / 0 unconnected / 22 parity (all unchanged, only pre-existing items).
- **2026-12-04, item 8:** board-only footprints renamed and flagged. DRC: 21 violations (unchanged), 0 unconnected, 0 parity issues.
- **2026-12-04, item 12:** GPS RX connected. ERC 63 → 61 (the two unconnected-pin errors are gone). DRC: 21 violations (unchanged), 0 unconnected, 0 parity issues.
- **2026-12-04, item 12 follow-up:** GPS RX/TX swapped at the MCU (GPIO6 = RX, GPIO39 = TX). ERC 61, DRC 21 violations / 0 unconnected / 0 parity (unchanged).
- **2026-12-04, items 13–16:** ERC 61 → 0. DRC 21 violations (unchanged), 0 unconnected, 0 parity issues.
- **2026-12-04, item 13 revised:** direct GND replaced by the 10k pull-down R22. ERC 0, DRC 21 violations (unchanged) / 0 unconnected / 0 parity.
- **2026-12-05, items 17–19:** README note, JP3 balance ground jumper, ADS1115 gain ±4.096 V. ERC 0. DRC 27 violations (all 27 already present before JP3; 6 of them come from the 1 mm GND widening in bbbd4a0, see item 23), 0 unconnected, 0 parity issues.
- **2026-12-05, item 24:** balance connector pinout reversed. ERC 0. DRC 28 (unchanged; includes the JP3 pad 1 clearance from the hand-routed GND track, see item 23), 0 unconnected, 0 parity issues.
- **2026-12-05, item 24 revised:** vias removed, pins routed to the nearest divider, ADC channel order reversed in firmware, GND pad made rectangular. ERC 0, DRC 29, 0 unconnected, 0 parity.
- **2026-12-05, item 24 marker + item 23:** JST pin-1 silkscreen marker moved to pad 4. Item 23 GND reroutes. ERC 0, DRC 22 (the 21 old silkscreen/courtyard items + lib_footprint_mismatch for the balance connector), 0 unconnected, 0 parity issues.
- **2026-12-05, items 20, 21 + DRC cleanup:** Heltec outline shifted, descriptions/README updated, level shifter outline and labels, balance connector footprint in auto_flight.pretty, plane_pcb.kicad_dru. Plane: ERC 0, DRC 0, 0 unconnected, 0 parity issues.
- **2026-12-05, items 27, 28 (22 and 29 closed without change):** 1S/3S labels swapped, revision Rev1.4. DRC 0 violations, 0 unconnected, 0 parity issues.
- **2026-12-07, item 31:** level shifter rows 11.0 mm, barometer module outline 13.1 mm, 3D models regenerated. ERC 0, DRC 0 violations, 0 unconnected, 0 parity issues.
- **2026-12-07, item 31 follow-up:** level shifter rows 10.16 mm. ERC unchanged (schematic untouched), DRC 1 (item 32, pre-existing), 0 unconnected, 0 parity issues.
- **2026-12-07, item 33:** Heltec V4 footprint (extra 2×2 pins, V4 outline) and V4 symbol with GPIO15–18. ERC 0, DRC 4 (all pre-existing), 0 unconnected, 0 parity issues.
- **2026-12-09, review:** items 34–48 added. Item 35 accepted without change.
- **2026-12-09, items 34, 36 (32 resolved):** /BAL_GND 0.5 mm (user), zones refilled; Heltec V4 silkscreen, GPIO15–18 labels, courtyard and V4 3D model. ERC 0, DRC 6, 0 unconnected, 0 parity issues.
- **2026-12-09, item 38 (37 postponed):** GND zone clearance 0.35 mm + 7 stitching vias. ERC 0, DRC 4, 0 unconnected, 0 parity issues.
- **2026-12-09, item 39:** R22 moved to the bottom side next to imu1.7. ERC 0, DRC 3, 0 unconnected, 0 parity issues.
- **2026-12-09, item 40:** solder-side tracks moved away from header pins (31 segments). ERC 0, DRC 3, 0 unconnected, 0 parity issues.
- **2026-12-09, item 41:** H2 up 1.5 mm, QR code up 0.7 mm, cockpit mounts + PCB STL regenerated. ERC 0, DRC 3, 0 unconnected, 0 parity issues.
- **2026-12-09, items 42, 43:** 42 accepted; 43 silkscreen text resized to 1.0/0.15 mm (labels to be re-placed by the user). DRC 26 (silk only), 0 unconnected, 0 parity issues.
- **2026-12-09, item 43 done:** remaining labels placed, SBUS schematic value synced. ERC 0, DRC 0, 0 unconnected, 0 parity issues.
- **2026-12-09, item 44 + library sync:** Nano/Heltec V4 library labels synced from the board; GPS moved to GPIO39 (RX) / GPIO38 (TX); firmware GPS pins updated in Kconfig + flight_controller/base_station sdkconfig. ERC 0, DRC 0, 0 unconnected, 0 parity issues.
- **2026-12-09, item 45:** 1 % tolerance field on the battery dividers. ERC 0, DRC 0, 0 unconnected, 0 parity issues.
- **2026-12-09, item 46:** title blocks (Rev1.5, 2026-12-08) in schematic and board. ERC 0, DRC 0, 0 unconnected, 0 parity issues.
- **2026-12-09, revision variables:** BOARD_REV / BOARD_DATE text variables drive title blocks and silkscreen; Tolerance field synced to the board footprints. ERC 0, DRC 0 (all three counters), 0 parity issues.
- **2026-12-09, item 48 part A, item 47 accepted:** junk copper, rules, level-shifter socket models, V4 pin note. ERC 0, DRC 0 (all counters), 0 parity issues.
- **2026-12-09, cockpit Makefile:** `make stl` / `make pcbstl` now export the populated PCB to `hardware/cockpit/stl/plane_pcb.stl` for test-fit prints; the manual exports `hardware/circuits/plane_pcb.stl` and `plane_pcb.3mf` removed from git (`git rm`, not committed).
- **2026-12-14, item 49:** battery dividers 220k/47k, firmware ratio updated, BOARD_REV Rev1.6_1. ERC 0, DRC 0, 0 unconnected, 0 parity issues.
