/*
 * &aspd: while held, the analog mouse (cursor and scrolling) goes at its
 * parameter, in percent of its speed. Runs on the central, where the
 * analog mouse sends movement from, so the key can sit on either half.
 *
 * SPDX-License-Identifier: MIT
 */

#define DT_DRV_COMPAT thirzy_behavior_analog_speed

#include <zephyr/device.h>

#include <drivers/behavior.h>
#include <zmk/behavior.h>

#include <thirzy/analog_mouse.h>

static int on_pressed(struct zmk_behavior_binding *binding,
                      struct zmk_behavior_binding_event event) {
    thirzy_analog_mouse_speed_press(event.position, binding->param1);
    return ZMK_BEHAVIOR_OPAQUE;
}

static int on_released(struct zmk_behavior_binding *binding,
                       struct zmk_behavior_binding_event event) {
    thirzy_analog_mouse_speed_release(event.position);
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
