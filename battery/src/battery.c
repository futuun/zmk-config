/*
 * Battery level from its voltage: how much is left of what the cell gives
 * between "full" and "empty", by its discharge curve.
 *
 * SPDX-License-Identifier: MIT
 */

#include <zephyr/drivers/sensor/battery.h>
#include <zephyr/logging/log.h>
#include <zephyr/sys/util.h>

#include <battery_common.h>

#include "battery.h"

LOG_MODULE_REGISTER(battery, CONFIG_BATTERY_LOG_LEVEL);

#if !DT_NODE_HAS_PROP(BATTERY_NODE, empty_millivolts)
#error "zmk,battery in /chosen isn't one of this module's battery nodes"
#endif

static enum battery_status last_status;
static struct battery_value value;

enum battery_status battery_last_status(void) { return last_status; }

enum bt_bas_bls_battery_charge_state battery_charge_state(void) {
    switch (last_status) {
    case BATTERY_CHARGING:
        return BT_BAS_BLS_CHARGE_STATE_CHARGING;
    case BATTERY_FULL:
        /* macOS shows this as charging too */
        return BT_BAS_BLS_CHARGE_STATE_DISCHARGING_INACTIVE;
    default:
        return BT_BAS_BLS_CHARGE_STATE_DISCHARGING_ACTIVE;
    }
}

/* charge_at(): in 1/1000 of a percent of the whole cell */
#if DT_NODE_HAS_PROP(BATTERY_NODE, ocv_capacity_table_0)
static const int32_t curve[] = BATTERY_OCV_TABLE_DT_GET(BATTERY_NODE, ocv_capacity_table_0);
BUILD_ASSERT(ARRAY_SIZE(curve) == BATTERY_OCV_TABLE_LEN, "The curve needs 11 voltages");

static int charge_at(int millivolts) { return battery_soc_lookup(curve, millivolts * 1000); }
#else
static int charge_at(int millivolts) { return lithium_ion_mv_to_pct(millivolts) * 1000; }
#endif

static int level_at(int millivolts) {
    int empty = charge_at(BATTERY_EMPTY_MV);
    int full = charge_at(DT_PROP(BATTERY_NODE, full_millivolts));

    return 100 * (charge_at(millivolts) - empty) / (full - empty);
}

void battery_set(enum battery_status status, int millivolts) {
    static const char *const names[] = {"missing", "not charging", "charging", "full"};
    static int logged_status = -1, logged_level = -1;

    last_status = status;
    value.millivolts = millivolts;
    /* macOS hides a battery at 0%, so an empty one still has 1% */
    value.state_of_charge =
        status == BATTERY_MISSING ? 0 : CLAMP(level_at(millivolts), 1, 100);

    if (status != logged_status || value.state_of_charge != logged_level) {
        LOG_INF("Battery %s, %d%%, %d mV", names[status], value.state_of_charge, millivolts);
        logged_status = status;
        logged_level = value.state_of_charge;
    }
}

int battery_get_channel(const struct device *dev, enum sensor_channel chan,
                        struct sensor_value *val) {
    return battery_channel_get(&value, chan, val);
}
