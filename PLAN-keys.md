# Per-key actuation, rapid trigger, SOCD, key repeat

One step at a time, each tried on the keyboard before the next. Nothing gets
committed unless the user asks. Builds on steps 4-8 of PLAN.md.

Each step gets user docs as it's built, in `thirzy/docs/`: the Hall code becomes
a module of its own (step 7), and they move with it (the user, 2026-12-24).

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
  once they lift less.
- **Step 3 works** in its first version, last one wins, with `release-hysteresis-percent`
  gone (the user, 2026-12-24).
- **A SOCD mode per pair works** too (the user's idea, 2026-12-24): scroll deepest, mouse
  decelerating, arrows last wins.
- **Step 4, key repeat, works** (the user, 2026-12-24).
- **The user's additions to step 4 work too** (2026-12-24): one speed per key, at full depth, the rest
  in proportion; a default for every key that types; mouse and scroll speeds in the same
  list; repeat's defaults in `&kscan0`, like the others;
  `&spd` for key repeat too.
- **Rapid trigger on held keys is built, not tried yet**: `rapid-trigger-always` per key,
  `default-rapid-trigger-always` for all, off in the user's keymap.
- **Step 5, the 3D mouse, works in Fusion** and Shapr3D, over Bluetooth on the nRF54
  (the user, 2026-12-24). `&to 5` on FUNCTION opens its layer. A hold-tap there (`&mo 5`
  after 200 ms, or space) never opened it on the keyboard, though it did in QEMU. The cause
  wasn't found; one guess is rapid trigger letting go within the 200 ms.
- **The 3D keys work on the left half too** (the user, 2026-12-24: mouse in the right hand,
  3D mouse in the left). `split_3d` (`zmk,input-split`) sends the movement over, one message
  per axis every 15 ms, and `&spd` runs on both halves. 3D keys held on both halves at once
  lagged a little with badjeff's add-in, fine for the user. Not tried with the drivers.
  - The layers are only for trying things out for now (the user), so the 3D layer's other
    keys can wait. It needs no Shift: orbit has its own keys.
- **One behavior for all movement works** (the user's idea, 2026-12-24):
  `&ax` for `&amv`, `&asc`, `&a3o`, `&a3p` and `&a3z`, `&spd` for `&aspd`. Directions are
  bits, so one key can combine them.
  - `&bp` (the user's name) is the same for buttons, of the gamepad and the 3D mouse. Not
    `&kp`: ZMK only takes keyboard and media keys there. Mouse buttons stay with `&mkp`.
  - With a `repeat-per-second`, `&bp` is a turbo button (the user). Each one goes on by
    itself, without the delay, and is let go for half of the time: a game only looks once per
    frame. Turbo A and B are on the GAMEPAD layer. Not tried on the keyboard yet. What a game
    sees at which speed is calculated for the 15 ms measured on this Mac, not measured.
- **Mouse and scroll work on the left half too**, no different from the right (the user,
  2026-12-24). `split_mouse`, every 7 ms
  instead of 5, for the 7.5 ms slots between the halves. The `L MOUSE` layer is for trying it.
  - ZMK only found the first of two inputs on a half, as on the Kyria. Patched
    (`config/zephyr/patches/zmk/split-inputs.patch`), could go upstream. The module needs
    the fix in ZMK for this.
- **The left half's battery got stuck at 0%** after a Mac restart or pairing, until a key press
  there. ZMK set it to 0 when any connection ended, the Mac's too. Patched
  (`battery-on-disconnect.patch`), could go upstream. Works (the user, 2026-12-26).
- **Each device is only there on layers with keys for it** (the user). The 3D mouse has the
  SpaceMouse's format and its own id, see step 5. badjeff's joystick and plugins are gone:
  3Dconnexion's driver and Axial are better options (the user, 2026-12-26).
- Steam needs its setup once per computer: it only knows a controller by its USB ids, and
  the gamepad has the keyboard's, which all ZMK keyboards share. An Xbox's ids would fix
  it, but the whole keyboard would have to take them.
- **The gamepad works** in Steam: sticks, triggers, all buttons, and it comes and goes with
  its layer (the user, 2026-12-24). `PAD_SHARE` came later
  and works too.
  `thirzy/docs/gamepad.md`; on the GAMEPAD layer.
  - Our own Bluetooth service, not badjeff's module: his axes only send movement, for his
    add-in, and his devices can't come and go.
  - It only exists while a layer with gamepad keys is active (the user's idea). Tested with
    a dummy on macOS 2026-12-24: it appeared on all 4 layer changes without pairing again,
    and went on all 3 back, while the keyboard stayed.
- Each device has a fixed place in the Bluetooth list (`src/hid_device.h`): sharing one, the
  Mac took the 3D mouse for the gamepad it remembered.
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
- The mouse keys lost their own `actuation-percent`; FUNCTION's list has their 0.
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
- **No hysteresis setting**: a key releases 12 times its own noise above its press
  point. Simulated, that doesn't flicker from 35% down, at any noise measured so far.
  At 20% on an nRF54 on USB there isn't room for it. Until a key has measured its
  noise, it assumes 4.6 counts, the noisiest so far.
- Set per key and layer in `rapid-trigger-percent`, like actuation;
  `default-rapid-trigger-percent` in `&kscan0` for the rest. 0 is off.

## 3. SOCD for mouse, scroll and arrows (`hall_keys.c`, built)

- Three modes, per pair number in `&kscan0`: the last one pressed wins, the deepest wins,
  or the deepest with the other's depth taken off. Letting it go returns to the one still
  held. Diagonals keep working.
- In the key logic, not in `analog_mouse.c`: the losing key counts as let go, so it
  works for any binding.
- Set in a `socd-pair` list: keys with the same number are a pair, 0 for none. Both have
  to be on the same half.
- After a layer change the losing key doesn't come back: it would press what it does on
  the new layer.

## 4. Key repeat (`thirzy/src/repeat_keys.c`, built)

- macOS repeat is off: its fastest is too slow for the user, and it can't repeat `&uc`
  keys, since those send a finished sequence on press.
- **Lists in each layer** (the user, 2026-12-24, over a behavior around each binding), in
  repeats per second. So it's part of the Hall module, not one of its own: a keymap can
  only have one binding with extra properties.
- A repeat runs the key's whole binding again with the modifiers held by then: `Ł`, then
  `ł` without Shift, then `l` without Option (the user). So l repeats too.
- One number per key, at full depth, the rest in proportion to depth (the user).
  Backspace, Delete and arrows: 67 on a plain hold, so 27 at the actuation point.
  Everything else: off (unicode keys worked at 17, tap then hold, but the user doesn't
  need them).
- `default-repeat-per-second` is for all keys that type, off here. It leaves modifiers,
  mouse buttons and layer keys alone: a repeat would let go of them.
- `&ax` takes its speed from the same list, and only the direction from its
  parameter. It keeps its own curve, the square of depth.
- Home-row mods: a repeat hands the key back to the hold-tap with the time it was really
  pressed, so it counts as a quick tap and comes out at once.
- `&uc` sends its digits through ZMK's queue (at once here, 25 ms per character with its default delays), so a repeat waits
  until that's empty.
- Bluetooth to the Mac takes about 250-260 messages per second, on the nRF52 and the
  nRF54 alike (`./build.sh rate`, 2026-12-24), in groups about every 15 ms. 200 per second
  all arrived. A repeat is two messages, so the limit of 100 repeats per second fits; a
  Polish letter is 10, so at most about 25 of those per second.
- In the recording, none of the 141 doubles would have repeated by accident at 200 ms.
- Checked with ZMK in QEMU (`qemu_cortex_m3`): `Ł` to `l`, home-row letters and Shift,
  Delete to Backspace, a letter typed during Backspace, arrows with SOCD's order, Shift
  added to a repeating arrow, a layer change.

## 5. 3D mouse and gamepad

The user wants to steer CAD with key depth. How to use it: `thirzy/docs/3d-mouse.md`.
`analog_mouse.c` runs twice, for the mouse and for the 3D axes. Checked in QEMU: speeds,
two axes at once, `&spd`.

- **A copy of a SpaceMouse Wireless BT** (`src/space_mouse.c`), Bluetooth only. The docs
  recommend 3Dconnexion's driver, with [Axial](https://github.com/consi/axial) as the second
  choice (the user).
  - 3Dconnexion's driver: Shapr3D works on the 3D layer and Steam on the gamepad's (the user,
    2026-12-25). Axial: Fusion works, Shapr3D doesn't (the user). Not tried: Windows, Linux.
  - Both need 3Dconnexion's id. With it on the whole keyboard, their driver takes the
    gamepad too. So the keyboard's Device Information service makes way for the 3D
    mouse's while that's there: macOS only looks at the id when a device arrives. ZMK builds
    its own in, hence `optional-dis.patch`.
  - With both services in the list, macOS picks one per pairing: with the same firmware, one
    pairing never worked and the next always did. With one, it worked over three pairings, and
    so does switching straight between 3D and GAMEPAD (the user, 2026-12-26).
  - After a restart on the 3D layer, the driver starts later than the 3D mouse and misses
    it. Leaving the layer and coming back helps, good enough (the user).
  - The id isn't ours, so it's a setting. Axial could take ZMK's instead, if they agree.
- Started with [badjeff/zmk-hid-joystick](https://github.com/badjeff/zmk-hid-joystick) and his
  Fusion plugin, dropped later: each app needs a plugin, and it moves the view even when its
  app is in the background.
- An axis is two keys, the depth of one minus the other's, like decelerating SOCD. Six axes
  are 12 keys.
- One message every 15 ms is enough, and Bluetooth has room for it.

## 6. Home-row mods by depth or speed

Before the move, so it's easier to experiment (the user). Not by bottoming out: that
happens often while typing on these linear switches. The user's idea is the speed of the
press, since a deliberate modifier press may differ from typing. The recorded strokes
can show whether it does.

Several actions on one key by depth: no, a gimmick (the user).

## 7. Its own module

- Move the scan, `hall_keys`, analog mouse, recalibration and simulator into
  their own module, with `docs/` and what `thirzy/README.md` says about them. Key repeat
  goes along.
- Make its parts optional (the user): the scan with actuation, rapid trigger and SOCD always
  in, and key repeat, mouse and 3D mouse each with a switch. Key repeat is the one that can't
  be left out today. It's for clarity, not size: all of it is under 20 kB.
