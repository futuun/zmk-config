/*
 * Directions for &ax, and Fusion's buttons for &jskp. Directions can be
 * combined: (ORBIT_LEFT | ZOOM_IN).
 *
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <zephyr/dt-bindings/dt-util.h>

/* Two bits per axis, the negative direction first: axes[] in src/behavior_analog_axis.c */
#define MOUSE_LEFT BIT(0)
#define MOUSE_RIGHT BIT(1)
#define MOUSE_UP BIT(2)
#define MOUSE_DOWN BIT(3)

#define SCROLL_LEFT BIT(4)
#define SCROLL_RIGHT BIT(5)
#define SCROLL_DOWN BIT(6)
#define SCROLL_UP BIT(7)

/* The model follows these on the screen, with the Fusion plugin's default settings */
#define ORBIT_RIGHT BIT(8)
#define ORBIT_LEFT BIT(9)
#define ORBIT_UP BIT(10)
#define ORBIT_DOWN BIT(11)

#define PAN_LEFT BIT(12)
#define PAN_RIGHT BIT(13)
#define PAN_UP BIT(14)
#define PAN_DOWN BIT(15)

#define ZOOM_OUT BIT(16)
#define ZOOM_IN BIT(17)
#define ROLL_LEFT BIT(18)
#define ROLL_RIGHT BIT(19)

#define AXIS_DIRECTIONS 20

/* What the Fusion plugin does on &jskp's buttons */
#define VIEW_FIT 0
#define VIEW_HOME 1
