/*
 * Directions for &ax, Fusion's buttons for &jskp and gamepad buttons for &gkp.
 * Directions can be combined: (ORBIT_LEFT | ZOOM_IN), but only within the mouse,
 * the 3D view or the gamepad.
 *
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <zephyr/dt-bindings/dt-util.h>

/* One bit per direction, in the order of directions[] in src/behavior_analog_axis.c */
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

#define LSTICK_LEFT BIT(20)
#define LSTICK_RIGHT BIT(21)
#define LSTICK_UP BIT(22)
#define LSTICK_DOWN BIT(23)
#define RSTICK_LEFT BIT(24)
#define RSTICK_RIGHT BIT(25)
#define RSTICK_UP BIT(26)
#define RSTICK_DOWN BIT(27)
#define LTRIGGER BIT(28)
#define RTRIGGER BIT(29)

/* Which of them move what */
#define AXIS_MOUSE 0x000000ff
#define AXIS_VIEW 0x000fff00
#define AXIS_GAMEPAD 0x3ff00000

/* What the Fusion plugin does on &jskp's buttons */
#define VIEW_FIT 0
#define VIEW_HOME 1

/* For &gkp, with Xbox names. The numbers are the ones Linux and Android expect */
#define PAD_A 0
#define PAD_B 1
#define PAD_X 3
#define PAD_Y 4
#define PAD_LB 6
#define PAD_RB 7
#define PAD_BACK 10
#define PAD_START 11
#define PAD_GUIDE 12
#define PAD_LS 13
#define PAD_RS 14
#define PAD_SHARE 15
#define DPAD_LEFT 16
#define DPAD_RIGHT 17
#define DPAD_UP 18
#define DPAD_DOWN 19

#define PAD_BUTTONS 20
