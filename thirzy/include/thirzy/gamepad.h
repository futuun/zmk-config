/*
 * Gamepad for the computer (src/gamepad.c).
 *
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <stdbool.h>
#include <stdint.h>

/* BUTTONS_GAMEPAD of the buttons in dt-bindings/thirzy/axis.h */
void thirzy_gamepad_buttons(uint32_t changed, bool pressed);
