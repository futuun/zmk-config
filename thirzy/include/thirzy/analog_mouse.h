/*
 * Analog mouse (src/analog_mouse.c).
 *
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <stdint.h>

#include <zephyr/device.h>

/*
 * Move while the key at a keymap position on this half is held, at speed units
 * per second at full depth, sent as code. Once per axis the key moves.
 */
void thirzy_analog_mouse_press(const struct device *dev, uint32_t position, uint16_t code,
                               int16_t speed);

/* All axes of the key */
void thirzy_analog_mouse_release(const struct device *dev, uint32_t position);
