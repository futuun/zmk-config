/*
 * Low-battery cutoff: on battery power, once the voltage is below the empty one
 * a few times in a row, this half turns itself off:
 *   - nRF52: ZMK's soft off, which suspends every device, then System OFF.
 *     Reset, the power switch or USB power coming in wakes it.
 *   - with an nPM1300 power chip: its ship mode, which cuts the cell off from
 *     the whole board. USB power coming in wakes it, or the power switch once
 *     it has been off long enough for the capacitors to drain.
 * The next boot checks again. On USB the charger feeds the cell, so the cutoff
 * waits.
 *
 * ZMK samples the battery only while active, so this keeps its own timer,
 * on ZMK's low-priority work queue like ZMK's own battery sampling: the two
 * never read the sensor at once.
 *
 * SPDX-License-Identifier: MIT
 */

#include <zephyr/init.h>
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>

#include <zmk/workqueue.h>

#include "battery.h"

#if IS_ENABLED(CONFIG_BATTERY_NPM1300)
#include <zephyr/drivers/regulator.h>
#else
#include <zmk/pm.h>
#endif

LOG_MODULE_DECLARE(battery, CONFIG_BATTERY_LOG_LEVEL);

#define FIRST_CHECK K_SECONDS(5)
#define CHECK_PERIOD K_SECONDS(60)
/* Once low, check sooner, and act only on a few low readings in a row */
#define RECHECK_PERIOD K_SECONDS(5)
#define LOW_READINGS 3

static const struct device *const battery = DEVICE_DT_GET(BATTERY_NODE);

static int low_readings;

static void check_battery(struct k_work *work);
static K_WORK_DELAYABLE_DEFINE(check_work, check_battery);

static void check_in(k_timeout_t delay) {
    k_work_schedule_for_queue(zmk_workqueue_lowprio_work_q(), &check_work, delay);
}

/* Returns only on failure */
#if IS_ENABLED(CONFIG_BATTERY_NPM1300)
static int switch_off(void) {
    int err = regulator_parent_ship_mode(
        DEVICE_DT_GET(DT_COMPAT_GET_ANY_STATUS_OKAY(nordic_npm1300_regulator)));

    /* The power goes a moment later */
    k_sleep(K_MSEC(100));
    return err;
}
#else
static int switch_off(void) { return zmk_pm_soft_off(); }
#endif

static int battery_mv(void) {
    struct sensor_value value;
    int err = sensor_sample_fetch_chan(battery, SENSOR_CHAN_GAUGE_VOLTAGE);

    if (!err) {
        err = sensor_channel_get(battery, SENSOR_CHAN_GAUGE_VOLTAGE, &value);
    }
    return err ? err : value.val1 * 1000 + value.val2 / 1000;
}

static void power_off(int mv) {
    LOG_WRN("Battery at %d mV, below %d mV: powering off", mv, BATTERY_EMPTY_MV);

    int err = switch_off();
    LOG_ERR("Powering off failed (%d)", err);
}

static void check_battery(struct k_work *work) {
    if (battery_on_usb_power()) {
        low_readings = 0;
        check_in(CHECK_PERIOD);
        return;
    }

    int mv = battery_mv();
    if (mv < 0) {
        LOG_WRN("Reading the battery failed (%d)", mv);
        check_in(CHECK_PERIOD);
        return;
    }

    if (mv >= BATTERY_EMPTY_MV) {
        low_readings = 0;
        check_in(CHECK_PERIOD);
        return;
    }

    if (++low_readings >= LOW_READINGS) {
        power_off(mv);
    } else {
        LOG_WRN("Battery at %d mV, below %d mV (%d/%d)", mv, BATTERY_EMPTY_MV, low_readings,
                LOW_READINGS);
    }
    check_in(RECHECK_PERIOD);
}

static int battery_cutoff_init(void) {
    if (!device_is_ready(battery)) {
        LOG_ERR("Battery sensor not ready, no low-battery cutoff");
        return -ENODEV;
    }

    check_in(FIRST_CHECK);
    return 0;
}

SYS_INIT(battery_cutoff_init, APPLICATION, CONFIG_APPLICATION_INIT_PRIORITY);
