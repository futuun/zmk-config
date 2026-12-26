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

#include <zephyr/bluetooth/bluetooth.h>
#include <zephyr/bluetooth/gatt.h>
#include <zephyr/bluetooth/uuid.h>
#include <zephyr/kernel.h>
#include <zephyr/sys/util.h>

#define HID_DEVICE_MAX_REPORT 16

/*
 * Where each device starts in the list of Bluetooth attributes, after all of
 * ZMK's. In the same place, macOS took one device for another it remembered: it
 * only looks again if the list's structure changes, not a device's report map.
 */
#define HID_DEVICE_GAMEPAD_HANDLE 0x200
#define HID_DEVICE_SPACE_MOUSE_HANDLE 0x300
/* Where a device's own id starts, before the device */
#define HID_DEVICE_ID_OFFSET 0x10

enum hid_report_type { HID_REPORT_INPUT = 1, HID_REPORT_OUTPUT, HID_REPORT_FEATURE };

struct hid_report {
    uint8_t id;
    uint8_t type;
    uint8_t size;
    /* Fills in how things are now, and says whether that's worth sending. NULL: zeros */
    bool (*get)(void *report);
    /* The report went out, or there's no one to take it. Can be NULL */
    void (*done)(const void *report);
};

struct hid_device {
    uint16_t first_handle;
    const uint8_t *report_map;
    uint16_t report_map_size;
    /* What the keyboard sends */
    const struct hid_report *inputs;
    uint8_t input_count;
    struct bt_gatt_service service;
    /* From HID_DEVICE_ID, or NULL for the keyboard's id. Needs CONFIG_BT_DIS=n */
    struct bt_gatt_service *id;
    struct k_work_delayable work;
    struct k_work_delayable show_work;
    bool show;
    bool present;
};

/* Adds it soon, or removes it a second later */
void hid_device_show(struct hid_device *dev, bool show);
void hid_device_hide_now(struct hid_device *dev);

/* Sends the reports soon. If Bluetooth is busy, it sends how things are later on */
void hid_device_send(struct hid_device *dev);
void hid_device_send_after(struct hid_device *dev, k_timeout_t delay);

/* For HID_DEVICE_DEFINE */
void hid_device_work(struct k_work *work);
void hid_device_show_work(struct k_work *work);
ssize_t hid_device_read_pnp_id(struct bt_conn *conn, const struct bt_gatt_attr *attr, void *buf,
                               uint16_t len, uint16_t offset);
ssize_t hid_device_read_string(struct bt_conn *conn, const struct bt_gatt_attr *attr, void *buf,
                               uint16_t len, uint16_t offset);
ssize_t hid_device_read_info(struct bt_conn *conn, const struct bt_gatt_attr *attr, void *buf,
                             uint16_t len, uint16_t offset);
ssize_t hid_device_read_report_map(struct bt_conn *conn, const struct bt_gatt_attr *attr, void *buf,
                                   uint16_t len, uint16_t offset);
ssize_t hid_device_read_report(struct bt_conn *conn, const struct bt_gatt_attr *attr, void *buf,
                               uint16_t len, uint16_t offset);
ssize_t hid_device_read_report_ref(struct bt_conn *conn, const struct bt_gatt_attr *attr, void *buf,
                                   uint16_t len, uint16_t offset);
ssize_t hid_device_write_ignored(struct bt_conn *conn, const struct bt_gatt_attr *attr,
                                    const void *buf, uint16_t len, uint16_t offset, uint8_t flags);

/* Attributes of an entry of the device's inputs */
#define HID_DEVICE_INPUT(name, report)                                                             \
    BT_GATT_CHARACTERISTIC(BT_UUID_HIDS_REPORT, BT_GATT_CHRC_READ | BT_GATT_CHRC_NOTIFY,           \
                           BT_GATT_PERM_READ_ENCRYPT, hid_device_read_report, NULL,                \
                           (void *)&report),                                                       \
        BT_GATT_CCC(name##_ccc_changed, BT_GATT_PERM_READ_ENCRYPT | BT_GATT_PERM_WRITE_ENCRYPT),   \
        BT_GATT_DESCRIPTOR(BT_UUID_HIDS_REPORT_REF, BT_GATT_PERM_READ_ENCRYPT,                     \
                           hid_device_read_report_ref, NULL, (void *)&report)

/* Attributes of an output or feature report. What the computer writes is ignored */
#define HID_DEVICE_IGNORED(report)                                                                 \
    BT_GATT_CHARACTERISTIC(                                                                        \
        BT_UUID_HIDS_REPORT,                                                                       \
        BT_GATT_CHRC_READ | BT_GATT_CHRC_WRITE | BT_GATT_CHRC_WRITE_WITHOUT_RESP,                  \
        BT_GATT_PERM_READ_ENCRYPT | BT_GATT_PERM_WRITE_ENCRYPT, hid_device_read_report,            \
        hid_device_write_ignored, (void *)&report),                                                \
        BT_GATT_DESCRIPTOR(BT_UUID_HIDS_REPORT_REF, BT_GATT_PERM_READ_ENCRYPT,                     \
                           hid_device_read_report_ref, NULL, (void *)&report)

/* A Device Information service, which takes the place of the keyboard's */
#define HID_DEVICE_ID(name, vendor, product, manufacturer, model)                                  \
    static const uint8_t name##_pnp_id[HID_DEVICE_PNP_ID_SIZE] = {                                 \
        0x02 /* USB's vendor list */, BT_BYTES_LIST_LE16(vendor), BT_BYTES_LIST_LE16(product),     \
        BT_BYTES_LIST_LE16(1)};                                                                    \
    static struct bt_gatt_attr name##_attrs[] = {                                                  \
        BT_GATT_PRIMARY_SERVICE(BT_UUID_DIS),                                                      \
        BT_GATT_CHARACTERISTIC(BT_UUID_DIS_MODEL_NUMBER, BT_GATT_CHRC_READ, BT_GATT_PERM_READ,     \
                               hid_device_read_string, NULL, (void *)model),                       \
        BT_GATT_CHARACTERISTIC(BT_UUID_DIS_MANUFACTURER_NAME, BT_GATT_CHRC_READ,                   \
                               BT_GATT_PERM_READ, hid_device_read_string, NULL,                    \
                               (void *)manufacturer),                                              \
        BT_GATT_CHARACTERISTIC(BT_UUID_DIS_PNP_ID, BT_GATT_CHRC_READ, BT_GATT_PERM_READ,           \
                               hid_device_read_pnp_id, NULL, (void *)name##_pnp_id),               \
    };                                                                                             \
    static struct bt_gatt_service name = BT_GATT_SERVICE(name##_attrs)
#define HID_DEVICE_PNP_ID_SIZE 7

/* Then the attributes of the reports, one for each */
#define HID_DEVICE_DEFINE(name, _id, _first_handle, _report_map, _inputs, ...)                     \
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
                               BT_GATT_PERM_WRITE, NULL, hid_device_write_ignored, NULL),          \
        __VA_ARGS__};                                                                              \
    static struct hid_device name = {                                                              \
        .first_handle = _first_handle,                                                             \
        .report_map = _report_map,                                                                 \
        .report_map_size = sizeof(_report_map),                                                    \
        .inputs = _inputs,                                                                         \
        .input_count = ARRAY_SIZE(_inputs),                                                        \
        .service = BT_GATT_SERVICE(name##_attrs),                                                  \
        .id = _id,                                                                                 \
        .work = Z_WORK_DELAYABLE_INITIALIZER(hid_device_work),                                     \
        .show_work = Z_WORK_DELAYABLE_INITIALIZER(hid_device_show_work),                           \
    }
