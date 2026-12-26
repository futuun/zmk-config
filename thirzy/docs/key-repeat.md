# Speed: key repeat, mouse and scrolling

One number per key says how fast it goes while it's held all the way down. Pressed
less deep, it's slower.

- **Keys that type** repeat that many times per second. At half the depth, they repeat
  half as often.
- **Mouse and scroll keys** (`&ax`) move that many units per second. Their speed
  grows with the square of depth, which makes small movements easier. The curve is
  set in `&analog_mouse`.

The keyboard repeats keys by itself, so it can be faster than the computer allows, and
works for keys the computer can't repeat, such as `&uc`. Turn the computer's own key
repeat off.

## Every key

```dts
&kscan0 {
    default-repeat-per-second = <25>;
};
```

This is for keys that type: letters, symbols, Enter, Backspace, `&uc`, mod-morphs and the
taps of hold-taps. Anything else, such as modifiers, mouse buttons, media keys and layer
switches, only repeats if its layer says so. Without this line, the default is `0`: off.

## Per key and layer

Lists like the ones in [key-feel.md](key-feel.md), one number per key:

```dts
nav {
    bindings = < ... >;
    repeat-per-second = <
        _ _ _ _ _    1200 1200 1200 1200 17
        _ _ _ _ _      67   67   67   67  _
        ...
    >;
    repeat-after-tap = <
        _ _ _ _ _       _    _    _    _  1
        _ _ _ _ _       _    _    _    _  _
        ...
    >;
};
```

- `repeat-per-second`: `0` is off, `_` is the default. Up to 99, or 32767 for mouse and
  scroll keys, which always need their own.
- `repeat-after-tap`: `1` if the key has to be tapped and then held to repeat, `0` if
  holding it is enough. Good for letters, which are easily held a little too long.
  `default-repeat-after-tap;` in `&kscan0` makes it `1` for all keys without their own.

Two more settings go in `&kscan0`, next to the default:

- `repeat-delay-ms = <200>`: how long a key is held before it repeats.
- `repeat-tap-ms = <175>`: with `repeat-after-tap`, the longest time between the two
  presses.

On a split keyboard, `&ax` keys work on both halves. The half that doesn't run the keymap
needs a `zmk,input-split` per `thirzy,analog-mouse` to send its movement over, see
`split_mouse` in the Thirzy's shield (`boards/shields/thirzy/`). Keys that type always
repeat at full speed on that half: the keymap doesn't know how deep they are.

## Slower and faster

Hold `&spd 25` and everything goes at 25 percent of its speed: key repeat, mouse and
scrolling. `&spd 200` doubles it. With several held, the last one pressed counts. Keys
never repeat more than 100 times per second.

## Turbo buttons

A gamepad or 3D mouse button (`&bp`) with a `repeat-per-second` presses itself again and
again while it's held: `15` is 15 times per second all the way down, and less when it's
held less deep.

- It starts right away, and other keys don't stop it. Several can go at once.
- It's down half of the time and let go for the other half, at least 17 ms each. That makes
  29 times per second the fastest.
- Up to 16 times per second, a game at 60 frames per second sees every press. Above that it
  misses some, because Bluetooth only sends every 15 ms: at 29 it sees about 24.
- `default-repeat-after-tap` leaves it alone. With its own `repeat-after-tap` of `1`, holding
  the button just holds it, and a tap before that makes it turbo.

## What repeats

- The key's whole binding, with the modifiers held at that moment. With Shift and Option
  held, a Polish L repeats `Ł`. Let go of Shift and it goes on with `ł`, let go of
  Option too and it's `l`.
- The last key pressed. Another key stops it, and when you let that one go, the first
  one starts again after the delay. Modifiers, mouse keys and `&spd` don't stop it.
- Nothing after a layer change, until you press the key again.

## Home-row mods

Holding a hold-tap is for its modifier, so it always has to be tapped first to repeat.
Its `quick-tap-ms` has to be at least `repeat-tap-ms`, which the build checks. If the tap
is `&uc`, it also needs `require-prior-idle-ms`.
