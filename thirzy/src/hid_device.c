/*
 * Bluetooth HID services that can come and go, for the gamepad and the 3D
 * mouse. ZMK's own can't, and it's only for the keyboard and mouse.
 *
 * SPDX-License-Identifier: MIT
 */

#include <string.h>

#include <zephyr/bluetooth/conn.h>
#include <zephyr/init.h>
#include <zephyr/logging/log.h>
#include <zephyr/sys/byteorder.h>

#include <zmk/ble.h>
#include <zmk/endpoints.h>

#include "hid_device.h"

LOG_MODULE_REGISTER(thirzy_hid, CONFIG_THIRZY_LOG_LEVEL);

#define RETRY_AFTER K_MSEC(5)
/* Passing through other layers shouldn't make the computer lose the device */
#define REMOVE_AFTER K_SECONDS(1)

ssize_t hid_device_read_pnp_id(struct bt_conn *conn, const struct bt_gatt_attr *attr, void *buf,
                               uint16_t len, uint16_t offset) {
    return bt_gatt_attr_read(conn, attr, buf, len, offset, attr->user_data, HID_DEVICE_PNP_ID_SIZE);
}

ssize_t hid_device_read_string(struct bt_conn *conn, const struct bt_gatt_attr *attr, void *buf,
                               uint16_t len, uint16_t offset) {
    return bt_gatt_attr_read(conn, attr, buf, len, offset, attr->user_data,
                             strlen(attr->user_data));
}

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
    const struct hid_report *report = attr->user_data;
    uint8_t data[HID_DEVICE_MAX_REPORT] = {0};

    if (report->get) {
        report->get(data);
    }
    return bt_gatt_attr_read(conn, attr, buf, len, offset, data, report->size);
}

ssize_t hid_device_read_report_ref(struct bt_conn *conn, const struct bt_gatt_attr *attr, void *buf,
                                   uint16_t len, uint16_t offset) {
    const struct hid_report *report = attr->user_data;
    const uint8_t ref[] = {report->id, report->type};

    return bt_gatt_attr_read(conn, attr, buf, len, offset, ref, sizeof(ref));
}

/* Such as the control point: there's nothing to do when the computer goes to sleep */
ssize_t hid_device_write_ignored(struct bt_conn *conn, const struct bt_gatt_attr *attr,
                                 const void *buf, uint16_t len, uint16_t offset, uint8_t flags) {
    return len;
}

static const struct bt_gatt_attr *find_input(const struct hid_device *dev, int input) {
    for (int i = 0; i < dev->service.attr_count; i++) {
        const struct bt_gatt_attr *attr = &dev->service.attrs[i];

        if (attr->read == hid_device_read_report && attr->user_data == &dev->inputs[input]) {
            return attr;
        }
    }
    return NULL;
}

static int notify(struct hid_device *dev, int input, const void *data) {
    if (!dev->present || zmk_endpoint_get_selected().transport != ZMK_TRANSPORT_BLE) {
        return -ENOTCONN;
    }

    struct bt_conn *conn = zmk_ble_active_profile_conn();
    if (!conn) {
        return -ENOTCONN;
    }

    int err = bt_gatt_notify(conn, find_input(dev, input), data, dev->inputs[input].size);
    bt_conn_unref(conn);
    return err;
}

void hid_device_work(struct k_work *work) {
    struct hid_device *dev =
        CONTAINER_OF(k_work_delayable_from_work(work), struct hid_device, work);

    for (int i = 0; i < dev->input_count; i++) {
        const struct hid_report *report = &dev->inputs[i];
        uint8_t data[HID_DEVICE_MAX_REPORT] = {0};

        if (!report->get(data)) {
            continue;
        }
        if (notify(dev, i, data) == -ENOMEM) {
            k_work_reschedule(&dev->work, RETRY_AFTER);
            return;
        }
        if (report->done) {
            report->done(data);
        }
    }
}

void hid_device_send(struct hid_device *dev) { k_work_reschedule(&dev->work, K_NO_WAIT); }

void hid_device_send_after(struct hid_device *dev, k_timeout_t delay) {
    k_work_schedule(&dev->work, delay);
}

static int add_service(struct bt_gatt_service *service, uint16_t first_handle) {
    /* All of them: Zephyr would put the rest after the last device in its list */
    for (int i = 0; i < service->attr_count; i++) {
        service->attrs[i].handle = first_handle + i;
    }
    return bt_gatt_service_register(service);
}

/*
 * An id is for the whole keyboard, but macOS only looks at it when a device
 * arrives. So a device can have its own, as long as it's the only one in the
 * list: of two, macOS takes either.
 */
#if IS_ENABLED(CONFIG_BT_DIS)
static int add_keyboard_id(void) { return 0; }
static int remove_keyboard_id(void) { return 0; }
#else
#define KEYBOARD_ID_HANDLE 0x100

HID_DEVICE_ID(keyboard_id, CONFIG_BT_DIS_PNP_VID, CONFIG_BT_DIS_PNP_PID,
              CONFIG_BT_DIS_MANUF_NAME_STR, CONFIG_BT_DIS_MODEL_NUMBER_STR);

static int add_keyboard_id(void) { return add_service(&keyboard_id, KEYBOARD_ID_HANDLE); }
static int remove_keyboard_id(void) { return bt_gatt_service_unregister(&keyboard_id); }

/* Before Bluetooth starts */
SYS_INIT(add_keyboard_id, APPLICATION, 0);
#endif

/* The device whose id is there instead of the keyboard's */
static struct hid_device *has_own_id;

static int remove_device(struct hid_device *dev) {
    int err = bt_gatt_service_unregister(&dev->service);

    if (err) {
        return err;
    }
    dev->present = false;
    if (dev->id) {
        has_own_id = NULL;
        bt_gatt_service_unregister(dev->id);
        return add_keyboard_id();
    }
    return 0;
}

static int add(struct hid_device *dev) {
    int err;

    if (has_own_id) {
        /* Its time isn't up yet, but this device would get its id */
        has_own_id->show = false;
        err = remove_device(has_own_id);
        if (err) {
            return err;
        }
    }
    if (dev->id) {
        has_own_id = dev;
        remove_keyboard_id();
        err = add_service(dev->id, dev->first_handle - HID_DEVICE_ID_OFFSET);
        if (err) {
            return err;
        }
    }
    err = add_service(&dev->service, dev->first_handle);
    dev->present = !err;
    return err;
}

void hid_device_show_work(struct k_work *work) {
    struct hid_device *dev =
        CONTAINER_OF(k_work_delayable_from_work(work), struct hid_device, show_work);
    int err = 0;

    if (dev->show && !dev->present) {
        err = add(dev);
    } else if (!dev->show && dev->present) {
        err = remove_device(dev);
    }
    if (err) {
        LOG_ERR("Can't %s a device (%d)", dev->show ? "add" : "remove", err);
    }
}

void hid_device_show(struct hid_device *dev, bool show) {
    dev->show = show;
    k_work_reschedule(&dev->show_work, show ? K_NO_WAIT : REMOVE_AFTER);
}

void hid_device_hide_now(struct hid_device *dev) {
    dev->show = false;
    k_work_reschedule(&dev->show_work, K_NO_WAIT);
}
