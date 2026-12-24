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
 * of its travel (0-1000), less the other key's in a decelerating SOCD pair.
 * 0 while the key is above its release point, THIRZY_DEPTH_CANCELLED if the
 * other key cancels it out, -1 if the position isn't on this half.
 */
#define THIRZY_DEPTH_CANCELLED 1
int thirzy_hall_matrix_position_depth(uint32_t position);

/*
 * One reading of an analog input outside the matrix (NRF_SAADC_AINx), in mV
 * at the pin, 0-1800. Waits for the scan thread, which owns the SAADC.
 */
int thirzy_hall_matrix_read_input_mv(uint8_t input);

/**
 * Actuation for the key at a keymap position on this half, in percent of its
 * travel, or -1 for the default (default-actuation-percent). Takes effect once
 * the key is up. Positions on the other half are ignored.
 */
void thirzy_hall_matrix_set_actuation(uint32_t position, int percent);

/** The same for rapid trigger (0: off, -1: default-rapid-trigger-percent). */
void thirzy_hall_matrix_set_rapid_trigger(uint32_t position, int percent);

/** The same for rapid trigger on a held key (1: yes, 0: no, -1: default-rapid-trigger-always). */
void thirzy_hall_matrix_set_rapid_trigger_always(uint32_t position, int always);

/** The same for the number of the key's SOCD pair (0 or -1: none). */
void thirzy_hall_matrix_set_socd_pair(uint32_t position, int pair);
