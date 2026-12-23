/*
 * Reports the battery of each half, which macOS shows as left and right, like
 * AirPods. Zephyr's battery service has only one battery, so this replaces it
 * on the central half.
 *
 * SPDX-License-Identifier: MIT
 */

#include <stdlib.h>

#include <zephyr/bluetooth/conn.h>
#include <zephyr/bluetooth/gatt.h>
#include <zephyr/bluetooth/uuid.h>
#include <zephyr/kernel.h>
#include <zephyr/sys/byteorder.h>

#include <zmk/event_manager.h>
#include <zmk/events/battery_state_changed.h>
#include <zmk/workqueue.h>

#include "battery.h"

/* Power state in the Battery Level Status characteristic */
#define PRESENT BIT(0)
#define CHARGE_STATE GENMASK(6, 5)

/* Bluetooth SIG numbers for the descriptions "left" and "right" */
#define LEFT 0x010D
#define RIGHT 0x010E

#if IS_ENABLED(CONFIG_BATTERY_CENTRAL_ON_RIGHT)
#define OWN_SIDE RIGHT
#define OTHER_SIDE LEFT
#else
#define OWN_SIDE LEFT
#define OTHER_SIDE RIGHT
#endif

/* ZMK sets up the other half right after it connects. That can take every
 * request there is room for, and if one doesn't fit, the half stays dead */
#define ASK_DELAY K_SECONDS(5)

struct battery {
    uint8_t level; /* 0 stands for no battery: the half is off, or its battery is */
    enum bt_bas_bls_battery_charge_state charge_state;
    uint8_t status[3]; /* For the computer: flags, always 0, then the power state */
};

static struct battery own, other;

static ssize_t read_level(struct bt_conn *conn, const struct bt_gatt_attr *attr, void *buf,
                          uint16_t len, uint16_t offset) {
    const struct battery *battery = attr->user_data;

    return bt_gatt_attr_read(conn, attr, buf, len, offset, &battery->level,
                             sizeof(battery->level));
}

static ssize_t read_status(struct bt_conn *conn, const struct bt_gatt_attr *attr, void *buf,
                           uint16_t len, uint16_t offset) {
    const struct battery *battery = attr->user_data;

    return bt_gatt_attr_read(conn, attr, buf, len, offset, battery->status,
                             sizeof(battery->status));
}

#define BATTERY_SERVICE(name, battery, side)                                                       \
    static const struct bt_gatt_cpf name##_format = {                                              \
        .format = 0x04,     /* uint8 */                                                            \
        .unit = 0x27AD,     /* percent */                                                          \
        .name_space = 0x01, /* Bluetooth SIG */                                                    \
        .description = side,                                                                       \
    };                                                                                             \
    BT_GATT_SERVICE_DEFINE(                                                                        \
        name, BT_GATT_PRIMARY_SERVICE(BT_UUID_BAS),                                                \
        BT_GATT_CHARACTERISTIC(BT_UUID_BAS_BATTERY_LEVEL, BT_GATT_CHRC_READ | BT_GATT_CHRC_NOTIFY, \
                               BT_GATT_PERM_READ, read_level, NULL, battery),                      \
        BT_GATT_CCC(NULL, BT_GATT_PERM_READ | BT_GATT_PERM_WRITE), BT_GATT_CPF(&name##_format),    \
        BT_GATT_CHARACTERISTIC(BT_UUID_BAS_BATTERY_LEVEL_STATUS,                                   \
                               BT_GATT_CHRC_READ | BT_GATT_CHRC_NOTIFY, BT_GATT_PERM_READ,         \
                               read_status, NULL, battery),                                        \
        BT_GATT_CCC(NULL, BT_GATT_PERM_READ | BT_GATT_PERM_WRITE))

BATTERY_SERVICE(own_battery, &own, OWN_SIDE);
BATTERY_SERVICE(other_battery, &other, OTHER_SIDE);

static void report(const struct bt_gatt_service_static *service, struct battery *battery,
                   enum bt_bas_bls_battery_charge_state charge_state) {
    sys_put_le16(battery->level > 0 ? PRESENT | FIELD_PREP(CHARGE_STATE, charge_state) : 0,
                 &battery->status[1]);

    bt_gatt_notify_uuid(NULL, BT_UUID_BAS_BATTERY_LEVEL_STATUS, service->attrs, battery->status,
                        sizeof(battery->status));
    bt_gatt_notify_uuid(NULL, BT_UUID_BAS_BATTERY_LEVEL, service->attrs, &battery->level,
                        sizeof(battery->level));
}

static bool macos_sees_charging(const struct battery *battery) {
    return battery->charge_state == BT_BAS_BLS_CHARGE_STATE_CHARGING ||
           battery->charge_state == BT_BAS_BLS_CHARGE_STATE_DISCHARGING_INACTIVE;
}

/* It hides gaps below 10 points, but takes 53% as 52% and 59% as 58% */
static bool macos_hides_both(void) {
    return own.level > 0 && other.level > 0 && abs(own.level - other.level) <= 10 &&
           macos_sees_charging(&own) == macos_sees_charging(&other);
}

static void report_both(struct k_work *work) {
    enum bt_bas_bls_battery_charge_state own_state = own.charge_state;
    enum bt_bas_bls_battery_charge_state other_state = other.charge_state;

    if (IS_ENABLED(CONFIG_BATTERY_SIDES_MACOS_WORKAROUND) && macos_hides_both()) {
        bool own_is_fuller = own.level > other.level;

        own_state = own_is_fuller ? BT_BAS_BLS_CHARGE_STATE_CHARGING
                                  : BT_BAS_BLS_CHARGE_STATE_DISCHARGING_ACTIVE;
        other_state = own_is_fuller ? BT_BAS_BLS_CHARGE_STATE_DISCHARGING_ACTIVE
                                    : BT_BAS_BLS_CHARGE_STATE_CHARGING;
    }
    report(&own_battery, &own, own_state);
    report(&other_battery, &other, other_state);
}

static K_WORK_DEFINE(report_work, report_both);

static uint8_t on_other_status(struct bt_conn *conn, uint8_t err,
                               struct bt_gatt_read_params *params, const void *status,
                               uint16_t length) {
    if (!err && status && length >= sizeof(other.status)) {
        other.charge_state = FIELD_GET(CHARGE_STATE, sys_get_le16((const uint8_t *)status + 1));
        k_work_submit_to_queue(zmk_workqueue_lowprio_work_q(), &report_work);
    }
    return BT_GATT_ITER_STOP;
}

static void read_other_status(struct bt_conn *conn, void *data) {
    static const struct bt_uuid_16 uuid = BT_UUID_INIT_16(BT_UUID_BAS_BATTERY_LEVEL_STATUS_VAL);
    static struct bt_gatt_read_params params;
    struct bt_conn_info info;

    /* This half is only the central towards the other half, not towards a computer */
    if (bt_conn_get_info(conn, &info) || info.role != BT_CONN_ROLE_CENTRAL) {
        return;
    }

    params = (struct bt_gatt_read_params){
        .func = on_other_status,
        .by_uuid = {.uuid = &uuid.uuid,
                    .start_handle = BT_ATT_FIRST_ATTRIBUTE_HANDLE,
                    .end_handle = BT_ATT_LAST_ATTRIBUTE_HANDLE},
    };
    bt_gatt_read(conn, &params);
}

/* ZMK only passes on the other half's level, not whether it's charging */
static void ask_other_half(struct k_work *work) {
    if (other.level > 0) {
        bt_conn_foreach(BT_CONN_TYPE_LE, read_other_status, NULL);
    }
}

static K_WORK_DELAYABLE_DEFINE(ask_work, ask_other_half);

static int on_battery_changed(const zmk_event_t *eh) {
    const struct zmk_battery_state_changed *own_event = as_zmk_battery_state_changed(eh);
    const struct zmk_peripheral_battery_state_changed *other_event =
        as_zmk_peripheral_battery_state_changed(eh);

    if (own_event) {
        own.level = own_event->state_of_charge;
        own.charge_state = battery_charge_state();
    } else if (other_event) {
        other.level = other_event->state_of_charge;
        k_work_reschedule_for_queue(zmk_workqueue_lowprio_work_q(), &ask_work, ASK_DELAY);
    }
    k_work_submit_to_queue(zmk_workqueue_lowprio_work_q(), &report_work);
    return ZMK_EV_EVENT_BUBBLE;
}

ZMK_LISTENER(battery_sides, on_battery_changed);
ZMK_SUBSCRIPTION(battery_sides, zmk_battery_state_changed);
ZMK_SUBSCRIPTION(battery_sides, zmk_peripheral_battery_state_changed);
