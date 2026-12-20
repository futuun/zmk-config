/*
 * Status light (src/indicator.c): the XIAO's RGB LED for now.
 *
 * SPDX-License-Identifier: MIT
 */

#pragma once

enum thirzy_signal {
    THIRZY_SIGNAL_OFF,
    THIRZY_SIGNAL_SWITCH_OUT, /* one yellow blink */
    THIRZY_SIGNAL_COUNTING,   /* blue blinking, until the next signal */
    THIRZY_SIGNAL_READY,      /* blue, until the next signal */
    THIRZY_SIGNAL_DONE,       /* two green blinks */
    THIRZY_SIGNAL_FAILED,     /* two red blinks */
};

void thirzy_indicate(enum thirzy_signal signal);

/* Off at once, for System OFF: the pins keep their state there */
void thirzy_indicator_off(void);
