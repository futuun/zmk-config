/*
 * Voltage behind a divider, like Zephyr's voltage-divider sensor, but read by
 * the key scan, which owns the SAADC.
 *
 * SPDX-License-Identifier: MIT
 */

#define DT_DRV_COMPAT thirzy_scan_voltage

#include <zephyr/device.h>
#include <zephyr/devicetree.h>
#include <zephyr/drivers/sensor.h>

#include <thirzy/hall_matrix.h>

static struct sensor_value voltage;

static int scan_voltage_fetch(const struct device *dev, enum sensor_channel chan) {
    int pin_mv = thirzy_hall_matrix_read_input_mv(DT_INST_PROP(0, input));

    if (pin_mv < 0) {
        return pin_mv;
    }
    return sensor_value_from_milli(&voltage, (int64_t)pin_mv * DT_INST_PROP(0, full_ohms) /
                                                 DT_INST_PROP(0, output_ohms));
}

static int scan_voltage_get(const struct device *dev, enum sensor_channel chan,
                            struct sensor_value *val) {
    if (chan != SENSOR_CHAN_VOLTAGE) {
        return -ENOTSUP;
    }
    *val = voltage;
    return 0;
}

static const struct sensor_driver_api scan_voltage_api = {
    .sample_fetch = scan_voltage_fetch,
    .channel_get = scan_voltage_get,
};

DEVICE_DT_INST_DEFINE(0, NULL, NULL, NULL, NULL, POST_KERNEL, CONFIG_SENSOR_INIT_PRIORITY,
                      &scan_voltage_api);
