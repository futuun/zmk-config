/*
 * A Bluetooth HID service of its own, next to the keyboard's: computers see it
 * as another device. Can be added and removed while connected.
 *
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include <zephyr/bluetooth/gatt.h>
#include <zephyr/bluetooth/uuid.h>
#include <zephyr/kernel.h>
#include <zephyr/sys/util.h>

/* Each device only has one report */
#define HID_DEVICE_REPORT_ID 1
#define HID_DEVICE_MAX_REPORT 16

/*
 * Where each device starts in the list of Bluetooth attributes, after all of
 * ZMK's. In the same place, macOS took the joystick for the gamepad it remembered:
 * it only looks again if the list's structure changes, not a device's report map.
 */
#define HID_DEVICE_JOYSTICK_HANDLE 0x100
#define HID_DEVICE_GAMEPAD_HANDLE 0x200

struct hid_device {
    uint16_t first_handle;
    const uint8_t *report_map;
    uint16_t report_map_size;
    uint8_t report_size;
    /* How things are now */
    void (*get_report)(void *report);
    /* The report went out, or there's no one to take it. Can be NULL */
    void (*done)(const void *report);
    struct bt_gatt_service service;
    struct k_work_delayable work;
    bool present;
};

/* Before Bluetooth starts, or any time after ZMK has loaded its settings */
int hid_device_add(struct hid_device *dev);
int hid_device_remove(struct hid_device *dev);

/* Sends a report soon. If Bluetooth is busy, it sends how things are later on */
void hid_device_send(struct hid_device *dev);

/* For HID_DEVICE_DEFINE */
void hid_device_work(struct k_work *work);
ssize_t hid_device_read_info(struct bt_conn *conn, const struct bt_gatt_attr *attr, void *buf,
                             uint16_t len, uint16_t offset);
ssize_t hid_device_read_report_map(struct bt_conn *conn, const struct bt_gatt_attr *attr, void *buf,
                                   uint16_t len, uint16_t offset);
ssize_t hid_device_read_report(struct bt_conn *conn, const struct bt_gatt_attr *attr, void *buf,
                               uint16_t len, uint16_t offset);
ssize_t hid_device_read_report_ref(struct bt_conn *conn, const struct bt_gatt_attr *attr, void *buf,
                                   uint16_t len, uint16_t offset);
ssize_t hid_device_write_ctrl_point(struct bt_conn *conn, const struct bt_gatt_attr *attr,
                                    const void *buf, uint16_t len, uint16_t offset, uint8_t flags);

#define HID_DEVICE_DEFINE(name, _first_handle, _report_map, _report_type, _get_report, _done)      \
    BUILD_ASSERT(sizeof(_report_type) <= HID_DEVICE_MAX_REPORT);                                   \
    static struct hid_device name;                                                                 \
    static void name##_ccc_changed(const struct bt_gatt_attr *attr, uint16_t value) {              \
        /* Keys may be held already */                                                             \
        if (value == BT_GATT_CCC_NOTIFY) {                                                         \
            hid_device_send(&name);                                                                \
        }                                                                                          \
    }                                                                                              \
    static struct bt_gatt_attr name##_attrs[] = {                                                  \
        BT_GATT_PRIMARY_SERVICE(BT_UUID_HIDS),                                                     \
        BT_GATT_CHARACTERISTIC(BT_UUID_HIDS_INFO, BT_GATT_CHRC_READ, BT_GATT_PERM_READ,            \
                               hid_device_read_info, NULL, NULL),                                  \
        BT_GATT_CHARACTERISTIC(BT_UUID_HIDS_REPORT_MAP, BT_GATT_CHRC_READ,                         \
                               BT_GATT_PERM_READ_ENCRYPT, hid_device_read_report_map, NULL,        \
                               &name),                                                             \
        BT_GATT_CHARACTERISTIC(BT_UUID_HIDS_CTRL_POINT, BT_GATT_CHRC_WRITE_WITHOUT_RESP,           \
                               BT_GATT_PERM_WRITE, NULL, hid_device_write_ctrl_point, NULL),       \
        BT_GATT_CHARACTERISTIC(BT_UUID_HIDS_REPORT, BT_GATT_CHRC_READ | BT_GATT_CHRC_NOTIFY,       \
                               BT_GATT_PERM_READ_ENCRYPT, hid_device_read_report, NULL, &name),    \
        BT_GATT_CCC(name##_ccc_changed, BT_GATT_PERM_READ_ENCRYPT | BT_GATT_PERM_WRITE_ENCRYPT),   \
        BT_GATT_DESCRIPTOR(BT_UUID_HIDS_REPORT_REF, BT_GATT_PERM_READ_ENCRYPT,                     \
                           hid_device_read_report_ref, NULL, NULL),                                \
    };                                                                                             \
    static struct hid_device name = {                                                              \
        .first_handle = _first_handle,                                                             \
        .report_map = _report_map,                                                                 \
        .report_map_size = sizeof(_report_map),                                                    \
        .report_size = sizeof(_report_type),                                                       \
        .get_report = _get_report,                                                                 \
        .done = _done,                                                                             \
        .service = BT_GATT_SERVICE(name##_attrs),                                                  \
        .work = Z_WORK_DELAYABLE_INITIALIZER(hid_device_work),                                     \
    }
