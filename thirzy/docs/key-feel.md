# Key feel

How deep a key has to go before it presses, and how far it has to come up before
it can press again, for every key and per layer. All of it goes in the keymap.

Depths are in percent of each key's own travel: 0 is at rest, 100 is pressed all
the way down. The firmware measures both ends for every key, so 40 is the same
depth on all of them. With 3.5 mm switches, 1% is 0.035 mm.

Press every key all the way down once on a new keyboard. Until then it presses
early, at about 36% instead of 40%.

## Every key

```dts
&kscan0 {
    default-actuation-percent = <40>;
    release-hysteresis-percent = <6>;
    default-rapid-trigger-percent = <10>;
};
```

With these, a key presses at 40% on its way down, stays pressed on its way back
up, and releases at 34% (40 − 6). The gap keeps a key held near 40% from
flickering. Without these lines, it's 57 and 6, and rapid trigger is off.

## Rapid trigger

Lets you tap a key again without bringing it all the way up. With
`default-rapid-trigger-percent = <10>`, a key at the bottom releases once it has
come up 10% of its travel, and presses again once it has gone down 10% from where
you turned around. `0` turns it off.

- A lower number needs less movement, but a bouncing finger can then type a letter
  twice. The firmware never goes below 12 times the key's own noise: on the Thirzy
  that's about 5% for a key pressed to 40%, and 2% at 80%.
- The first press still happens at the actuation depth, and a key never presses
  again above that depth.
- It only works for the first 200 ms after each press. After that the key counts as
  held and releases at its normal point (34% above), so easing off doesn't let go of
  Shift.
- Turn it off for mouse keys: there, coming up means slowing down.

## Per key and layer

```dts
#include <dt-bindings/thirzy/keymap.h>

/ {
    keymap {
        compatible = "thirzy,keymap", "zmk,keymap";

        nav {
            bindings = < ... >;
            actuation-percent = <
                _ _ _ _ _     0  0  0  0 _
                _ _ _ _ _    25 25 25 25 _
                ...
            >;
            rapid-trigger-percent = <
                _ _ _ _ _     0  0  0  0 _
                _ _ _ _ _     _  _  _  _ _
                ...
            >;
        };
    };
};
```

`"thirzy,keymap"` has to come first. Both lists are optional, and have one number per
key, in the same order as `bindings`. In `actuation-percent`:

- `1` to `99`: presses at that depth.
- `0`: presses as soon as it can tell a press from noise. On the Thirzy that's about
  8% down, so 1 to 7 do the same. Good for mouse keys, which move faster the deeper
  they go.

In `rapid-trigger-percent`, `0` is off and `1` to `99` is how far the key has to move.

In both, `_` is the default from `&kscan0`, or on a `&trans` key the value of the
layer below.

A layer without a list works like one full of `_`. The build fails if a number is
missing or out of range.

## When the layer changes

- A key that's down keeps its old settings until you let go of it.
- A key you're still letting go of has to come up to its new release point before it
  can press again. So a letter doesn't fire as a mouse key when you switch layers.

On a split keyboard:

- Each half has its own copy of the lists. Flash both after changing a list or the
  order of the layers.
- The half that doesn't run the keymap hears of a layer change up to 0.24 s late.
  Until then its keys use the old layer's settings.
- After that half reconnects, it uses the base layer's settings for up to 5 s.
