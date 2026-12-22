# Plan: Thirzy on the XIAO nRF54LM20A Sense

Goal: find out whether the nRF54LM20A reads the Hall sensors better than the nRF52840, on a spare rev 1 PCB with 13 switches, before any ZMK port. Background: ~/Projects/keyboard/notes/xiao-nrf54lm20a.md.

## Hardware prep
- Solder the XIAO nRF54LM20A Sense onto a spare rev 1 PCB, Plus pads included; first check there's no copper under its extra pads (its battery pads sit ~0.6 mm further in).
- Flashing and logs go through the on-board SAMD11 (SWD and a USB serial port): the nRF54 itself has no USB. The IPEX4 antenna only matters once Bluetooth runs.
- Fit the 13 switches; the 5 empty positions read their sensor's zero field (half the sensor rail), so they double as rail monitors.

## Step 1: bare Zephyr bring-up, no ZMK
- Separate west workspace on Zephyr v4.5, the first release with this board (`xiao_nrf54lm20a/nrf54lm20a/cpuapp`).
- Hello world over the SAMD11 serial port, `west flash` through the SAMD11; IMU and microphone regulator off in an overlay; the nPM1300 charger driver started early (Seeed warns of boot loops otherwise).
- Check the pin map against the schematic: rows on D0-D2 (AIN0-2), columns on D3-D10 as plain GPIO outputs.

## Step 2: ADC measurements in a small Zephyr app (nrfx HAL)
- Scan like rev 1: one column on, 50 µs settle, the 3 rows, column off. Internal 0.9 V reference, gain 2/6 (2.7 V full scale), 12 and 14 bit.
- Noise per key at 1x to 16x averaging, with and without chopping, and the scan time of each setting.
- A settle sweep like settle_sweep.py; rows should now be ~1-3 µs apart instead of ~8.
- Sensor rail drift: log the empty positions over warm-up, battery vs USB, and typing load. If it moves, test dividing every reading by it (ratiometric in software, no PCB change).
- Baseline to beat, rev 1 on the nRF52: σ 2.0 counts at 2x, 0.58 ms per scan. Its logs are in nRF52-logs/: r-os*.log (noise per averaging level), exp-right-settle.log (settle curve), right-10-min-2.log (current firmware), exp-intref.log (the nRF52's internal reference, the only kind the nRF54 has).

## Decision point
- Port only if noise for the scan time is clearly better and the rail correction holds. Otherwise: an EXTREF divider on D5 (PCB change), or stay on the nRF52.

## Step 3: ZMK, if it's a go
- Start from the community ZMK port to Zephyr 4.5 (or ZMK's own move, if it has landed); add a ZMK board for this XIAO, Bluetooth only.
- Scan driver: GPPI instead of nrfx_ppi (gone in nrfx 4), a TIMER2x instance, the nRF54 SAADC (one BURST setting for all channels, per-channel timing, no 241/276 reset, keep the drain after calibration). Avoid DPPIC20 channel 8, which the Bluetooth controller uses but nrfx doesn't reserve.
- hall_keys, the analog mouse and the behaviors carry over unchanged. Battery from the nPM1300 (a small adapter for ZMK), the cutoff's USB check from the PMIC, the status light on P1.22-24.
- Standalone first, not split: the other half stays on the nRF52 and ZMK's Zephyr 4.1, and a mixed split is its own question.

## Risks
- On paper each conversion is no quieter (9 effective bits on both); the gain is speed and chopping.
- The sensors' separate buck puts its ripple and drift straight into the readings.
- ZMK on the nRF54 is unofficial, and Bluetooth split on it is untested.
