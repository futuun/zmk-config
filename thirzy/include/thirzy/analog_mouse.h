/*
 * Analog mouse (src/analog_mouse.c).
 *
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <stdint.h>

/*
 * Move while the key at a keymap position on this half is held. x and y are
 * the speeds at full depth, in units per second, sent as x_code and y_code.
 */
void thirzy_analog_mouse_press(uint32_t position, uint16_t x_code, uint16_t y_code, int16_t x,
                               int16_t y);

void thirzy_analog_mouse_release(uint32_t position);

/*
 * While the speed key at a keymap position is held, all movement goes at
 * percent of its speed. With several held, the last one pressed wins.
 */
void thirzy_analog_mouse_speed_press(uint32_t position, uint16_t percent);

void thirzy_analog_mouse_speed_release(uint32_t position);
