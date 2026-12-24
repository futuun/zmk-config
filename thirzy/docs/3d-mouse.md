# 3D mouse

Orbit, pan and zoom in CAD with the keys, faster the deeper they go. The keyboard shows
up as a six-axis joystick next to the keyboard and mouse, through
[zmk-hid-joystick](https://github.com/badjeff/zmk-hid-joystick).

## On the computer

- **Fusion**: [TrackpuckTools-Fusion360](https://github.com/badjeff/TrackpuckTools-Fusion360).
  Its default settings fit. If an axis goes the wrong way, make its scale negative.
- **Blender**: [TrackpuckTools-Blender](https://github.com/badjeff/TrackpuckTools-Blender).

After flashing it for the first time, forget the keyboard in the computer's Bluetooth
settings and pair it again. Otherwise the computer doesn't notice the joystick.

## In the keymap

- `&ax` moves the view: `&ax ORBIT_LEFT`, `&ax PAN_UP`, `&ax ZOOM_IN`, `&ax ROLL_RIGHT`.
  Combine directions like this: `&ax (ORBIT_LEFT | ZOOM_IN)`.
- `&jskp` presses a joystick button. In Fusion, `&jskp VIEW_FIT` fits the view and
  `&jskp VIEW_HOME` goes to the home view.

All the names are in `dt-bindings/thirzy/axis.h`.

The `&ax` keys work like mouse keys:

- Their speed is in `repeat-per-second`, see [key-repeat.md](key-repeat.md). They can go up
  to about 8000 per second, `&spd` included.
- `&spd` slows them down.
- Give them an actuation of 0 and no rapid trigger, and make opposite keys a decelerating
  pair, see [key-feel.md](key-feel.md).
- They work on both halves of a split keyboard.
