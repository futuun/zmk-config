/*
 * &bp: presses a button of the gamepad (src/gamepad.c) or the 3D mouse
 * (src/space_mouse.c).
 *
 * SPDX-License-Identifier: MIT
 */

#define DT_DRV_COMPAT thirzy_behavior_button_press

#include <zephyr/device.h>
#include <zephyr/sys/util.h>

#include <drivers/behavior.h>
#include <zmk/behavior.h>

#include <dt-bindings/thirzy/axis.h>
#include <thirzy/gamepad.h>
#include <thirzy/space_mouse.h>

static void set_buttons(uint32_t buttons, bool pressed) {
    if (IS_ENABLED(CONFIG_THIRZY_GAMEPAD) && (buttons & BUTTONS_GAMEPAD)) {
        thirzy_gamepad_buttons(buttons & BUTTONS_GAMEPAD, pressed);
    }
    if (IS_ENABLED(CONFIG_THIRZY_SPACE_MOUSE) && (buttons & BUTTONS_VIEW)) {
        thirzy_space_mouse_buttons(FIELD_GET(BUTTONS_VIEW, buttons), pressed);
    }
}

static int on_pressed(struct zmk_behavior_binding *binding,
                      struct zmk_behavior_binding_event event) {
    set_buttons(binding->param1, true);
    return ZMK_BEHAVIOR_OPAQUE;
}

static int on_released(struct zmk_behavior_binding *binding,
                       struct zmk_behavior_binding_event event) {
    set_buttons(binding->param1, false);
    return ZMK_BEHAVIOR_OPAQUE;
}

static const struct behavior_driver_api behavior_button_press_api = {
    .binding_pressed = on_pressed,
    .binding_released = on_released,
};

BEHAVIOR_DT_INST_DEFINE(0, NULL, NULL, NULL, NULL, POST_KERNEL,
                        CONFIG_KERNEL_INIT_PRIORITY_DEFAULT, &behavior_button_press_api);
