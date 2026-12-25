/*
 * Gamepad: a Bluetooth device next to the keyboard, which only exists while a
 * layer with gamepad keys is active. That way computers don't see a controller
 * the rest of the time. It can't come and go like that over USB, so there's none.
 *
 * SPDX-License-Identifier: MIT
 */

#define DT_DRV_COMPAT thirzy_gamepad

#include <string.h>

#include <zephyr/bluetooth/conn.h>
#include <zephyr/devicetree.h>
#include <zephyr/input/input.h>
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>
#include <zephyr/spinlock.h>
#include <zephyr/sys/byteorder.h>
#include <zephyr/sys/util.h>

#include <dt-bindings/thirzy/axis.h>
#include <zmk/event_manager.h>
#include <zmk/events/layer_state_changed.h>
#include <zmk/keymap.h>

#include <thirzy/gamepad.h>

#include "hid_device.h"
#include "key_lists.h"

LOG_MODULE_REGISTER(thirzy_gamepad, CONFIG_THIRZY_LOG_LEVEL);

/* Passing through other layers shouldn't make the computer lose the gamepad */
#define REMOVE_AFTER K_SECONDS(1)

#define FULL 127

/* As Xbox controllers have them over Bluetooth, but 8 bits per axis */
static const uint16_t axis_codes[] = {INPUT_ABS_X,  INPUT_ABS_Y,     INPUT_ABS_Z,
                                      INPUT_ABS_RZ, INPUT_ABS_BRAKE, INPUT_ABS_GAS};
#define AXES ARRAY_SIZE(axis_codes)

struct __packed report {
    int8_t axes[AXES];
    uint16_t buttons;
    /* 1 is up, then clockwise. 0: none */
    uint8_t dpad;
};

static const uint8_t report_map[] = {
    0x05, 0x01,       /* Usage Page (Generic Desktop) */
    0x09, 0x05,       /* Usage (Game Pad) */
    0xa1, 0x01,       /* Collection (Application) */
    0x85, HID_DEVICE_REPORT_ID, /*   Report ID */
    0x09, 0x30,       /*   Usage (X) */
    0x09, 0x31,       /*   Usage (Y) */
    0x09, 0x32,       /*   Usage (Z) */
    0x09, 0x35,       /*   Usage (Rz) */
    0x15, 0x81,       /*   Logical Minimum (-127) */
    0x25, 0x7f,       /*   Logical Maximum (127) */
    0x75, 0x08,       /*   Report Size (8) */
    0x95, 0x04,       /*   Report Count (4) */
    0x81, 0x02,       /*   Input (Data, Variable, Absolute) */
    0x05, 0x02,       /*   Usage Page (Simulation Controls) */
    0x09, 0xc5,       /*   Usage (Brake) */
    0x09, 0xc4,       /*   Usage (Accelerator) */
    0x15, 0x00,       /*   Logical Minimum (0) */
    0x95, 0x02,       /*   Report Count (2) */
    0x81, 0x02,       /*   Input (Data, Variable, Absolute) */
    0x05, 0x09,       /*   Usage Page (Button) */
    0x19, 0x01,       /*   Usage Minimum (1) */
    0x29, 0x10,       /*   Usage Maximum (16) */
    0x25, 0x01,       /*   Logical Maximum (1) */
    0x75, 0x01,       /*   Report Size (1) */
    0x95, 0x10,       /*   Report Count (16) */
    0x81, 0x02,       /*   Input (Data, Variable, Absolute) */
    0x05, 0x01,       /*   Usage Page (Generic Desktop) */
    0x09, 0x39,       /*   Usage (Hat Switch) */
    0x15, 0x01,       /*   Logical Minimum (1) */
    0x25, 0x08,       /*   Logical Maximum (8) */
    0x35, 0x00,       /*   Physical Minimum (0) */
    0x46, 0x3b, 0x01, /*   Physical Maximum (315) */
    0x65, 0x14,       /*   Unit (Degrees) */
    0x75, 0x08,       /*   Report Size (8) */
    0x95, 0x01,       /*   Report Count (1) */
    0x81, 0x42,       /*   Input (Data, Variable, Absolute, Null State) */
    0xc0,             /* End Collection */
};

/* Where the axes come from: this half's analog stick, and what the other half sends */
#define IS_SPLIT(node, prop, i) DT_NODE_HAS_COMPAT(DT_PHANDLE_BY_IDX(node, prop, i), zmk_input_split)
static const bool from_split[] = {DT_INST_FOREACH_PROP_ELEM_SEP(0, inputs, IS_SPLIT, (, ))};

static struct k_spinlock lock;
static int8_t axes[ARRAY_SIZE(from_split)][AXES];
/* One bit per PAD_ and DPAD_ button */
static uint32_t buttons;

static void get_report(void *data) {
    struct report *report = data;
    uint32_t held;

    memset(report, 0, sizeof(*report));
    K_SPINLOCK(&lock) {
        for (int axis = 0; axis < AXES; axis++) {
            int sum = 0;

            for (int i = 0; i < ARRAY_SIZE(axes); i++) {
                sum += axes[i][axis];
            }
            report->axes[axis] = CLAMP(sum, -FULL, FULL);
        }
        held = buttons;
    }
    report->buttons = sys_cpu_to_le16(held & BIT_MASK(16));

    /* Rows: up, middle, down. Columns: left, middle, right */
    static const uint8_t dpad[3][3] = {{8, 1, 2}, {7, 0, 3}, {6, 5, 4}};
    int x = IS_BIT_SET(held, DPAD_RIGHT) - IS_BIT_SET(held, DPAD_LEFT);
    int y = IS_BIT_SET(held, DPAD_DOWN) - IS_BIT_SET(held, DPAD_UP);

    report->dpad = dpad[y + 1][x + 1];
}

HID_DEVICE_DEFINE(gamepad, HID_DEVICE_GAMEPAD_HANDLE, report_map, struct report, get_report, NULL);

void thirzy_gamepad_button(uint32_t button, bool pressed) {
    K_SPINLOCK(&lock) { WRITE_BIT(buttons, button, pressed); }
    hid_device_send(&gamepad);
}

static void on_input(struct input_event *event, void *user_data) {
    int source = POINTER_TO_INT(user_data);

    if (event->type != INPUT_EV_ABS) {
        return;
    }
    for (int axis = 0; axis < AXES; axis++) {
        if (axis_codes[axis] == event->code) {
            K_SPINLOCK(&lock) { axes[source][axis] = CLAMP(event->value, -FULL, FULL); }
        }
    }
    if (event->sync) {
        hid_device_send(&gamepad);
    }
}

#define LISTEN(node, prop, i)                                                                      \
    INPUT_CALLBACK_DEFINE_NAMED(DEVICE_DT_GET(DT_PHANDLE_BY_IDX(node, prop, i)), on_input,         \
                                INT_TO_POINTER(i), thirzy_gamepad_##i);

DT_INST_FOREACH_PROP_ELEM(0, inputs, LISTEN)

/* The other half is gone: center its sticks, it can't do that anymore */
static void on_disconnected(struct bt_conn *conn, uint8_t reason) {
    struct bt_conn_info info;

    if (bt_conn_get_info(conn, &info) || info.role != BT_CONN_ROLE_CENTRAL) {
        return;
    }
    K_SPINLOCK(&lock) {
        for (int i = 0; i < ARRAY_SIZE(axes); i++) {
            if (from_split[i]) {
                memset(axes[i], 0, sizeof(axes[i]));
            }
        }
    }
    hid_device_send(&gamepad);
}

BT_CONN_CB_DEFINE(thirzy_gamepad_conn) = {.disconnected = on_disconnected};

static bool wanted(void) { return thirzy_key_lists_gamepad(zmk_keymap_layer_state()); }

static void update(struct k_work *work) {
    if (wanted() == gamepad.present) {
        return;
    }

    int err = gamepad.present ? hid_device_remove(&gamepad) : hid_device_add(&gamepad);

    if (err) {
        LOG_ERR("Can't %s the gamepad (%d)", gamepad.present ? "remove" : "add", err);
    }
}
static K_WORK_DELAYABLE_DEFINE(update_work, update);

static int on_layers_changed(const zmk_event_t *eh) {
    k_work_reschedule(&update_work, wanted() ? K_NO_WAIT : REMOVE_AFTER);
    return ZMK_EV_EVENT_BUBBLE;
}

ZMK_LISTENER(thirzy_gamepad, on_layers_changed);
ZMK_SUBSCRIPTION(thirzy_gamepad, zmk_layer_state_changed);
