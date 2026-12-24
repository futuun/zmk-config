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

| Behavior | Directions |
|---|---|
| `&a3o` orbits | `ORBIT_LEFT`, `ORBIT_RIGHT`, `ORBIT_UP`, `ORBIT_DOWN` |
| `&a3p` pans | `PAN_LEFT`, `PAN_RIGHT`, `PAN_UP`, `PAN_DOWN` |
| `&a3z` zooms and rolls | `ZOOM_IN`, `ZOOM_OUT`, `ROLL_LEFT`, `ROLL_RIGHT` |
| `&a3b` is a joystick button | `0` fits the view in Fusion, `1` goes to the home view |

The directions are in `dt-bindings/thirzy/view_3d.h`.

These keys work like mouse keys:

- Their speed is in `repeat-per-second`, see [key-repeat.md](key-repeat.md). They can go up
  to about 8000 per second, `&aspd` included.
- `&aspd` slows them down.
- Give them an actuation of 0 and no rapid trigger, and make opposite keys a decelerating
  pair, see [key-feel.md](key-feel.md).
- On a split keyboard, they have to be on the half that runs the keymap.
