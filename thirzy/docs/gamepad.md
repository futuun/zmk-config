# Gamepad

Two sticks, two triggers, 12 buttons and a D-pad on the keys. The sticks and triggers go as
far as their keys are down, and stay there while you hold them.

The computer only sees the gamepad while a layer with gamepad keys is active, and for a
second after. It appears within about a second, with no need to pair again. It's there over
Bluetooth only, not over USB.

## In the keymap

- `&ax` moves a stick or a trigger: `&ax LSTICK_LEFT`, `&ax RSTICK_UP`, `&ax RTRIGGER`.
- `&bp` presses a button: `&bp PAD_A`, `&bp PAD_LB`, `&bp DPAD_LEFT`. Combine buttons like
  this: `&bp (DPAD_UP | DPAD_LEFT)`. With a `repeat-per-second` it's a turbo button, see
  [key-repeat.md](key-repeat.md#turbo-buttons).

All the names are in `dt-bindings/thirzy/axis.h`. The buttons have Xbox names.

For the sticks and triggers:

- Leave their `repeat-per-second` at `_`: they have a position, not a speed.
- `&spd 50` lets them go half as far.
- Give them an actuation of 0 and no rapid trigger, and make opposite keys a decelerating
  pair, see [key-feel.md](key-feel.md).
- They work on both halves of a split keyboard. The half that doesn't run the keymap needs
  a `zmk,input-split` for its `thirzy,analog-stick`, see `split_stick` in the Thirzy's
  shield (`boards/shields/thirzy/`).

## On the computer

Any program that takes a standard gamepad can use it. Steam on a Mac doesn't know it, so it
asks which button is which the first time, and remembers that. PAD_BACK is its
"back/view/share" and PAD_SHARE its "share/capture". macOS doesn't list the gamepad under
Game Controllers.

To skip that, copy this line first, then start Steam's setup for the gamepad and choose
"paste from clipboard". The first two items have to be there: Steam reads them as the
controller's id and name, and puts in the real id itself.

```
05000000501d00005e61000001000000,Thirzy,a:b0,b:b1,x:b3,y:b4,dpleft:h0.8,dpright:h0.2,dpup:h0.1,dpdown:h0.4,leftx:a0,lefty:a1,leftstick:b13,rightx:a2,righty:a3,rightstick:b14,leftshoulder:b6,lefttrigger:a5,rightshoulder:b7,righttrigger:a4,back:b10,start:b11,guide:b12,misc1:b15
```
