/*
 * 3D mouse for the computer (src/joystick.c).
 *
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <stdbool.h>
#include <stdint.h>

/* A VIEW_ button from dt-bindings/thirzy/axis.h */
void thirzy_joystick_button(uint32_t button, bool pressed);
