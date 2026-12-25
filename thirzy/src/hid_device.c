/*
 * Bluetooth HID services that can come and go, for the gamepad and the 3D
 * mouse. ZMK's own can't, and it's only for the keyboard and mouse.
 *
 * SPDX-License-Identifier: MIT
 */

#include <zephyr/bluetooth/conn.h>
#include <zephyr/logging/log.h>
#include <zephyr/sys/byteorder.h>

#include <zmk/ble.h>
#include <zmk/endpoints.h>

#include "hid_device.h"

LOG_MODULE_REGISTER(thirzy_hid, CONFIG_THIRZY_LOG_LEVEL);

#define RETRY_AFTER K_MSEC(5)

ssize_t hid_device_read_info(struct bt_conn *conn, const struct bt_gatt_attr *attr, void *buf,
                             uint16_t len, uint16_t offset) {
    static const struct __packed {
        uint16_t version;
        uint8_t country;
        uint8_t flags;
    } info = {.version = sys_cpu_to_le16(0x0111), .flags = BIT(1) /* normally connectable */};

    return bt_gatt_attr_read(conn, attr, buf, len, offset, &info, sizeof(info));
}

ssize_t hid_device_read_report_map(struct bt_conn *conn, const struct bt_gatt_attr *attr, void *buf,
                                   uint16_t len, uint16_t offset) {
    const struct hid_device *dev = attr->user_data;

    return bt_gatt_attr_read(conn, attr, buf, len, offset, dev->report_map, dev->report_map_size);
}

ssize_t hid_device_read_report(struct bt_conn *conn, const struct bt_gatt_attr *attr, void *buf,
                               uint16_t len, uint16_t offset) {
    const struct hid_device *dev = attr->user_data;
    uint8_t report[HID_DEVICE_MAX_REPORT];

    dev->get_report(report);
    return bt_gatt_attr_read(conn, attr, buf, len, offset, report, dev->report_size);
}

ssize_t hid_device_read_report_ref(struct bt_conn *conn, const struct bt_gatt_attr *attr, void *buf,
                                   uint16_t len, uint16_t offset) {
    static const uint8_t ref[] = {HID_DEVICE_REPORT_ID, 1 /* input */};

    return bt_gatt_attr_read(conn, attr, buf, len, offset, ref, sizeof(ref));
}

/* Required, but there's nothing to do when the computer goes to sleep */
ssize_t hid_device_write_ctrl_point(struct bt_conn *conn, const struct bt_gatt_attr *attr,
                                    const void *buf, uint16_t len, uint16_t offset, uint8_t flags) {
    return len;
}

static int notify(struct hid_device *dev, const void *report) {
    if (!dev->present || zmk_endpoint_get_selected().transport != ZMK_TRANSPORT_BLE) {
        return -ENOTCONN;
    }

    struct bt_conn *conn = zmk_ble_active_profile_conn();
    if (!conn) {
        return -ENOTCONN;
    }

    int err = bt_gatt_notify_uuid(conn, BT_UUID_HIDS_REPORT, dev->service.attrs, report,
                                  dev->report_size);
    bt_conn_unref(conn);
    return err;
}

void hid_device_work(struct k_work *work) {
    struct hid_device *dev =
        CONTAINER_OF(k_work_delayable_from_work(work), struct hid_device, work);
    uint8_t report[HID_DEVICE_MAX_REPORT];

    dev->get_report(report);
    if (notify(dev, report) == -ENOMEM) {
        k_work_reschedule(&dev->work, RETRY_AFTER);
    } else if (dev->done) {
        dev->done(report);
    }
}

void hid_device_send(struct hid_device *dev) { k_work_reschedule(&dev->work, K_NO_WAIT); }

int hid_device_add(struct hid_device *dev) {
    /* The rest of its attributes follow this one */
    dev->service.attrs[0].handle = dev->first_handle;

    int err = bt_gatt_service_register(&dev->service);

    dev->present = !err;
    return err;
}

int hid_device_remove(struct hid_device *dev) {
    int err = bt_gatt_service_unregister(&dev->service);

    if (!err) {
        dev->present = false;
    }
    return err;
}
