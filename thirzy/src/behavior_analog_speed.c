/*
 * &spd: while held, the mouse, scrolling and key repeat go at its parameter,
 * in percent of their speed. Runs on both halves, since movement is worked out on
 * the half its key is on.
 *
 * SPDX-License-Identifier: MIT
 */

#define DT_DRV_COMPAT thirzy_behavior_analog_speed

#include <string.h>

#include <zephyr/device.h>
#include <zephyr/kernel.h>
#include <zephyr/spinlock.h>

#include <drivers/behavior.h>
#include <zmk/behavior.h>
#include <zmk/event_manager.h>
#include <zmk/events/split_peripheral_status_changed.h>

#include <thirzy/analog_speed.h>

#define MAX_SPEED_KEYS 4

struct speed_key {
    uint32_t position;
    uint16_t percent;
};

static struct k_spinlock lock;
/* In the order they went down: the last one sets the speed */
static struct speed_key speed_keys[MAX_SPEED_KEYS];
static int speed_count;

int thirzy_analog_speed_percent(void) {
    int percent = 100;

    K_SPINLOCK(&lock) {
        if (speed_count) {
            percent = speed_keys[speed_count - 1].percent;
        }
    }
    return percent;
}

static int on_pressed(struct zmk_behavior_binding *binding,
                      struct zmk_behavior_binding_event event) {
    K_SPINLOCK(&lock) {
        if (speed_count < MAX_SPEED_KEYS) {
            speed_keys[speed_count++] = (struct speed_key){event.position, binding->param1};
        }
    }
    return ZMK_BEHAVIOR_OPAQUE;
}

static int on_released(struct zmk_behavior_binding *binding,
                       struct zmk_behavior_binding_event event) {
    K_SPINLOCK(&lock) {
        for (int i = 0; i < speed_count; i++) {
            if (speed_keys[i].position == event.position) {
                memmove(&speed_keys[i], &speed_keys[i + 1],
                        (speed_count - i - 1) * sizeof(speed_keys[0]));
                speed_count--;
                break;
            }
        }
    }
    return ZMK_BEHAVIOR_OPAQUE;
}

static const struct behavior_driver_api behavior_analog_speed_api = {
    .binding_pressed = on_pressed,
    .binding_released = on_released,
    .locality = BEHAVIOR_LOCALITY_GLOBAL,
};

#define ANALOG_SPEED_INST(n)                                                                       \
    BEHAVIOR_DT_INST_DEFINE(n, NULL, NULL, NULL, NULL, POST_KERNEL,                                \
                            CONFIG_KERNEL_INIT_PRIORITY_DEFAULT, &behavior_analog_speed_api);

DT_INST_FOREACH_STATUS_OKAY(ANALOG_SPEED_INST)

#if IS_ENABLED(CONFIG_ZMK_SPLIT) && !IS_ENABLED(CONFIG_ZMK_SPLIT_ROLE_CENTRAL)

/* The release of a held key can't get here without the link */
static int on_link_changed(const zmk_event_t *eh) {
    if (!as_zmk_split_peripheral_status_changed(eh)->connected) {
        K_SPINLOCK(&lock) { speed_count = 0; }
    }
    return ZMK_EV_EVENT_BUBBLE;
}

ZMK_LISTENER(thirzy_analog_speed, on_link_changed);
ZMK_SUBSCRIPTION(thirzy_analog_speed, zmk_split_peripheral_status_changed);

#endif
