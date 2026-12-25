/*
 * Gamepad for the computer (src/gamepad.c).
 *
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <stdbool.h>
#include <stdint.h>

/* A PAD_ or DPAD_ button from dt-bindings/thirzy/axis.h */
void thirzy_gamepad_button(uint32_t button, bool pressed);
