/*
 * Hall-effect key matrix (drivers/kscan_hall_matrix.c).
 *
 * SPDX-License-Identifier: MIT
 */

#pragma once

/**
 * Forget every key's learned bottom-out and measure the released keys' rest
 * readings again. Happens on the scan thread shortly after the call, so the
 * finger that triggered it has time to leave the key.
 */
void thirzy_hall_matrix_recalibrate(void);
