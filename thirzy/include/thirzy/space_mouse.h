/*
 * 3D mouse for the computer (src/space_mouse.c).
 *
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <stdbool.h>
#include <stdint.h>

/* One bit per button, VIEW_BUTTON_1 first */
void thirzy_space_mouse_buttons(uint16_t changed, bool pressed);
