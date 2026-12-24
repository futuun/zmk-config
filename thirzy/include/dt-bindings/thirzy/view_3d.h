/*
 * Directions for &a3o, &a3p and &a3z: the model follows them on the screen,
 * with the Fusion plugin's default settings.
 *
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <dt-bindings/zmk/pointing.h>

/* &a3o */
#define ORBIT_LEFT MOVE_X(1)
#define ORBIT_RIGHT MOVE_X(-1)
#define ORBIT_UP MOVE_Y(-1)
#define ORBIT_DOWN MOVE_Y(1)

/* &a3p */
#define PAN_LEFT MOVE_X(-1)
#define PAN_RIGHT MOVE_X(1)
#define PAN_UP MOVE_Y(-1)
#define PAN_DOWN MOVE_Y(1)

/* &a3z */
#define ZOOM_IN MOVE_Y(1)
#define ZOOM_OUT MOVE_Y(-1)
#define ROLL_LEFT MOVE_X(-1)
#define ROLL_RIGHT MOVE_X(1)
