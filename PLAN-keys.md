# Per-key actuation, rapid trigger, SOCD, key repeat

One step at a time, each tried on the keyboard before the next. Nothing gets
committed unless the user asks. Builds on steps 4-8 of PLAN.md.

Each step gets user docs as it's built, in `thirzy/docs/`: the Hall code becomes
a module of its own (step 5), and they move with it (the user, 2026-12-24).

## Where it stands (2026-12-24, uncommitted)

- **Step 1 is done:** it works on the nRF54 keyboard (the user, 2026-12-24).
- If regular keys feel like they press early (the user wasn't sure on
  2026-12-23): the key logic hasn't changed, but a key that hasn't been pressed
  all the way down since its last calibration presses at about 36% instead of 40%
  (simulated). `&recal`, then press every key down fully once. To measure it,
  `./build.sh nrf54 debug` and press a key slowly: `act` has its setting, and the
  first `down` line how deep it was, both in percent.
- **Step 2 works** at 10% on every key, off for FUNCTION's mouse and scroll keys: "feels
  great" after a 60 s typing test (the user, 2026-12-24). Still open: whether 10% stays
  once they lift less, and whether to drop `release-hysteresis-percent`.
- Typing recorded before it, `strokes-{left,right}.log`: never commit them.
- Checked: the simulator passes; the nRF52 and nRF54 halves build; the compiled
  lists match the keymap; a throwaway keymap full of `&trans` keys gets the right
  value on every combination of layers; a wrong count, a value of 100, a decimal
  and a wrong `compatible` each stop the build.

## 1. Actuation per key, per layer (built)

Everything is set per key, in lists inside each layer, laid out like `bindings`
(the user's call, 2026-12-23): actuation, rapid trigger, SOCD and repeat, mouse
and scroll keys included.

```dts
keymap {
    compatible = "thirzy,keymap", "zmk,keymap";

    fn {
        bindings = < ... >;
        actuation-percent = <_ _ 40 0 ...>;  // one per position
    };
};
```

- **Whole numbers in `<>`**, since devicetree has no decimals there. 1% is
  0.035 mm, and one reading's noise is 0.4-0.8% of the travel already.
- `_` means "use the default" (`dt-bindings/thirzy/keymap.h`), since 0 means "as
  shallow as noise allows".
- **Names say the unit, and defaults say so** (the user's call):
  `default-actuation-percent` in `&kscan0`, `actuation-percent` in the layers.
- **The two compatibles** let layers have properties ZMK doesn't know, without
  patching ZMK. Zephyr takes the first one that has a binding, so ours comes first
  and includes ZMK's.
- A `&trans` key without a value of its own uses the lower layer's, like its
  binding (agreed). Any other key without one uses the default.
- Both halves have the lists built in. On a layer change the right half sends the
  active layers to the left one, through a behavior that runs on both (`layers`).
  - The left half hears of it up to 0.24 s later, since it sleeps through up to
    30 connection events of 7.5 ms.
  - It goes back to the default layer when the link drops. ZMK doesn't tell when
    it's back, so while another layer is active the right half sends again every
    5 s.
- `&amv`/`&asc` lost their own `actuation-percent`; FUNCTION's list has their 0.
- The next lists go in `thirzy,keymap.yaml` and `thirzy/src/key_lists.c`.

## 2. Rapid trigger (`hall_keys.c`, built)

- **What the recording shows** (median values):
  - All ~140 double letters came up past 16% in between and registered as two
    presses. Each took 170-195 ms from press to press, of which 60-75 ms with the key
    above 16%. Rapid trigger can't shorten that part.
  - Releasing after a 10% rise would come 18 ms sooner than at 34%. At 5% it's 21 ms.
  - Bounce at the bottom is no problem: from 5% up to 15% there was one extra press in
    ~740 keystrokes, an S that came up from 97% to 70% and went down again.
  - Held keys stay deep: easing off was 1-3% on nearly all holds, 14% at most, and
    the one shallow hold (Backspace) never came above 59%. 34% leaves plenty of room.
- The user builds it anyway, as the recording can't show what they'd do with it: they
  lift that far because the keys don't work otherwise.
- A key releases once it rises 10% of the travel from its deepest point, and presses
  again after going down as much, never above its actuation depth. At least 12 times
  the key's noise. From 90% deep it always presses again, since a key let go near the
  bottom may not have 10% left.
- Only for 200 ms after a press, then back to the normal release point, so easing off
  a held home-row Shift doesn't let it go. A constant (`RAPID_MS`); games may want it
  as a setting.
- Off for mouse keys, where coming up means slowing down.
- Replaying the recording through the real code at 10%: one extra press in 733 (the S
  above), no held key let go early, releases 18 ms sooner.
- Suggested, for the user to decide: **drop `release-hysteresis-percent`** (they
  asked whether anyone should set it at all, 2026-12-24).
  - The firmware can do better: a gap of 12 times the key's own noise, which it
    measures already. That never flickered in a simulation, held in the middle of the
    gap for 2 minutes. It's 8-9% of the travel for a key set to 20%, 5-6% at 40% and
    2% at 80%, and about double for an nRF54 on USB. One fixed number can't fit all.
  - Until a key has measured its noise, up to 31 s after a start on USB (simulated),
    it has to assume more than the 2.7 counts it does now: USB has 4.6.
  - Held keys don't need a bigger gap: see the recording.
  - Not per key: a home-row key is both a letter and Shift, so only how long it's held
    tells them apart.
- Set per key and layer in `rapid-trigger-percent`, like actuation;
  `default-rapid-trigger-percent` in `&kscan0` for the rest. 0 is off.

## 3. SOCD for mouse and scroll (`analog_mouse.c`)

- Opposite directions subtract from each other now. Instead, the last one
  pressed wins, and letting it go returns to the one still held. Diagonals keep
  working.
- Set in a `socd` list: keys with the same number are a pair, 0 for none. Arrows
  use it too.

## 4. Key repeat, with SOCD for arrows

- macOS repeat is off: its fastest is too slow for the user, and it can't
  repeat `&uc` keys, since those send a finished sequence on press.
- A module of our own, `repeat/`, next to `battery/`. The last key pressed
  repeats; letting it go resumes the one still held.
- Set in lists too: the interval in ms (0: no repeat), the one at full depth, and
  whether the key needs tap-then-hold. The delay can start as one setting for all.
- 200 ms delay. Unicode every 60 ms (10 Bluetooth reports per character).
  Backspace/Delete and arrows faster the deeper they're pressed: 40 ms at the
  actuation point, 15 ms at the bottom, both settings, fixed speed optional.
- Depth is an optional hook the Hall code fills in, so `repeat/` works on any
  keyboard. Right half only, where Backspace and the arrows are.
- The user wants to choose per key whether plain letters repeat, off at first.
- Tap-then-hold (tap, then press again and hold) starts a repeat on unicode and
  letters, so home-row mods act like the other keys. A plain hold does on
  Backspace and arrows.
- A repeat runs the key's whole binding again (release, then press), so it works
  for `&kp`, `&uc` and morphs alike. Letting go of Option early turns `łłł` into
  `łłłlll`; the user is fine with that.
- Watch out for home-row mods: a key held as Ctrl or Shift must not repeat, and
  a repeat has to come out as the tap at once. ZMK's quick tap does that only
  within 175 ms of the last tap, less than the 200 ms delay.
- [chelming/zmk-behavior-key-turbo](https://github.com/chelming/zmk-behavior-key-turbo)
  doesn't fit: one timer shared by every key, one parameter only, no license.

## 5. Later

- Move the scan, `hall_keys`, analog mouse, recalibration and simulator into
  their own module once 1-3 have settled, with `docs/` and what `thirzy/README.md`
  says about them. Repeat stays separate.
- Different actions at different depths (home-row mods): worth exploring, last.
