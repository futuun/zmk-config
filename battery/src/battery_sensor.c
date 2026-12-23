/*
 * Battery whose voltage another sensor measures, with a charger that only has
 * a status pin.
 *
 * SPDX-License-Identifier: MIT
 */

#define DT_DRV_COMPAT zmk_battery_sensor

#include <limits.h>

#include <hal/nrf_power.h>
#include <zephyr/drivers/gpio.h>
#include <zephyr/kernel.h>

#include "battery.h"

/*
 * On USB with no cell, or with the power switch off, the charger keeps testing
 * for one: the XIAO's (BQ25100) steps between 3.8 and 4.2 V every 25 ms. A few
 * readings 10 ms apart see both.
 */
#define READINGS 6
#define NO_CELL_STEP_MV 200

static const struct device *const voltage_sensor = DEVICE_DT_GET(DT_INST_PHANDLE(0, voltage_sensor));
static const struct gpio_dt_spec charging = GPIO_DT_SPEC_INST_GET_OR(0, charging_gpios, {0});

/* VBUSDETECT works without the USB stack, which is off on a peripheral */
bool battery_on_usb_power(void) { return nrf_power_usbregstatus_vbusdet_get(NRF_POWER); }

static int read_mv(int *millivolts) {
    struct sensor_value voltage;
    int err = sensor_sample_fetch(voltage_sensor);

    if (!err) {
        err = sensor_channel_get(voltage_sensor, SENSOR_CHAN_VOLTAGE, &voltage);
    }
    if (!err) {
        *millivolts = sensor_value_to_milli(&voltage) + BATTERY_OFFSET_MV;
    }
    return err;
}

static int battery_sensor_fetch(const struct device *dev, enum sensor_channel chan) {
    int sum = 0, low = INT_MAX, high = 0;

    for (int i = 0; i < READINGS; i++) {
        int mv;
        int err = read_mv(&mv);
        if (err) {
            return err;
        }

        sum += mv;
        low = MIN(low, mv);
        high = MAX(high, mv);
        k_sleep(K_MSEC(10));
    }

    int mv = sum / READINGS;
    if (high - low > NO_CELL_STEP_MV) {
        battery_set(BATTERY_MISSING, mv);
    } else if (charging.port && gpio_pin_get_dt(&charging) > 0) {
        battery_set(BATTERY_CHARGING, mv - DT_INST_PROP(0, charging_rise_millivolts));
    } else {
        battery_set(BATTERY_NOT_CHARGING, mv);
    }
    return 0;
}

static int battery_sensor_init(const struct device *dev) {
    if (!device_is_ready(voltage_sensor)) {
        return -ENODEV;
    }
    return charging.port ? gpio_pin_configure_dt(&charging, GPIO_INPUT) : 0;
}

static const struct sensor_driver_api battery_sensor_api = {
    .sample_fetch = battery_sensor_fetch,
    .channel_get = battery_get_channel,
};

DEVICE_DT_INST_DEFINE(0, battery_sensor_init, NULL, NULL, NULL, POST_KERNEL,
                      CONFIG_SENSOR_INIT_PRIORITY, &battery_sensor_api);
