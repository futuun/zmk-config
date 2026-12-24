/*
 * &ax: moves the cursor, scrolls or moves a 3D view, faster the deeper the key
 * is pressed (src/analog_mouse.c). Runs on the half the key is on, where its
 * depth is known.
 *
 * SPDX-License-Identifier: MIT
 */

#define DT_DRV_COMPAT thirzy_behavior_analog_axis

#include <zephyr/device.h>
#include <zephyr/input/input.h>
#include <zephyr/sys/util.h>

#include <drivers/behavior.h>
#include <dt-bindings/thirzy/axis.h>
#include <zmk/behavior.h>

#include <thirzy/analog_mouse.h>

#include "key_lists.h"

struct behavior_analog_axis_config {
    const struct device *mouse;
    const struct device *view;
};

/* In the order of the directions' bits. The 3D ones are as the Fusion plugin has them */
static const struct {
    bool view;
    uint16_t code;
} axes[] = {
    {false, INPUT_REL_X}, {false, INPUT_REL_Y}, {false, INPUT_REL_HWHEEL}, {false, INPUT_REL_WHEEL},
    {true, INPUT_REL_RZ}, {true, INPUT_REL_RX}, /* orbit */
    {true, INPUT_REL_X},  {true, INPUT_REL_Z},  /* pan */
    {true, INPUT_REL_Y},                        /* zoom */
    {true, INPUT_REL_RY},                       /* roll */
};

BUILD_ASSERT(2 * ARRAY_SIZE(axes) == AXIS_DIRECTIONS);

static int on_pressed(struct zmk_behavior_binding *binding,
                      struct zmk_behavior_binding_event event) {
    const struct behavior_analog_axis_config *cfg =
        zmk_behavior_get_binding(binding->behavior_dev)->config;
    int speed = thirzy_key_lists_mouse_speed(event.position);

    for (int i = 0; i < ARRAY_SIZE(axes); i++) {
        int direction = IS_BIT_SET(binding->param1, 2 * i + 1) - IS_BIT_SET(binding->param1, 2 * i);

        if (direction) {
            thirzy_analog_mouse_press(axes[i].view ? cfg->view : cfg->mouse, event.position,
                                      axes[i].code, direction * speed);
        }
    }
    return ZMK_BEHAVIOR_OPAQUE;
}

static int on_released(struct zmk_behavior_binding *binding,
                       struct zmk_behavior_binding_event event) {
    const struct behavior_analog_axis_config *cfg =
        zmk_behavior_get_binding(binding->behavior_dev)->config;

    thirzy_analog_mouse_release(cfg->mouse, event.position);
    thirzy_analog_mouse_release(cfg->view, event.position);
    return ZMK_BEHAVIOR_OPAQUE;
}

static const struct behavior_driver_api behavior_analog_axis_api = {
    .binding_pressed = on_pressed,
    .binding_released = on_released,
    .locality = BEHAVIOR_LOCALITY_EVENT_SOURCE,
};

#define ANALOG_AXIS_INST(n)                                                                        \
    static const struct behavior_analog_axis_config behavior_analog_axis_config_##n = {            \
        .mouse = DEVICE_DT_GET(DT_INST_PHANDLE(n, mouse)),                                         \
        .view = DEVICE_DT_GET(DT_INST_PHANDLE(n, view)),                                           \
    };                                                                                             \
    BEHAVIOR_DT_INST_DEFINE(n, NULL, NULL, NULL, &behavior_analog_axis_config_##n, POST_KERNEL,    \
                            CONFIG_KERNEL_INIT_PRIORITY_DEFAULT, &behavior_analog_axis_api);

DT_INST_FOREACH_STATUS_OKAY(ANALOG_AXIS_INST)
