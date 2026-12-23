# Battery

ZMK module for keyboards with one lithium cell per half:

- The level can follow your cell's own discharge curve, between the voltages
  you call empty and full.
- macOS shows both halves, as L and R, and hides one that's off or has no
  battery.
- On USB, a cell put in, taken out or switched off shows up within seconds.
- On battery power, a half turns itself off at 0%.

## Add it to a keyboard

1. Pass this directory to the build in `ZMK_EXTRA_MODULES` (see `build.sh`).
2. Describe the battery in the shield:

   ```dts
   / {
       chosen {
           zmk,battery = &battery;
       };

       battery: battery {
           compatible = "zmk,battery-sensor";
           voltage-sensor = <&divider>; // such as Zephyr's voltage-divider
           empty-millivolts = <3400>;
           full-millivolts = <4170>;
       };
   };
   ```

   With an nPM1300 power chip, use `zmk,battery-npm1300` instead. Every
   setting is in `dts/bindings/`. The charge current and end voltage are
   Zephyr's own settings, on the charger's node: `current-microamp` and
   `term-microvolt` for an nPM1300.
3. On the half that talks to the computer, set `CONFIG_BT_BAS=n` and
   `CONFIG_ZMK_SPLIT_BLE_CENTRAL_BATTERY_LEVEL_FETCHING=y`. If that's the right
   half, also `CONFIG_BATTERY_CENTRAL_ON_RIGHT=y`, or L and R are swapped.
4. For a Mac, set `CONFIG_BATTERY_SIDES_MACOS_WORKAROUND=y` there too. Without
   it, System Settings shows no battery while the halves are less than 10
   percentage points apart, such as 40% and 49%. `Kconfig` explains why.

## Calibrate

Measure the cell with a meter, put it back in, and compare with the log
(`Battery not charging, 65%, 3915 mV`).

| Setting | Value |
|---|---|
| `offset-millivolts` | The meter's voltage minus the log's, while not charging |
| `charging-rise-millivolts` | How much the log's voltage goes up when charging starts |
| `empty-millivolts` | Where the half should turn itself off |
| `full-millivolts` | A charged cell, an hour or so after it left the charger |

## Your cell's curve

Without a curve, the level comes from ZMK's own formula, a straight line from
3.45 to 4.2 V. Your cell's discharge curve gets it closer: its voltage at 0,
10, ... 100% of its capacity, in µV. Zephyr has one for a typical LiPo:

```dts
#include <zephyr/dt-bindings/battery/battery.h>

&battery {
    ocv-capacity-table-0 = <BATTERY_OCV_CURVE_LITHIUM_ION_POLYMER_DEFAULT>;
};
```

The `-0` comes from Linux, where a battery can have one curve per temperature
(`-0`, `-1`, ...). Zephyr only supports the first.

For any other cell, give the numbers yourself:

```dts
&battery {
    ocv-capacity-table-0 = <2640000 3100000 3300000 3480000 3590000 3700000
                            3800000 3880000 4000000 4080000 4190000>;
};
```

To get the numbers from the cell's data sheet:

1. Find the graph of voltage against discharged capacity (mAh). Use the line
   for the lowest current, often 0.2C: a keyboard draws next to nothing.
2. The line starts at 100% and ends at 0%. Split the capacity in between into
   ten equal steps, and read the voltage at each.
3. Write down all 11 voltages from 0% to 100%: 3.48 V is `3480000`.

Reading by eye is fine: 0.02 V off moves the level by about 2%. If there's no
graph, let a charger that records the voltage discharge the cell slowly. At a
constant current, time works like capacity.

The curve covers the whole cell. `empty-millivolts` and `full-millivolts` pick
the part you use.

## Files

| Path | What |
|---|---|
| `src/battery.c` | Voltage to level |
| `src/battery_sensor.c`, `src/battery_npm1300.c` | The voltage, and whether a cell is there and charging |
| `src/sides.c` | Both halves' levels, for the computer |
| `src/updates.c` | The quick checks on USB |
| `src/cutoff.c` | Turning off at 0% |
