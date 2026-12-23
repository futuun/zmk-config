/*
 * Battery measured by an nPM1300 power chip, on top of Zephyr's driver for the
 * chip's charger.
 *
 * SPDX-License-Identifier: MIT
 */

#define DT_DRV_COMPAT zmk_battery_npm1300

#include <zephyr/drivers/sensor/npm13xx_charger.h>
#include <zephyr/kernel.h>

#include "battery.h"

/* Bits in the chip's VBUS and charger status registers */
#define VBUS_PRESENT BIT(0)
#define CHARGE_COMPLETED BIT(1)
#define CHARGE_PHASES (BIT(2) | BIT(3) | BIT(4))

/* A cell takes 13 mA or more in every phase */
#define MIN_CHARGE_MA 5

static const struct device *const charger = DEVICE_DT_GET(DT_INST_PHANDLE(0, charger));

bool battery_on_usb_power(void) {
    struct sensor_value present;
    int err = sensor_attr_get(charger, (enum sensor_channel)SENSOR_CHAN_NPM13XX_CHARGER_VBUS_STATUS,
                              (enum sensor_attribute)SENSOR_ATTR_NPM13XX_CHARGER_VBUS_PRESENT,
                              &present);

    return !err && present.val1;
}

static int battery_npm1300_fetch(const struct device *dev, enum sensor_channel chan) {
    struct sensor_value voltage, current, vbus, reg;
    bool on_usb;
    int ma, seen = 0;

    /*
     * The chip can't tell whether there is a cell. Without one, its charger
     * starts over every 120 ms: ~100 ms in a charge phase, at 0 mA, then
     * briefly completed. Two samples 40 ms apart always catch a charge phase.
     */
    for (int i = 0; i < 2; i++) {
        if (i > 0) {
            k_sleep(K_MSEC(40));
        }

        int err = sensor_sample_fetch(charger);
        if (err) {
            return err;
        }
        sensor_channel_get(charger, SENSOR_CHAN_GAUGE_VOLTAGE, &voltage);
        sensor_channel_get(charger, SENSOR_CHAN_GAUGE_AVG_CURRENT, &current);
        sensor_channel_get(charger, (enum sensor_channel)SENSOR_CHAN_NPM13XX_CHARGER_VBUS_STATUS,
                           &vbus);
        sensor_channel_get(charger, (enum sensor_channel)SENSOR_CHAN_NPM13XX_CHARGER_STATUS, &reg);

        /* Into the cell, negative while it feeds the board */
        ma = sensor_value_to_milli(&current);
        on_usb = vbus.val1 & VBUS_PRESENT;
        seen |= reg.val1;
        if (!on_usb || ma >= MIN_CHARGE_MA) {
            break;
        }
    }

    enum battery_status status;
    if (on_usb && ma >= MIN_CHARGE_MA) {
        status = BATTERY_CHARGING;
    } else if (on_usb && (seen & CHARGE_PHASES)) {
        status = BATTERY_MISSING;
    } else if (on_usb && (seen & CHARGE_COMPLETED)) {
        status = BATTERY_FULL;
    } else {
        /* On USB, an error stopped the charger, such as its 7 h limit */
        status = BATTERY_NOT_CHARGING;
    }

    battery_set(status, sensor_value_to_milli(&voltage) + BATTERY_OFFSET_MV -
                            ma * DT_INST_PROP(0, cell_to_chip_milliohms) / 1000);
    return 0;
}

static int battery_npm1300_init(const struct device *dev) {
    return device_is_ready(charger) ? 0 : -ENODEV;
}

static const struct sensor_driver_api battery_npm1300_api = {
    .sample_fetch = battery_npm1300_fetch,
    .channel_get = battery_get_channel,
};

DEVICE_DT_INST_DEFINE(0, battery_npm1300_init, NULL, NULL, NULL, POST_KERNEL,
                      CONFIG_SENSOR_INIT_PRIORITY, &battery_npm1300_api);
