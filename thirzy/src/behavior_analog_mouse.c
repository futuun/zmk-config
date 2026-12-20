/*
 * &amv / &asc: cursor movement and scrolling whose speed follows key depth
 * (src/analog_mouse.c). Runs on the half the key is on, where its depth is
 * known. On the half with the keymap, it also makes the keys bound to it on
 * the active layers press at its own actuation-percent.
 *
 * SPDX-License-Identifier: MIT
 */

#define DT_DRV_COMPAT thirzy_behavior_analog_mouse

#include <zephyr/device.h>
#include <zephyr/init.h>

#include <drivers/behavior.h>
#include <dt-bindings/zmk/pointing.h>
#include <zmk/behavior.h>
#include <zmk/event_manager.h>
#include <zmk/events/layer_state_changed.h>
#include <zmk/keymap.h>
#include <zmk/matrix.h>

#include <thirzy/analog_mouse.h>
#include <thirzy/hall_matrix.h>

struct behavior_analog_mouse_config {
    uint16_t x_code;
    uint16_t y_code;
    uint8_t actuation_percent;
};

static int on_pressed(struct zmk_behavior_binding *binding,
                      struct zmk_behavior_binding_event event) {
    const struct device *dev = zmk_behavior_get_binding(binding->behavior_dev);
    const struct behavior_analog_mouse_config *cfg = dev->config;

    thirzy_analog_mouse_press(event.position, cfg->x_code, cfg->y_code,
                              MOVE_X_DECODE(binding->param1), MOVE_Y_DECODE(binding->param1));
    return ZMK_BEHAVIOR_OPAQUE;
}

static int on_released(struct zmk_behavior_binding *binding,
                       struct zmk_behavior_binding_event event) {
    thirzy_analog_mouse_release(event.position);
    return ZMK_BEHAVIOR_OPAQUE;
}

static const struct behavior_driver_api behavior_analog_mouse_api = {
    .binding_pressed = on_pressed,
    .binding_released = on_released,
    .locality = BEHAVIOR_LOCALITY_EVENT_SOURCE,
};

#define ANALOG_MOUSE_INST(n)                                                                       \
    static const struct behavior_analog_mouse_config behavior_analog_mouse_config_##n = {          \
        .x_code = DT_INST_PROP(n, x_input_code),                                                   \
        .y_code = DT_INST_PROP(n, y_input_code),                                                   \
        .actuation_percent = DT_INST_PROP(n, actuation_percent),                                   \
    };                                                                                             \
    BEHAVIOR_DT_INST_DEFINE(n, NULL, NULL, NULL, &behavior_analog_mouse_config_##n, POST_KERNEL,   \
                            CONFIG_KERNEL_INIT_PRIORITY_DEFAULT, &behavior_analog_mouse_api);

DT_INST_FOREACH_STATUS_OKAY(ANALOG_MOUSE_INST)

/* The keymap and its layers live on the central only */
#if !IS_ENABLED(CONFIG_ZMK_SPLIT) || IS_ENABLED(CONFIG_ZMK_SPLIT_ROLE_CENTRAL)

#if DT_HAS_COMPAT_STATUS_OKAY(zmk_behavior_transparent)
#define TRANSPARENT DEVICE_DT_GET(DT_COMPAT_GET_ANY_STATUS_OKAY(zmk_behavior_transparent))
#else
#define TRANSPARENT NULL
#endif

/*
 * The actuation of the key at a position if it's bound to &amv/&asc on the
 * active layers, else -1. Walks the layers like ZMK's keymap: the highest
 * active one first, through &trans, down to the default layer.
 */
static int mouse_actuation(uint32_t position) {
    for (int index = ZMK_KEYMAP_LAYERS_LEN - 1; index >= 0; index--) {
        zmk_keymap_layer_id_t layer = zmk_keymap_layer_index_to_id(index);

        if (layer == ZMK_KEYMAP_LAYER_ID_INVAL || !zmk_keymap_layer_active(layer)) {
            continue;
        }

        const struct zmk_behavior_binding *binding =
            zmk_keymap_get_layer_binding_at_idx(layer, position);
        const struct device *dev =
            binding ? zmk_behavior_get_binding(binding->behavior_dev) : NULL;

        if (dev != NULL && dev == TRANSPARENT && layer != zmk_keymap_layer_default()) {
            continue;
        }
        if (dev == NULL || dev->api != &behavior_analog_mouse_api) {
            return -1;
        }
        return ((const struct behavior_analog_mouse_config *)dev->config)->actuation_percent;
    }
    return -1;
}

static void update_actuation(void) {
    for (uint32_t position = 0; position < ZMK_KEYMAP_LEN; position++) {
        thirzy_hall_matrix_set_actuation(position, mouse_actuation(position));
    }
}

static int on_layer_state_changed(const zmk_event_t *eh) {
    update_actuation();
    return ZMK_EV_EVENT_BUBBLE;
}

ZMK_LISTENER(thirzy_mouse_layers, on_layer_state_changed);
ZMK_SUBSCRIPTION(thirzy_mouse_layers, zmk_layer_state_changed);

static int actuation_init(void) {
    update_actuation();
    return 0;
}

SYS_INIT(actuation_init, APPLICATION, CONFIG_APPLICATION_INIT_PRIORITY);

#endif
