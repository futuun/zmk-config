/*
 * &amv / &asc: cursor movement and scrolling whose speed follows key depth
 * (src/analog_mouse.c). Runs on the half the key is on, where its depth is
 * known.
 *
 * SPDX-License-Identifier: MIT
 */

#define DT_DRV_COMPAT thirzy_behavior_analog_mouse

#include <zephyr/device.h>

#include <drivers/behavior.h>
#include <dt-bindings/zmk/pointing.h>
#include <zmk/behavior.h>

#include <thirzy/analog_mouse.h>

#include "key_lists.h"

struct behavior_analog_mouse_config {
    const struct device *mouse;
    uint16_t x_code;
    uint16_t y_code;
};

/* The parameter only gives the direction */
static int direction(int16_t value) { return (value > 0) - (value < 0); }

static int on_pressed(struct zmk_behavior_binding *binding,
                      struct zmk_behavior_binding_event event) {
    const struct device *dev = zmk_behavior_get_binding(binding->behavior_dev);
    const struct behavior_analog_mouse_config *cfg = dev->config;

    int speed = thirzy_key_lists_mouse_speed(event.position);

    thirzy_analog_mouse_press(cfg->mouse, event.position, cfg->x_code, cfg->y_code,
                              speed * direction(MOVE_X_DECODE(binding->param1)),
                              speed * direction(MOVE_Y_DECODE(binding->param1)));
    return ZMK_BEHAVIOR_OPAQUE;
}

static int on_released(struct zmk_behavior_binding *binding,
                       struct zmk_behavior_binding_event event) {
    const struct behavior_analog_mouse_config *cfg =
        zmk_behavior_get_binding(binding->behavior_dev)->config;

    thirzy_analog_mouse_release(cfg->mouse, event.position);
    return ZMK_BEHAVIOR_OPAQUE;
}

static const struct behavior_driver_api behavior_analog_mouse_api = {
    .binding_pressed = on_pressed,
    .binding_released = on_released,
    .locality = BEHAVIOR_LOCALITY_EVENT_SOURCE,
};

#define ANALOG_MOUSE_INST(n)                                                                       \
    static const struct behavior_analog_mouse_config behavior_analog_mouse_config_##n = {          \
        .mouse = DEVICE_DT_GET(DT_INST_PHANDLE(n, analog_mouse)),                                  \
        .x_code = DT_INST_PROP(n, x_input_code),                                                   \
        .y_code = DT_INST_PROP(n, y_input_code),                                                   \
    };                                                                                             \
    BEHAVIOR_DT_INST_DEFINE(n, NULL, NULL, NULL, &behavior_analog_mouse_config_##n, POST_KERNEL,   \
                            CONFIG_KERNEL_INIT_PRIORITY_DEFAULT, &behavior_analog_mouse_api);

DT_INST_FOREACH_STATUS_OKAY(ANALOG_MOUSE_INST)
