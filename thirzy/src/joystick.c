/*
 * 3D mouse: a Bluetooth joystick next to the keyboard. It's there all the time,
 * since the Fusion plugin doesn't connect again by itself, but only if the
 * keymap has keys for it.
 *
 * The report is the one of badjeff's zmk-hid-joystick, which his plugins read:
 * each axis has the movement since the last report, not a position.
 *
 * SPDX-License-Identifier: MIT
 */

#define DT_DRV_COMPAT thirzy_joystick

#include <zephyr/devicetree.h>
#include <zephyr/init.h>
#include <zephyr/input/input.h>
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>
#include <zephyr/spinlock.h>
#include <zephyr/sys/byteorder.h>
#include <zephyr/sys/util.h>

#include <thirzy/joystick.h>

#include "hid_device.h"
#include "key_lists.h"

LOG_MODULE_REGISTER(thirzy_joystick, CONFIG_THIRZY_LOG_LEVEL);

#define FULL 127

static const uint16_t axis_codes[] = {INPUT_REL_X,  INPUT_REL_Y,  INPUT_REL_Z,
                                      INPUT_REL_RX, INPUT_REL_RY, INPUT_REL_RZ};
#define AXES ARRAY_SIZE(axis_codes)

struct __packed report {
    int8_t axes[AXES];
    uint16_t buttons;
};

static const uint8_t report_map[] = {
    0x05, 0x01,                 /* Usage Page (Generic Desktop) */
    0x09, 0x04,                 /* Usage (Joystick) */
    0xa1, 0x01,                 /* Collection (Application) */
    0x85, HID_DEVICE_REPORT_ID, /*   Report ID */
    0xa1, 0x02,                 /*   Collection (Logical) */
    0x05, 0x01,                 /*     Usage Page (Generic Desktop) */
    0x09, 0x30,                 /*     Usage (X) */
    0x09, 0x31,                 /*     Usage (Y) */
    0x09, 0x32,                 /*     Usage (Z) */
    0x09, 0x33,                 /*     Usage (Rx) */
    0x09, 0x34,                 /*     Usage (Ry) */
    0x09, 0x35,                 /*     Usage (Rz) */
    0x15, 0x81,                 /*     Logical Minimum (-127) */
    0x25, 0x7f,                 /*     Logical Maximum (127) */
    0x75, 0x08,                 /*     Report Size (8) */
    0x95, 0x06,                 /*     Report Count (6) */
    0x81, 0x06,                 /*     Input (Data, Variable, Relative) */
    0x05, 0x09,                 /*     Usage Page (Button) */
    0x19, 0x01,                 /*     Usage Minimum (1) */
    0x29, 0x10,                 /*     Usage Maximum (16) */
    0x15, 0x00,                 /*     Logical Minimum (0) */
    0x25, 0x01,                 /*     Logical Maximum (1) */
    0x75, 0x01,                 /*     Report Size (1) */
    0x95, 0x10,                 /*     Report Count (16) */
    0x81, 0x02,                 /*     Input (Data, Variable, Absolute) */
    0xc0,                       /*   End Collection */
    0xc0,                       /* End Collection */
};

static struct k_spinlock lock;
/* Movement not sent yet */
static int moved[AXES];
static uint16_t buttons;

static void get_report(void *data) {
    struct report *report = data;

    K_SPINLOCK(&lock) {
        for (int axis = 0; axis < AXES; axis++) {
            report->axes[axis] = CLAMP(moved[axis], -FULL, FULL);
        }
        report->buttons = sys_cpu_to_le16(buttons);
    }
}

static void done(const void *data);

HID_DEVICE_DEFINE(joystick, HID_DEVICE_JOYSTICK_HANDLE, report_map, struct report, get_report, done);

static void done(const void *data) {
    const struct report *report = data;
    bool more = false;

    K_SPINLOCK(&lock) {
        for (int axis = 0; axis < AXES; axis++) {
            moved[axis] -= report->axes[axis];
            more |= moved[axis] != 0;
        }
    }
    if (more) {
        hid_device_send(&joystick);
    }
}

void thirzy_joystick_button(uint32_t button, bool pressed) {
    K_SPINLOCK(&lock) { WRITE_BIT(buttons, button, pressed); }
    hid_device_send(&joystick);
}

static void on_input(struct input_event *event, void *user_data) {
    if (event->type != INPUT_EV_REL) {
        return;
    }
    for (int axis = 0; axis < AXES; axis++) {
        if (axis_codes[axis] == event->code) {
            K_SPINLOCK(&lock) { moved[axis] += event->value; }
        }
    }
    if (event->sync) {
        hid_device_send(&joystick);
    }
}

#define LISTEN(node, prop, i)                                                                      \
    INPUT_CALLBACK_DEFINE_NAMED(DEVICE_DT_GET(DT_PHANDLE_BY_IDX(node, prop, i)), on_input, NULL,   \
                                thirzy_joystick_##i);

DT_INST_FOREACH_PROP_ELEM(0, inputs, LISTEN)

static int joystick_init(void) {
    if (!thirzy_key_lists_view()) {
        return 0;
    }

    int err = hid_device_add(&joystick);
    if (err) {
        LOG_ERR("Can't add the joystick (%d)", err);
    }
    return err;
}

/* Before Bluetooth starts, so the computer finds the same services as last time */
SYS_INIT(joystick_init, APPLICATION, 0);
BUILD_ASSERT(CONFIG_ZMK_BLE_INIT_PRIORITY > 0);
