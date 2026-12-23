# Plan: Thirzy on the XIAO nRF54LM20A Sense

Goal: run ZMK on the second pair of rev 1 PCBs, which have the nRF54LM20A Sense soldered on. Both halves run, with all 36 switches since 2026-12-23. Whether it reads the sensors better than the nRF52 is worth knowing, but decides nothing. Background: ~/Projects/keyboard/notes/xiao-nrf54lm20a.md.

## Step 1: Zephyr 4.5 on the nRF52 halves
- The nRF54LM20A needs Zephyr 4.5 and ZMK is still on 4.1. What ZMK needs for it is in config/zephyr/, and build.sh applies it.
- The right half runs on it since 2026-12-22, with its old settings. Left to do: both halves after a wipe and a new pairing, then use them until they're as stable as before. The last 4.1 firmware is in firmware/zephyr-4.1/.

## Step 2: ZMK on the right nRF54 half, on its own
- Works since 2026-12-22, with the antenna and on battery: all 13 keys read cleanly and type over Bluetooth. `./build.sh nrf54 debug`, `./flash.sh nrf54 right debug`, then read the log from its USB port.
- It needs its antenna: it's Bluetooth only (the nRF54 has no USB of its own), and the XIAO has none built in. The Mac gets -53 dBm with it, and got -90 without, where the link kept dropping.
- On its first boot, still without the antenna, it went silent for 40 seconds, until a reset. That was probably the radio, but a crash isn't ruled out. It restarts after one now, and the log shows it.
- It runs from USB power too, no battery needed; the red charge light flickers then. Do solder the XIAO's own BAT+ pad (28) to the PCB, or the sensor rail feeds back into the unused LED driver.
- It pairs as "Thirzy 54", to tell the two keyboards apart on the Mac.
- It uses Zephyr's own board, `xiao_nrf54lm20a/nrf54lm20a/cpuapp`. A ZMK variant of that would lose Seeed's start order for the power chip, and they warn of boot loops without it. What differs from the nRF52 is in thirzy/boards/shields/thirzy/boards/.
- Never erase the whole chip: the next flash can fail and still look fine, so flash.sh also verifies. `./build.sh nrf54 wipe` clears the settings.
- If the log stays empty, try Zephyr's hello_world. If only Bluetooth is missing, its peripheral_hids sample.

## Step 3: key scan
- One driver for both chips. The nRF52 firmware came out byte for byte the same.
- Columns use the XIAO's own pin names (D3-D10), so both XIAOs share one list per half.
- `zero-field` is the middle of what positions without a switch read: 2492 to 2519 on the right half, 2508 to 2541 on the left. The driver takes a key for empty only within 40 counts of it.
- First log against the nRF52 at the same averaging (logs in nRF52-logs/): 3.0 mV of noise instead of 1.6, 0.53 ms per scan instead of 0.58. Averaging 4x (0.64 ms per scan) only took 13% off, 4.5 to 3.9 counts, so more won't help: the noise is slower than the averaging. It's the sensors' supply rippling at ~14 kHz, and only on USB: on battery the noise is as low as the nRF52's (0.24% of a press).

## Step 4: the rest
- Battery level and cutoff through the power chip work, tried on 2026-12-23. The cutoff uses its ship mode, which cuts all power on the XIAO until USB is plugged in. The power switch wakes it too, but only after about half a minute off: the capacitors keep the chip asleep.
- The battery code is a module of its own since 2026-12-23, `battery/`, shared by both chips. The Mac shows each half's battery as L and R, and hides one that's off or has no battery. It draws no charging icon for L and R, only for a single battery. The left half's charging state is passed on too. When the halves are less than 10 percentage points apart (40% and 49%), System Settings would show neither, so the fuller one is then reported as charging (`CONFIG_BATTERY_SIDES_MACOS_WORKAROUND`).
- Tried with cells at 3.27, 3.21 and 3.15 V: noise and settling stay as with a full one, but below ~3.3 V the sensors' supply sinks with the cell, and every reading with it. Keys press up to 0.07, 0.3 and 0.65 mm early, and some vanish at 3.15 V. So the cutoff here is 3.3 V, not the nRF52's 3.1 V. The chip's own supply drops further (3.026 V), so scaling the readings by it won't work.
- To go as low as the nRF52, the ADC needs the sensors' supply as its reference (see Risks).
- The charger is set to 300 mA and 4.15 V (the XIAO's defaults: 150 mA and 4.2 V, which is ±1%). It stops after 7 h until USB is replugged, so ~2 Ah per plug-in. It can do up to 800 mA, but the 0.61 ohm between cell and chip slows it down early above ~450 mA.

## Step 5: both halves
- They run as a split since 2026-12-23, with all 36 switches since that evening.
- After a longer break (tried with 40 and 75 s), either half is back within about a second of starting. After a quick restart it takes ~5 s, because the other half needs 4 s to notice.
- 92,000 encrypted packets in 5.5 minutes, none garbled, and the right half types at full speed while it looks for the left one. Zephyr has an open bug with garbled packets on the nRF54L (#117954, the Mac logs reason 761). If it ever shows up here, the fix is in PR #118083.
- Signal at the right half: the left one -41 dBm, the Mac -51.
- In the bottom case with the metal legs, the Mac gets -67 dBm instead of -53. The nRF52 had -68 in that case and has -54 out of it. If the link drops, move the antenna away from the legs and the cell first.
- The two keyboards can't mix up their halves, a paired half only answers its own. Just don't wipe both keyboards at the same time.
- Against the nRF52, both on USB: a scan takes as long (0.6 ms), but with 4 samples per reading instead of 2. With 4, the nRF52 needed 0.73 ms. The noise is 0.38% of a press instead of 0.25% (see step 3).
- With the better-printed plate, the left half's bulge is smaller: T sits 0.2 mm higher than a typical key, it was 0.5 mm. The right half's highest key is at 0.3 mm, as before. That's worked out from the magnets' readings, so it's good to about 0.1 mm.
- The right XIAO's D0 joint cracked during assembly and is resoldered. The top row and ' stopped working, and read 650 to 1,100 instead of about 2,690.
- Next: typing on battery, then daily use.

## Risks
- The sensors get their own buck regulator, so its ripple and drift go straight into the readings. The empty positions read 0.45% higher in the second log than in the first, which is harmless. If it gets worse, divide every reading by an empty position's. Or give the ADC the rail as its reference on D5: on the right half a 1.8k resistor between J5 pins 7 and 8 does it, the left half would need a PCB change.
- When the left half reconnects, ZMK looks up its keys once, and gives up if the right half has no free send buffer just then (`Discover failed(err -12)` in the log). The left half then does nothing until one of them restarts. Seen once, while a test kept those buffers full. The nRF52 has the same code.
- One report of this XIAO never showing up over Bluetooth on a newer Zephyr was closed unsolved.
