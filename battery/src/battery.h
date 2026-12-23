/*
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <stdbool.h>

#include <zephyr/bluetooth/services/bas.h>
#include <zephyr/device.h>
#include <zephyr/devicetree.h>
#include <zephyr/drivers/sensor.h>

#define BATTERY_NODE DT_CHOSEN(zmk_battery)
#define BATTERY_EMPTY_MV DT_PROP(BATTERY_NODE, empty_millivolts)
#define BATTERY_OFFSET_MV ((int)DT_PROP(BATTERY_NODE, offset_millivolts))

enum battery_status {
    BATTERY_MISSING, /* or its power switch is off. Only seen on USB */
    BATTERY_NOT_CHARGING,
    BATTERY_CHARGING,
    BATTERY_FULL,
};

/* As of the last reading */
enum battery_status battery_last_status(void);

/* The same, in the terms of Bluetooth's Battery Level Status */
enum bt_bas_bls_battery_charge_state battery_charge_state(void);

/* The rest is between battery.c and the driver in use */

bool battery_on_usb_power(void);

/* Keeps a reading, for the sensor channels below */
void battery_set(enum battery_status status, int millivolts);

int battery_get_channel(const struct device *dev, enum sensor_channel chan,
                        struct sensor_value *val);
