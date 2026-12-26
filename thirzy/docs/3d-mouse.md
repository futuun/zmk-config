# 3D mouse

Orbit, pan and zoom in CAD with the keys, faster the deeper they go.

While a layer with keys for it is active, the computer sees a SpaceMouse next to the
keyboard. It's there over Bluetooth only, not over USB, and only tried on macOS.

## On the computer

It needs one of these drivers, not both:

- **[3Dconnexion's](https://3dconnexion.com/us/drivers/)**, the best choice. Works in Fusion
  and Shapr3D. It installs a system extension: allow it in the system settings, then restart.
- **[Axial](https://github.com/consi/axial)**, open source, without a system extension. Works
  in Fusion, but not in Shapr3D.

Speeds, directions and what the two buttons do are set in the driver.

If the driver doesn't see the 3D mouse:

- Leave the layer for 2 seconds and come back. It's needed after restarting the computer
  with the layer active.
- After changing `spacemouse-id`, forget the keyboard in the Bluetooth settings and pair it
  again.

Without a driver, Steam takes the 3D mouse for a controller.

## In the keymap

- `&ax` moves the view: `&ax ORBIT_LEFT`, `&ax PAN_UP`, `&ax ZOOM_IN`, `&ax ROLL_RIGHT`.
  Combine directions like this: `&ax (ORBIT_LEFT | ZOOM_IN)`.
- `&bp VIEW_BUTTON_1` and `&bp VIEW_BUTTON_2` press its buttons.

All the names are in `dt-bindings/thirzy/axis.h`.

The `&ax` keys work like mouse keys:

- `repeat-per-second` is how far a key held all the way down pushes the SpaceMouse: 350 is
  as far as it goes. See [key-repeat.md](key-repeat.md) for the lists.
- `&spd` pushes it less far.
- Give them an actuation of 0 and no rapid trigger, and make opposite keys a decelerating
  pair, see [key-feel.md](key-feel.md).
- They work on both halves of a split keyboard.

## The SpaceMouse's id

The drivers only accept 3Dconnexion's own ids. `spacemouse-id` in the `thirzy,space-mouse`
node gives the 3D mouse one, and the keyboard and gamepad keep theirs. The id belongs to
3Dconnexion, so use it for your own keyboard only.

It needs `CONFIG_BT_DIS=n` for the half that runs the keymap, and a patch for ZMK that
allows it (`config/zephyr/patches/zmk/optional-dis.patch`). Don't put 3D keys and gamepad
keys on the same layer: the gamepad would get this id too, or the 3D mouse would be gone.
