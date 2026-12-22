/*
 * Battery voltage for ZMK's battery reporting and the low-battery cutoff
 * (zmk,battery): the key scan reads the divider's output, since it owns the
 * SAADC, and ZMK's helpers turn it into a level.
 *
 * SPDX-License-Identifier: MIT
 */

#define DT_DRV_COMPAT thirzy_scan_battery

#include <zephyr/device.h>
#include <zephyr/devicetree.h>
#include <zephyr/drivers/sensor.h>
#include <zephyr/logging/log.h>

#include <battery_common.h>
#include <thirzy/hall_matrix.h>

LOG_MODULE_REGISTER(thirzy_battery, CONFIG_THIRZY_LOG_LEVEL);

struct scan_battery_config {
    uint8_t input;
    uint32_t output_ohms;
    uint32_t full_ohms;
};

static struct battery_value value;

static int scan_battery_sample_fetch(const struct device *dev, enum sensor_channel chan) {
    const struct scan_battery_config *config = dev->config;

    if (chan != SENSOR_CHAN_GAUGE_VOLTAGE && chan != SENSOR_CHAN_GAUGE_STATE_OF_CHARGE &&
        chan != SENSOR_CHAN_ALL) {
        return -ENOTSUP;
    }

    int pin_mv = thirzy_hall_matrix_read_input_mv(config->input);
    if (pin_mv < 0) {
        return pin_mv;
    }

    value.millivolts = (uint64_t)pin_mv * config->full_ohms / config->output_ohms;
    value.state_of_charge = lithium_ion_mv_to_pct(value.millivolts);
    LOG_INF("Battery %d mV, %d%%", value.millivolts, value.state_of_charge);
    return 0;
}

static int scan_battery_channel_get(const struct device *dev, enum sensor_channel chan,
                                    struct sensor_value *val) {
    return battery_channel_get(&value, chan, val);
}

static const struct sensor_driver_api scan_battery_api = {
    .sample_fetch = scan_battery_sample_fetch,
    .channel_get = scan_battery_channel_get,
};

static const struct scan_battery_config config = {
    .input = DT_INST_PROP(0, input),
    .output_ohms = DT_INST_PROP(0, output_ohms),
    .full_ohms = DT_INST_PROP(0, full_ohms),
};

DEVICE_DT_INST_DEFINE(0, NULL, NULL, NULL, &config, POST_KERNEL, CONFIG_SENSOR_INIT_PRIORITY,
                      &scan_battery_api);
