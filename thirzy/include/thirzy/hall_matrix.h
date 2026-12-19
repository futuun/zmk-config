/*
 * Hall-effect key matrix (drivers/kscan_hall_matrix.c).
 *
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <stdint.h>

/**
 * Forget every key's learned bottom-out and measure the released keys' rest
 * readings again. Happens on the scan thread shortly after the call, so the
 * finger that triggered it has time to leave the key.
 */
void thirzy_hall_matrix_recalibrate(void);

/**
 * Depth of the key at a keymap position on this half, in um from the top of
 * travel. 0 while the key is above its release depth, -1 if the position
 * isn't on this half.
 */
int thirzy_hall_matrix_position_depth_um(uint32_t position);
