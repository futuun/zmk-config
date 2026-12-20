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
 * Depth of the key at a keymap position on this half, in tenths of a percent
 * of its travel (0-1000). 0 while the key is above its release point, -1 if
 * the position isn't on this half.
 */
int thirzy_hall_matrix_position_depth(uint32_t position);

/**
 * Actuation for the key at a keymap position on this half, in percent of
 * its travel, or -1 for the default (actuation-percent). Takes effect once
 * the key is up. Positions on the other half are ignored.
 */
void thirzy_hall_matrix_set_actuation(uint32_t position, int percent);
