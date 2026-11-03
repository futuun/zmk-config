/*
 * Battery report a half sends to the dongle over its input split (see
 * kyria_rev3_d.dtsi). ZMK itself only forwards the battery level, so the
 * dongle couldn't tell that a half is charging.
 *
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <zephyr/dt-bindings/input/input-event-codes.h>
#include <zephyr/sys/util.h>

// Vendor event: never mapped to HID, the dongle's screen reads it directly
#define HALF_POWER_EV_TYPE INPUT_EV_VENDOR_START
#define HALF_POWER_EV_CODE 0

// Value: battery level (0-100) in the low byte, this bit while on USB power
#define HALF_POWER_USB BIT(8)
#define HALF_POWER_LEVEL(value) ((value) & 0xff)

// Resent this often even when nothing changed, so a dongle that missed it
// catches up; the screen calls a half gone after a few missed reports
#define HALF_POWER_RESEND_MS (60 * 1000)
