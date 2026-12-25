/*
 * &ax: moves the cursor, scrolls or moves a 3D view, faster the deeper the key
 * is pressed (src/analog_mouse.c), or holds a gamepad's stick as far as the key
 * is down (src/analog_stick.c). Runs on the half the key is on, where its depth
 * is known.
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
#include <thirzy/analog_stick.h>

#include "key_lists.h"

struct behavior_analog_axis_config {
    const struct device *mouse;
    const struct device *view;
    const struct device *stick;
};

/* In the order of their bits. The 3D ones are as the Fusion plugin has them */
static const struct {
    uint8_t code;
    int8_t sign;
} directions[] = {
    {INPUT_REL_X, -1},     {INPUT_REL_X, 1},      {INPUT_REL_Y, -1},     {INPUT_REL_Y, 1},
    {INPUT_REL_HWHEEL, -1}, {INPUT_REL_HWHEEL, 1}, {INPUT_REL_WHEEL, -1}, {INPUT_REL_WHEEL, 1},
    /* Orbit, pan, zoom, roll */
    {INPUT_REL_RZ, -1},    {INPUT_REL_RZ, 1},     {INPUT_REL_RX, -1},    {INPUT_REL_RX, 1},
    {INPUT_REL_X, -1},     {INPUT_REL_X, 1},      {INPUT_REL_Z, -1},     {INPUT_REL_Z, 1},
    {INPUT_REL_Y, -1},     {INPUT_REL_Y, 1},      {INPUT_REL_RY, -1},    {INPUT_REL_RY, 1},
    /* Left stick, right stick, triggers */
    {INPUT_ABS_X, -1},     {INPUT_ABS_X, 1},      {INPUT_ABS_Y, -1},     {INPUT_ABS_Y, 1},
    {INPUT_ABS_Z, -1},     {INPUT_ABS_Z, 1},      {INPUT_ABS_RZ, -1},    {INPUT_ABS_RZ, 1},
    {INPUT_ABS_BRAKE, 1},  {INPUT_ABS_GAS, 1},
};

BUILD_ASSERT((AXIS_MOUSE | AXIS_VIEW | AXIS_GAMEPAD) == BIT_MASK(ARRAY_SIZE(directions)));

static int on_pressed(struct zmk_behavior_binding *binding,
                      struct zmk_behavior_binding_event event) {
    const struct behavior_analog_axis_config *cfg =
        zmk_behavior_get_binding(binding->behavior_dev)->config;
    int speed = thirzy_key_lists_mouse_speed(event.position);

    for (int i = 0; i < ARRAY_SIZE(directions); i++) {
        if (!IS_BIT_SET(binding->param1, i)) {
            continue;
        }
        if (BIT(i) & AXIS_GAMEPAD) {
            thirzy_analog_stick_press(cfg->stick, event.position, directions[i].code,
                                      directions[i].sign);
        } else {
            thirzy_analog_mouse_press(BIT(i) & AXIS_VIEW ? cfg->view : cfg->mouse, event.position,
                                      directions[i].code, directions[i].sign * speed);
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
    thirzy_analog_stick_release(cfg->stick, event.position);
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
        .stick = DEVICE_DT_GET(DT_INST_PHANDLE(n, stick)),                                         \
    };                                                                                             \
    BEHAVIOR_DT_INST_DEFINE(n, NULL, NULL, NULL, &behavior_analog_axis_config_##n, POST_KERNEL,    \
                            CONFIG_KERNEL_INIT_PRIORITY_DEFAULT, &behavior_analog_axis_api);

DT_INST_FOREACH_STATUS_OKAY(ANALOG_AXIS_INST)
