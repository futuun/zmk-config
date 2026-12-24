/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <stdint.h>

#include "repeat_keys.h"

/* Repeat settings of the key at a keymap position, on the layers active now */
void thirzy_key_lists_repeat(uint32_t position, struct repeat_settings *settings);

/* Units per second at full depth for a mouse key on this half, from the same list */
int thirzy_key_lists_mouse_speed(uint32_t position);
