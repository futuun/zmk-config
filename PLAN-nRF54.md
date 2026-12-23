# Plan: Thirzy on the XIAO nRF54LM20A Sense

Goal: run ZMK on the second pair of rev 1 PCBs, which have the nRF54LM20A Sense soldered on. Right half first, with 13 switches. Whether it reads the sensors better than the nRF52 is worth knowing, but decides nothing. Background: ~/Projects/keyboard/notes/xiao-nrf54lm20a.md.

## Step 1: Zephyr 4.5 on the nRF52 halves
- The nRF54LM20A needs Zephyr 4.5 and ZMK is still on 4.1. What ZMK needs for it is in config/zephyr/, and build.sh applies it.
- It builds since 2026-12-22. Left to do: flash both halves and use them until they're as stable as before. The last 4.1 firmware is in firmware/zephyr-4.1/.

## Step 2: ZMK on the right nRF54 half, on its own
- Look at Framework's ZMK fork first (github.com/FrameworkComputer/zmk): their wireless keyboard has the same chip and power chip, and its firmware was due to be published.
- Flashing and logs go through the on-board SAMD11. Use `west flash --verify`, as a failed flash was once reported as a success, and never a mass erase.
- The nRF54 has no USB of its own, so it's Bluetooth only: fit the antenna. Solder BAT+, or the sensor rail feeds back into the unused LED driver.
- Zephyr's hello world first, then a ZMK board based on Zephyr's `xiao_nrf54lm20a/nrf54lm20a/cpuapp`, paired with the Mac. No split yet, so the daily keyboard's pairings stay out of it.
- Off in the overlay: uart21, i2c22 and spi23 (their pins are our columns), the adc node (our driver programs the ADC itself), and the supply of the IMU and microphone. BUCK2 stays on, it feeds the sensors.
- Start the nPM1300 charger driver early: Seeed warns of boot loops otherwise.

## Step 3: key scan
- Right half: rows P1.00, P1.31, P1.30 (AIN0-2), columns P1.29, P1.08, P1.09, P1.04, P1.05, P1.06. Left half: columns P1.06, P1.09, P1.08, P1.07, P1.03, P1.29. Check them against the schematic.
- Ready for both chips: the timer-to-ADC link, the ADC input numbers and the key events. hall_keys, the analog mouse and the behaviors carry over unchanged.
- To write: a TIMER2x instance, the ADC's internal 0.9 V reference, one BURST setting for all channels, no 241/276 reset. Keep the drain after calibration. Avoid DPPIC20 channel 8, which Bluetooth uses but nrfx doesn't reserve.
- The driver already marks the 5 positions without a switch. They read half the sensor rail, so they also show how steady it is.

## Step 4: the rest
- Battery level and USB detection from the nPM1300, the battery cutoff, the status light on P1.22-24.
- The left half, then the split.
- Compare noise and scan time with the nRF52 (2.0 counts at 2x, 0.58 ms per scan, logs in nRF52-logs/). In mV: a count is 0.81 mV there and 0.66 mV here.

## Risks
- The sensors get their own buck regulator, so its ripple and drift go straight into the readings. If that shows, divide every reading by an empty position's. Or give the ADC the rail as its reference on D5: on the right half a 1.8k resistor between J5 pins 7 and 8 does it, the left half would need a PCB change.
- ZMK's Bluetooth split on the nRF54 is untested as far as we know. One report of this XIAO never showing up over Bluetooth on a newer Zephyr was closed unsolved.
