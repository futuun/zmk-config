/*
 * &gkp and &jskp: press a button of the gamepad (src/gamepad.c) or the 3D mouse
 * (src/joystick.c).
 *
 * SPDX-License-Identifier: MIT
 */

#include <zephyr/device.h>
#include <zephyr/devicetree.h>

#include <drivers/behavior.h>
#include <zmk/behavior.h>

#include <thirzy/gamepad.h>
#include <thirzy/joystick.h>

#define BUTTON_BEHAVIOR(node, set_button)                                                          \
    static int DT_CAT(pressed_, node)(struct zmk_behavior_binding * binding,                       \
                                      struct zmk_behavior_binding_event event) {                   \
        set_button(binding->param1, true);                                                         \
        return ZMK_BEHAVIOR_OPAQUE;                                                                \
    }                                                                                              \
    static int DT_CAT(released_, node)(struct zmk_behavior_binding * binding,                      \
                                       struct zmk_behavior_binding_event event) {                  \
        set_button(binding->param1, false);                                                        \
        return ZMK_BEHAVIOR_OPAQUE;                                                                \
    }                                                                                              \
    static const struct behavior_driver_api DT_CAT(api_, node) = {                                 \
        .binding_pressed = DT_CAT(pressed_, node),                                                 \
        .binding_released = DT_CAT(released_, node),                                               \
    };                                                                                             \
    BEHAVIOR_DT_DEFINE(node, NULL, NULL, NULL, NULL, POST_KERNEL,                                  \
                       CONFIG_KERNEL_INIT_PRIORITY_DEFAULT, &DT_CAT(api_, node));

#if IS_ENABLED(CONFIG_THIRZY_GAMEPAD)
DT_FOREACH_STATUS_OKAY_VARGS(thirzy_behavior_gamepad_key_press, BUTTON_BEHAVIOR,
                             thirzy_gamepad_button)
#endif
#if IS_ENABLED(CONFIG_THIRZY_JOYSTICK)
DT_FOREACH_STATUS_OKAY_VARGS(thirzy_behavior_joystick_key_press, BUTTON_BEHAVIOR,
                             thirzy_joystick_button)
#endif
