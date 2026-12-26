/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "repeat_keys.h"

/* Repeat settings of the key at a keymap position, on the layers active now */
void thirzy_key_lists_repeat(uint32_t position, struct repeat_settings *settings);

/* Whether one of these layers has keys for the 3D mouse */
bool thirzy_key_lists_view(uint32_t layers);

/* Whether one of these layers has gamepad keys */
bool thirzy_key_lists_gamepad(uint32_t layers);

/* Units per second at full depth for a mouse key on this half, from the same list */
int thirzy_key_lists_mouse_speed(uint32_t position);
