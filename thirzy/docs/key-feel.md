# Key feel

How deep a key has to go before it presses, and how far it has to come up before
it can press again, for every key and per layer. Also which keys are opposites. All of it
goes in the keymap.

Depths are in percent of each key's own travel: 0 is at rest, 100 is pressed all
the way down. The firmware measures both ends for every key, so 40 is the same
depth on all of them. With 3.5 mm switches, 1% is 0.035 mm.

Press every key all the way down once on a new keyboard. Until then it presses
early, at about 36% instead of 40%.

## Every key

```dts
&kscan0 {
    default-actuation-percent = <40>;
    default-rapid-trigger-percent = <10>;
};
```

With these, a key presses at 40%. Without them, it's 57% and rapid trigger is off.

A key releases a little above where it pressed, so a finger held right there can't
make it flicker. The firmware sets that gap itself, to 12 times the noise it measures
on each key. On the Thirzy a key that presses at 40% releases at about 35%. A key set
shallower than about 20% has less room for the gap, and can flicker if you hold it
right at its press point.

## Rapid trigger

Lets you tap a key again without bringing it all the way up. With
`default-rapid-trigger-percent = <10>`, a key at the bottom releases once it has
come up 10% of its travel, and presses again once it has gone down 10% from where
you turned around. `0` turns it off.

- A lower number needs less movement, but a bouncing finger can then type a letter
  twice. The firmware never goes below that same gap: on the Thirzy it's about 5% for
  a key pressed to 40%, and 2% at 80%.
- The first press still happens at the actuation depth, and a key never presses
  again above that depth.
- It only works for the first 200 ms after each press. After that the key counts as
  held and releases at its normal point (about 35% above), so easing off doesn't let go of
  Shift. `default-rapid-trigger-always;` removes the 200 ms, so a held key also releases
  as soon as it comes up. That suits games, where you stop walking by lifting a little.
  Best set per key: not for home-row mods, or keys whose repeat you slow down by easing off.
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
            rapid-trigger-always = <
                _ _ _ _ _     _  _  _  _ _
                _ _ _ _ _     1  1  1  1 _
                ...
            >;
            socd-pair = <
                _ _ _ _ _     1  2  2  1 _
                _ _ _ _ _     _  _  _  _ _
                ...
            >;
        };
    };
};
```

`"thirzy,keymap"` has to come first. Each list is optional, and has one number per
key, in the same order as `bindings`. In `actuation-percent`:

- `1` to `99`: presses at that depth.
- `0`: presses as soon as it can tell a press from noise. On the Thirzy that's about
  8% down, so 1 to 7 do the same. Good for mouse keys, which move faster the deeper
  they go.

In `rapid-trigger-percent`, `0` is off and `1` to `99` is how far the key has to move.
In `rapid-trigger-always`, `1` is on and `0` is off.

In `socd-pair`, `1` to `99` is the number of the pair, and `0` is none.

In all of them, `_` is the default (from `&kscan0`, no pair for `socd-pair`), or on a
`&trans` key the value of the layer below.

A layer without a list works like one full of `_`. The build fails if a number is
missing or out of range.

## Opposite keys (SOCD)

For keys that make no sense together, such as left and right. Give both the same
number in `socd-pair`. While both are down, only one of them counts. Let it go, and
the other one takes over again. Different pairs don't affect each other, so diagonals
work.

Which one counts is set per pair, by its number:

```dts
&kscan0 {
    default-socd-mode = "last-wins";
    socd-deepest-pairs = <1 2>;
    socd-decelerating-pairs = <3 4>;
};
```

- `last-wins`: the last one pressed, however deep. The default.
- `deepest`: the deepest one. It changes over as you press one deeper than the other.
- `decelerating`: the deepest one too, but the other one's depth is taken off its own.
  With left at 60% and right at 45%, left moves the mouse as if it was at 15%. With both
  equally deep, it stops. Only for mouse and scroll keys: for others it's the same as
  `deepest`.

`default-socd-mode` is for the pairs that aren't in a list. `socd-last-wins-pairs` is
there for when the default is another mode. A number means the same pair on every layer,
so give pairs that need different modes different numbers. Any numbers from 1 to 99 will
do: they can have gaps, and a mode list can name pairs that no layer uses.

- It works for any binding: arrows, mouse, scrolling or letters.
- Both keys have to be on the same half of a split keyboard.
- If the layer changes while both are down, the other one doesn't come back until you
  press it again.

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
