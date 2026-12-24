/*
 * The speed keys, &aspd (src/behavior_analog_speed.c).
 *
 * SPDX-License-Identifier: MIT
 */

#pragma once

/* What the mouse, scrolling and key repeat go at, in percent of their speed */
#if IS_ENABLED(CONFIG_THIRZY_BEHAVIOR_ANALOG_SPEED)
int thirzy_analog_speed_percent(void);
#else
static inline int thirzy_analog_speed_percent(void) { return 100; }
#endif
