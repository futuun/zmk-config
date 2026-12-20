/*
 * Low-battery cutoff: once the cell reads below CONFIG_THIRZY_BATTERY_CUTOFF_MV
 * on battery power, a few times in a row, this half turns itself off:
 *   1. every key column off
 *   2. the LED driver to software shutdown, the status light off
 *   3. nRF System OFF
 * The cell's protection IC (3.0 V) is only the backstop.
 *
 * Nothing wakes System OFF but reset, the power switch, or USB power
 * coming in (the nRF52840 wakes on VBUS); the next boot checks again. On USB
 * the charger feeds the cell, so the cutoff waits.
 *
 * What hangs off the cell directly stays powered: the touch ID board on J8,
 * and the LED driver (~3 uA in shutdown).
 *
 * ZMK samples the battery only while active, so this keeps its own timer,
 * on ZMK's low-priority work queue like ZMK's own battery sampling: the two
 * never read the sensor at once.
 *
 * SPDX-License-Identifier: MIT
 */

#include <zephyr/device.h>
#include <zephyr/devicetree.h>
#include <zephyr/drivers/sensor.h>
#include <zephyr/init.h>
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>
#include <zephyr/pm/device.h>
#include <hal/nrf_power.h>

#include <zmk/pm.h>
#include <zmk/workqueue.h>

#include <thirzy/indicator.h>
#include <thirzy/led_matrix.h>

LOG_MODULE_REGISTER(thirzy_power, CONFIG_THIRZY_LOG_LEVEL);

#if !DT_HAS_CHOSEN(zmk_battery)
#error "The battery cutoff needs a zmk,battery chosen node"
#endif

#define CUTOFF_MV CONFIG_THIRZY_BATTERY_CUTOFF_MV

#define FIRST_CHECK K_SECONDS(5)
#define CHECK_PERIOD K_SECONDS(60)
/* Once low, check sooner, and act only on a few low readings in a row */
#define RECHECK_PERIOD K_SECONDS(5)
#define LOW_READINGS 3

static const struct device *const battery = DEVICE_DT_GET(DT_CHOSEN(zmk_battery));

static int low_readings;

static void check_battery(struct k_work *work);
static K_WORK_DELAYABLE_DEFINE(check_work, check_battery);

static void check_in(k_timeout_t delay) {
    k_work_schedule_for_queue(zmk_workqueue_lowprio_work_q(), &check_work, delay);
}

/* VBUSDETECT works without the USB stack, which is off on a peripheral */
static bool on_usb_power(void) { return nrf_power_usbregstatus_vbusdet_get(NRF_POWER); }

static int battery_mv(void) {
    struct sensor_value value;
    int err = sensor_sample_fetch_chan(battery, SENSOR_CHAN_GAUGE_VOLTAGE);

    if (!err) {
        err = sensor_channel_get(battery, SENSOR_CHAN_GAUGE_VOLTAGE, &value);
    }
    return err ? err : value.val1 * 1000 + value.val2 / 1000;
}

static void power_off(int mv) {
    LOG_WRN("Battery at %d mV, below %d mV: powering off", mv, CUTOFF_MV);

#if DT_HAS_CHOSEN(zmk_kscan)
    pm_device_action_run(DEVICE_DT_GET(DT_CHOSEN(zmk_kscan)), PM_DEVICE_ACTION_SUSPEND);
#endif
#if IS_ENABLED(CONFIG_THIRZY_LED_MATRIX)
    thirzy_led_matrix_off();
#endif
#if IS_ENABLED(CONFIG_THIRZY_INDICATOR)
    thirzy_indicator_off();
#endif

    /* Suspends the remaining devices, then System OFF; returns only on failure */
    int err = zmk_pm_soft_off();
    LOG_ERR("Powering off failed (%d)", err);
}

static void check_battery(struct k_work *work) {
    if (on_usb_power()) {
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

    if (mv >= CUTOFF_MV) {
        low_readings = 0;
        check_in(CHECK_PERIOD);
        return;
    }

    if (++low_readings >= LOW_READINGS) {
        power_off(mv);
    } else {
        LOG_WRN("Battery at %d mV, below %d mV (%d/%d)", mv, CUTOFF_MV, low_readings,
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
