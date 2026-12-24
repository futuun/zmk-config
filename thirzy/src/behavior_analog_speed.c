/*
 * &aspd: while held, the mouse, scrolling and key repeat go at its parameter,
 * in percent of their speed. Runs on the central, where all of them do, so the
 * key can sit on either half.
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
};

#define ANALOG_SPEED_INST(n)                                                                       \
    BEHAVIOR_DT_INST_DEFINE(n, NULL, NULL, NULL, NULL, POST_KERNEL,                                \
                            CONFIG_KERNEL_INIT_PRIORITY_DEFAULT, &behavior_analog_speed_api);

DT_INST_FOREACH_STATUS_OKAY(ANALOG_SPEED_INST)
