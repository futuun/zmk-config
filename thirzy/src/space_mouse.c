/*
 * 3D mouse in the format of 3Dconnexion's SpaceMouse, for their driver and for
 * Axial, an open-source one. It reports how far each axis is pushed, and the
 * driver moves the view. Only there while a layer with keys for it is active.
 *
 * SPDX-License-Identifier: MIT
 */

#define DT_DRV_COMPAT thirzy_space_mouse

#include <string.h>

#include <zephyr/bluetooth/conn.h>
#include <zephyr/devicetree.h>
#include <zephyr/input/input.h>
#include <zephyr/kernel.h>
#include <zephyr/spinlock.h>
#include <zephyr/sys/byteorder.h>
#include <zephyr/sys/util.h>

#include <zmk/battery.h>
#include <zmk/event_manager.h>
#include <zmk/events/layer_state_changed.h>
#include <zmk/keymap.h>

#include <thirzy/space_mouse.h>

#include "hid_device.h"
#include "key_lists.h"

#define FULL 350
/* The real one sends about 65 reports per second while it's pushed */
#define SEND_EVERY K_MSEC(15)
/*
 * The 3D mouse's id takes the place of the keyboard's, so it has to wait until
 * macOS has read the keyboard, which takes it up to 3 seconds
 */
#define SETTLE K_SECONDS(5)

static const uint16_t axis_codes[] = {INPUT_REL_X,  INPUT_REL_Y,  INPUT_REL_Z,
                                      INPUT_REL_RX, INPUT_REL_RY, INPUT_REL_RZ};
#define AXES ARRAY_SIZE(axis_codes)

/*
 * Of a SpaceMouse Wireless BT, as captured in https://github.com/consi/axial/pull/18.
 * Report 1: six axes, -350 to 350. 3: two buttons. 4: LED. 0x17: battery. The
 * rest: settings, all 0 here.
 */
static const uint8_t report_map[] = {
    // clang-format off
    0x05, 0x01, 0x09, 0x08, 0xa1, 0x01, 0xa1, 0x00, 0x85, 0x01, 0x16, 0xa2, 0xfe, 0x26, 0x5e, 0x01,
    0x36, 0x88, 0xfa, 0x46, 0x78, 0x05, 0x55, 0x0c, 0x65, 0x11, 0x09, 0x30, 0x09, 0x31, 0x09, 0x32,
    0x09, 0x33, 0x09, 0x34, 0x09, 0x35, 0x75, 0x10, 0x95, 0x06, 0x81, 0x02, 0xc0, 0xa1, 0x02, 0x85,
    0x03, 0x05, 0x01, 0x05, 0x09, 0x19, 0x01, 0x29, 0x02, 0x15, 0x00, 0x25, 0x01, 0x35, 0x00, 0x45,
    0x01, 0x75, 0x01, 0x95, 0x02, 0x81, 0x02, 0x95, 0x0e, 0x81, 0x03, 0xc0, 0xa1, 0x02, 0x85, 0x04,
    0x05, 0x08, 0x09, 0x4b, 0x15, 0x00, 0x25, 0x01, 0x95, 0x01, 0x75, 0x01, 0x91, 0x02, 0x95, 0x01,
    0x75, 0x07, 0x91, 0x03, 0xc0, 0xa1, 0x02, 0x85, 0x17, 0x15, 0x00, 0x25, 0x64, 0x55, 0x00, 0x65,
    0x00, 0x05, 0x06, 0x09, 0x20, 0x75, 0x08, 0x95, 0x01, 0x81, 0x02, 0x15, 0x00, 0x25, 0x01, 0x06,
    0x00, 0xff, 0x09, 0x27, 0x75, 0x01, 0x95, 0x01, 0x81, 0x02, 0x75, 0x07, 0x81, 0x03, 0xc0, 0x06,
    0x00, 0xff, 0x09, 0x01, 0xa1, 0x02, 0x15, 0x80, 0x25, 0x7f, 0x75, 0x08, 0x09, 0x3a, 0xa1, 0x02,
    0x85, 0x06, 0x09, 0x21, 0x95, 0x01, 0xb1, 0x02, 0xc0, 0xa1, 0x02, 0x85, 0x07, 0x09, 0x22, 0x95,
    0x01, 0xb1, 0x02, 0xc0, 0xa1, 0x02, 0x85, 0x08, 0x09, 0x23, 0x95, 0x07, 0xb1, 0x02, 0xc0, 0xa1,
    0x02, 0x85, 0x09, 0x09, 0x24, 0x95, 0x07, 0xb1, 0x02, 0xc0, 0xa1, 0x02, 0x85, 0x0a, 0x09, 0x25,
    0x95, 0x07, 0xb1, 0x02, 0xc0, 0xa1, 0x02, 0x85, 0x0b, 0x09, 0x26, 0x95, 0x01, 0xb1, 0x02, 0xc0,
    0xa1, 0x02, 0x85, 0x13, 0x09, 0x2e, 0x95, 0x01, 0xb1, 0x02, 0xc0, 0xa1, 0x02, 0x85, 0x19, 0x09,
    0x31, 0x95, 0x04, 0xb1, 0x02, 0xc0, 0xa1, 0x02, 0x85, 0x1a, 0x09, 0x32, 0x95, 0x07, 0xb1, 0x02,
    0xc0, 0xc0, 0xc0,
    // clang-format on
};

#define IS_SPLIT(node, prop, i) DT_NODE_HAS_COMPAT(DT_PHANDLE_BY_IDX(node, prop, i), zmk_input_split)
static const bool from_split[] = {DT_INST_FOREACH_PROP_ELEM_SEP(0, inputs, IS_SPLIT, (, ))};

static struct k_spinlock lock;
static int pushed[ARRAY_SIZE(from_split)][AXES];
static uint16_t buttons;

/* What the computer has */
static bool centered = true;
static uint16_t buttons_sent;
static uint8_t battery_sent;

static bool get_axes(void *data) {
    int16_t *axes = data;
    bool center = true;

    K_SPINLOCK(&lock) {
        for (int axis = 0; axis < AXES; axis++) {
            int sum = 0;

            for (int i = 0; i < ARRAY_SIZE(pushed); i++) {
                sum += pushed[i][axis];
            }
            center = center && sum == 0;
            sys_put_le16(CLAMP(sum, -FULL, FULL), (uint8_t *)&axes[axis]);
        }
    }
    return !center || !centered;
}

static void axes_done(const void *data);

static bool get_buttons(void *data) {
    sys_put_le16(buttons, data);
    return buttons != buttons_sent;
}

static void buttons_done(const void *data) { buttons_sent = sys_get_le16(data); }

static bool get_battery(void *data) {
    *(uint8_t *)data = zmk_battery_state_of_charge();
    return *(uint8_t *)data != battery_sent;
}

static void battery_done(const void *data) { battery_sent = *(const uint8_t *)data; }

static const struct hid_report inputs[] = {
    {.id = 1,
     .type = HID_REPORT_INPUT,
     .size = AXES * sizeof(int16_t),
     .get = get_axes,
     .done = axes_done},
    {.id = 3, .type = HID_REPORT_INPUT, .size = 2, .get = get_buttons, .done = buttons_done},
    {.id = 0x17, .type = HID_REPORT_INPUT, .size = 2, .get = get_battery, .done = battery_done},
};

static const struct hid_report ignored[] = {
    {.id = 0x04, .type = HID_REPORT_OUTPUT, .size = 1},
    {.id = 0x06, .type = HID_REPORT_FEATURE, .size = 1},
    {.id = 0x07, .type = HID_REPORT_FEATURE, .size = 1},
    {.id = 0x08, .type = HID_REPORT_FEATURE, .size = 7},
    {.id = 0x09, .type = HID_REPORT_FEATURE, .size = 7},
    {.id = 0x0a, .type = HID_REPORT_FEATURE, .size = 7},
    {.id = 0x0b, .type = HID_REPORT_FEATURE, .size = 1},
    {.id = 0x13, .type = HID_REPORT_FEATURE, .size = 1},
    {.id = 0x19, .type = HID_REPORT_FEATURE, .size = 4},
    {.id = 0x1a, .type = HID_REPORT_FEATURE, .size = 7},
};

#define IGNORED(i, _) HID_DEVICE_IGNORED(ignored[i])
BUILD_ASSERT(ARRAY_SIZE(ignored) == 10);

#if DT_INST_PROP(0, spacemouse_id)
BUILD_ASSERT(!IS_ENABLED(CONFIG_BT_DIS), "spacemouse-id needs CONFIG_BT_DIS=n");
HID_DEVICE_ID(spacemouse_id, 0x256f, 0xc63a, "3Dconnexion", "SpaceMouse Wireless BT");
#define ID &spacemouse_id
#else
#define ID NULL
#endif

HID_DEVICE_DEFINE(space_mouse, ID, HID_DEVICE_SPACE_MOUSE_HANDLE, report_map, inputs,
                  HID_DEVICE_INPUT(space_mouse, inputs[0]),
                  HID_DEVICE_INPUT(space_mouse, inputs[1]),
                  HID_DEVICE_INPUT(space_mouse, inputs[2]), LISTIFY(10, IGNORED, (, )));

static void axes_done(const void *data) {
    static const int16_t center[AXES];

    centered = memcmp(data, center, sizeof(center)) == 0;
    if (!centered) {
        hid_device_send_after(&space_mouse, SEND_EVERY);
    }
}

void thirzy_space_mouse_buttons(uint16_t changed, bool pressed) {
    K_SPINLOCK(&lock) { buttons = pressed ? buttons | changed : buttons & ~changed; }
    hid_device_send(&space_mouse);
}

static void on_input(struct input_event *event, void *user_data) {
    int source = POINTER_TO_INT(user_data);

    if (event->type != INPUT_EV_ABS) {
        return;
    }
    for (int axis = 0; axis < AXES; axis++) {
        if (axis_codes[axis] == event->code) {
            K_SPINLOCK(&lock) { pushed[source][axis] = event->value; }
        }
    }
    /* Starts it. After that, axes_done keeps the pace */
    if (event->sync && centered) {
        hid_device_send(&space_mouse);
    }
}

#define LISTEN(node, prop, i)                                                                      \
    INPUT_CALLBACK_DEFINE_NAMED(DEVICE_DT_GET(DT_PHANDLE_BY_IDX(node, prop, i)), on_input,         \
                                INT_TO_POINTER(i), thirzy_space_mouse_##i);

DT_INST_FOREACH_PROP_ELEM(0, inputs, LISTEN)

/* The computer has had time to read the keyboard */
static bool settled;

static void update(void) {
    bool show = settled && thirzy_key_lists_view(zmk_keymap_layer_state());

    if (show && !space_mouse.present) {
        /* The computer will see a new device, which hasn't sent anything */
        battery_sent = 0;
        buttons_sent = 0;
    }
    hid_device_show(&space_mouse, show);
}

static void settle_work_handler(struct k_work *work) {
    settled = true;
    update();
}

static K_WORK_DELAYABLE_DEFINE(settle_work, settle_work_handler);

static bool is_other_half(struct bt_conn *conn) {
    struct bt_conn_info info;

    return !bt_conn_get_info(conn, &info) && info.role == BT_CONN_ROLE_CENTRAL;
}

static void on_connected(struct bt_conn *conn, uint8_t err) {
    if (err || is_other_half(conn)) {
        return;
    }
    settled = false;
    hid_device_hide_now(&space_mouse);
    k_work_reschedule(&settle_work, SETTLE);
}

static void on_disconnected(struct bt_conn *conn, uint8_t reason) {
    if (!is_other_half(conn)) {
        /* So that it's gone before the computer comes back */
        hid_device_hide_now(&space_mouse);
        return;
    }
    /* Let go of the other half's axes, it can't do that anymore */
    K_SPINLOCK(&lock) {
        for (int i = 0; i < ARRAY_SIZE(pushed); i++) {
            if (from_split[i]) {
                memset(pushed[i], 0, sizeof(pushed[i]));
            }
        }
    }
}

BT_CONN_CB_DEFINE(thirzy_space_mouse_conn) = {
    .connected = on_connected,
    .disconnected = on_disconnected,
};

static int on_layers_changed(const zmk_event_t *eh) {
    update();
    return ZMK_EV_EVENT_BUBBLE;
}

ZMK_LISTENER(thirzy_space_mouse, on_layers_changed);
ZMK_SUBSCRIPTION(thirzy_space_mouse, zmk_layer_state_changed);
