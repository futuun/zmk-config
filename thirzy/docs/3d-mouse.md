# 3D mouse

Orbit, pan and zoom in CAD with the keys, faster the deeper they go.

If the keymap has keys for it, the computer sees a six-axis joystick next to the keyboard,
of the kind [zmk-hid-joystick](https://github.com/badjeff/zmk-hid-joystick) makes. It's
there over Bluetooth only, not over USB.

## On the computer

- **Fusion**: [TrackpuckTools-Fusion360](https://github.com/badjeff/TrackpuckTools-Fusion360).
  Its default settings fit. If an axis goes the wrong way, make its scale negative.
- **Blender**: [TrackpuckTools-Blender](https://github.com/badjeff/TrackpuckTools-Blender).

If the computer doesn't notice the joystick after you add its first key, forget the keyboard
in the Bluetooth settings and pair it again.

Steam takes the joystick for a controller. Leave it out of Steam's setup.

## In the keymap

- `&ax` moves the view: `&ax ORBIT_LEFT`, `&ax PAN_UP`, `&ax ZOOM_IN`, `&ax ROLL_RIGHT`.
  Combine directions like this: `&ax (ORBIT_LEFT | ZOOM_IN)`.
- `&jskp` presses one of the joystick's 16 buttons, 0 to 15. In Fusion, `&jskp VIEW_FIT` fits the view and
  `&jskp VIEW_HOME` goes to the home view.

All the names are in `dt-bindings/thirzy/axis.h`.

The `&ax` keys work like mouse keys:

- Their speed is in `repeat-per-second`, see [key-repeat.md](key-repeat.md). They can go up
  to about 8000 per second, `&spd` included.
- `&spd` slows them down.
- Give them an actuation of 0 and no rapid trigger, and make opposite keys a decelerating
  pair, see [key-feel.md](key-feel.md).
- They work on both halves of a split keyboard.
