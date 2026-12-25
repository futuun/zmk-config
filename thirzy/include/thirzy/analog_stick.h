/*
 * Gamepad sticks and triggers (src/analog_stick.c).
 *
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <stdint.h>

#include <zephyr/device.h>

/*
 * Hold an axis as far as the key at a keymap position on this half is down, in
 * the direction of sign, sent as code. Once per axis of the key.
 */
void thirzy_analog_stick_press(const struct device *dev, uint32_t position, uint16_t code,
                               int8_t sign);

/* All axes of the key */
void thirzy_analog_stick_release(const struct device *dev, uint32_t position);
