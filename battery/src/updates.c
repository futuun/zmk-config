/*
 * On USB, checks the battery every few seconds, so a cell put in, taken out or
 * switched off soon shows up on the computer. ZMK itself only looks once a
 * minute, while you type.
 *
 * SPDX-License-Identifier: MIT
 */

#include <zephyr/bluetooth/services/bas.h>
#include <zephyr/init.h>
#include <zephyr/kernel.h>

#include <zmk/event_manager.h>
#include <zmk/events/battery_state_changed.h>
#include <zmk/workqueue.h>

#include "battery.h"

#define CHECK_PERIOD K_SECONDS(5)

static const struct device *const battery = DEVICE_DT_GET(BATTERY_NODE);

static void report(void) {
    struct sensor_value level;

    sensor_channel_get(battery, SENSOR_CHAN_GAUGE_STATE_OF_CHARGE, &level);
    raise_zmk_battery_state_changed(
        (struct zmk_battery_state_changed){.state_of_charge = level.val1});
#if IS_ENABLED(CONFIG_BT_BAS)
    /* The central half gets both from here. A new level makes it ask for the charge state */
    bt_bas_bls_set_battery_charge_state(battery_charge_state());
    bt_bas_set_battery_level(level.val1);
#endif
}

static void check_battery(struct k_work *work) {
    static bool was_on_usb;
    static int last_status = -1;
    bool on_usb = battery_on_usb_power();

    /* Once more after unplugging: it no longer charges */
    if ((on_usb || was_on_usb) && !sensor_sample_fetch(battery) &&
        battery_last_status() != last_status) {
        last_status = battery_last_status();
        report();
    }
    was_on_usb = on_usb;
    k_work_schedule_for_queue(zmk_workqueue_lowprio_work_q(), k_work_delayable_from_work(work),
                              CHECK_PERIOD);
}

static K_WORK_DELAYABLE_DEFINE(check_work, check_battery);

#if IS_ENABLED(CONFIG_BT_BAS)
/* Zephyr's service starts out at 100%. 0 hides the battery until ZMK's first reading */
static int hide_until_read(void) {
    bt_bas_set_battery_level(0);
    return 0;
}

SYS_INIT(hide_until_read, POST_KERNEL, CONFIG_KERNEL_INIT_PRIORITY_DEFAULT);
#endif

static int battery_updates_init(void) {
    k_work_schedule_for_queue(zmk_workqueue_lowprio_work_q(), &check_work, CHECK_PERIOD);
    return 0;
}

SYS_INIT(battery_updates_init, APPLICATION, CONFIG_APPLICATION_INIT_PRIORITY);
