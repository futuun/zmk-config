/*
 * Halves: report battery level and USB power to the dongle's screen.
 *
 * Each report is an input event, so it also counts as activity on this
 * half once a minute. Nothing on the halves acts on idle (no sleep, no
 * lighting), so that's harmless.
 *
 * SPDX-License-Identifier: MIT
 */

#include <zephyr/kernel.h>
#include <zephyr/device.h>
#include <zephyr/init.h>
#include <zephyr/input/input.h>
#include <hal/nrf_power.h>

#include <zmk/battery.h>
#include <zmk/event_manager.h>
#include <zmk/events/split_peripheral_status_changed.h>

#include "half_power.h"

// Reports go out through this half's input split, raised as events of the
// device it forwards (the battery sensor on the left, the trackpoint on the
// right)
#if DT_NODE_HAS_STATUS(DT_NODELABEL(left_split), okay)
#define HALF_SPLIT DT_NODELABEL(left_split)
#else
#define HALF_SPLIT DT_NODELABEL(right_split)
#endif

static const struct device *const source = DEVICE_DT_GET(DT_PHANDLE(HALF_SPLIT, device));

#define POLL_PERIOD K_SECONDS(1)
// After connecting, give the dongle time to subscribe before reporting
#define CONNECT_DELAY_MS 3000

static int32_t last_value = -1;
static int64_t next_resend;

static void report_power(struct k_work *work);
static K_WORK_DELAYABLE_DEFINE(poll_work, report_power);

static void report_power(struct k_work *work) {
    // VBUSDETECT works without the USB stack, which is idle on a peripheral
    int32_t value = zmk_battery_state_of_charge() |
                    (nrf_power_usbregstatus_vbusdet_get(NRF_POWER) ? HALF_POWER_USB : 0);
    int64_t now = k_uptime_get();

    if (value != last_value || now >= next_resend) {
        // No sync: on the trackpoint's split a sync would make the dongle's
        // listener send an (empty) mouse report
        input_report(source, HALF_POWER_EV_TYPE, HALF_POWER_EV_CODE, value, false, K_NO_WAIT);
        last_value = value;
        next_resend = now + HALF_POWER_RESEND_MS;
    }

    k_work_schedule(&poll_work, POLL_PERIOD);
}

static int connection_listener(const zmk_event_t *eh) {
    const struct zmk_split_peripheral_status_changed *ev =
        as_zmk_split_peripheral_status_changed(eh);

    if (ev->connected) {
        next_resend = k_uptime_get() + CONNECT_DELAY_MS;
    }
    return ZMK_EV_EVENT_BUBBLE;
}

ZMK_LISTENER(half_power, connection_listener);
ZMK_SUBSCRIPTION(half_power, zmk_split_peripheral_status_changed);

static int half_power_init(void) {
    k_work_schedule(&poll_work, POLL_PERIOD);
    return 0;
}

SYS_INIT(half_power_init, APPLICATION, CONFIG_APPLICATION_INIT_PRIORITY);
