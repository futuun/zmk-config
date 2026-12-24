/*
 * Settings per key and layer, from the lists in the keymap (thirzy,keymap).
 * Both halves have the lists built in, but only the central knows which
 * layers are active. It shares them through a behavior that runs on both
 * halves.
 *
 * SPDX-License-Identifier: MIT
 */

#define DT_DRV_COMPAT thirzy_behavior_layers

#include <zephyr/device.h>
#include <zephyr/init.h>
#include <zephyr/kernel.h>
#include <zephyr/sys/util.h>

#include <drivers/behavior.h>
#include <zmk/behavior.h>
#include <zmk/event_manager.h>
#include <zmk/events/layer_state_changed.h>
#include <zmk/events/split_peripheral_status_changed.h>
#include <zmk/keymap.h>
#include <zmk/matrix.h>

#include <dt-bindings/thirzy/keymap.h>
#include <thirzy/hall_matrix.h>

/* ZMK starts with only this one active, and never turns it off */
#define DEFAULT_LAYER BIT(0)

/* The left half gets the layers again this often, unless only the default one is active */
#define SHARE_AGAIN K_SECONDS(5)

#define CHECK_VALUE(layer, list, i, name)                                                          \
    BUILD_ASSERT(DT_PROP_BY_IDX(layer, list, i) < 100 ||                                           \
                     DT_PROP_BY_IDX(layer, list, i) == KEY_UNSET,                                  \
                 DT_NODE_PATH(layer) ": " name " at position " #i " is not _ or 0 to 99");

#define CHECK_LIST(layer, list, name)                                                              \
    IF_ENABLED(DT_NODE_HAS_PROP(layer, list),                                                      \
               (BUILD_ASSERT(DT_PROP_LEN(layer, list) == ZMK_KEYMAP_LEN,                           \
                             DT_NODE_PATH(layer) ": " name " needs one value per key");            \
                DT_FOREACH_PROP_ELEM_VARGS(layer, list, CHECK_VALUE, name)))

#define CHECK_LAYER(layer)                                                                         \
    CHECK_LIST(layer, actuation_percent, "actuation-percent")                                      \
    CHECK_LIST(layer, rapid_trigger_percent, "rapid-trigger-percent")                              \
    CHECK_LIST(layer, socd_pair, "socd-pair")

ZMK_KEYMAP_LAYERS_FOREACH(CHECK_LAYER)

/* A layer without the list sets no key */
#define LIST(layer, list) DT_PROP_OR(layer, list, {[0 ... ZMK_KEYMAP_LEN - 1] = KEY_UNSET})
#define ACTUATION(layer) LIST(layer, actuation_percent)
#define RAPID_TRIGGER(layer) LIST(layer, rapid_trigger_percent)
#define SOCD(layer) LIST(layer, socd_pair)

static const uint16_t actuation[ZMK_KEYMAP_LAYERS_LEN][ZMK_KEYMAP_LEN] = {
    ZMK_KEYMAP_LAYERS_FOREACH_SEP(ACTUATION, (, ))};
static const uint16_t rapid_trigger[ZMK_KEYMAP_LAYERS_LEN][ZMK_KEYMAP_LEN] = {
    ZMK_KEYMAP_LAYERS_FOREACH_SEP(RAPID_TRIGGER, (, ))};
static const uint16_t socd[ZMK_KEYMAP_LAYERS_LEN][ZMK_KEYMAP_LEN] = {
    ZMK_KEYMAP_LAYERS_FOREACH_SEP(SOCD, (, ))};

#define IS_TRANSPARENT(layer, list, i)                                                             \
    DT_NODE_HAS_COMPAT(DT_PHANDLE_BY_IDX(layer, list, i), zmk_behavior_transparent)

#define TRANSPARENT(layer) {DT_FOREACH_PROP_ELEM_SEP(layer, bindings, IS_TRANSPARENT, (, ))}

/* Keys bound to &trans */
static const bool transparent[ZMK_KEYMAP_LAYERS_LEN][ZMK_KEYMAP_LEN] = {
    ZMK_KEYMAP_LAYERS_FOREACH_SEP(TRANSPARENT, (, ))};

/*
 * A key's value with these layers active, or -1 for the default. Goes down the layers
 * like its binding does: a &trans key without a value takes the lower layer's.
 */
static int find_value(const uint16_t list[][ZMK_KEYMAP_LEN], uint32_t layers,
                           uint32_t position) {
    for (int layer = ZMK_KEYMAP_LAYERS_LEN - 1; layer >= 0; layer--) {
        if (!(layers & BIT(layer))) {
            continue;
        }
        if (list[layer][position] != KEY_UNSET || !transparent[layer][position]) {
            return list[layer][position] == KEY_UNSET ? -1 : list[layer][position];
        }
    }
    return -1;
}

static void use_layers(uint32_t layers) {
    for (uint32_t position = 0; position < ZMK_KEYMAP_LEN; position++) {
        thirzy_hall_matrix_set_actuation(position, find_value(actuation, layers, position));
        thirzy_hall_matrix_set_rapid_trigger(position, find_value(rapid_trigger, layers, position));
        thirzy_hall_matrix_set_socd_pair(position, find_value(socd, layers, position));
    }
}

static int on_pressed(struct zmk_behavior_binding *binding,
                      struct zmk_behavior_binding_event event) {
    use_layers(binding->param1);
    return ZMK_BEHAVIOR_OPAQUE;
}

static const struct behavior_driver_api behavior_layers_api = {
    .binding_pressed = on_pressed,
    .locality = BEHAVIOR_LOCALITY_GLOBAL,
};

BEHAVIOR_DT_INST_DEFINE(0, NULL, NULL, NULL, NULL, POST_KERNEL,
                        CONFIG_KERNEL_INIT_PRIORITY_DEFAULT, &behavior_layers_api);

static int key_lists_init(void) {
    use_layers(DEFAULT_LAYER);
    return 0;
}

SYS_INIT(key_lists_init, APPLICATION, CONFIG_APPLICATION_INIT_PRIORITY);

#if !IS_ENABLED(CONFIG_ZMK_SPLIT) || IS_ENABLED(CONFIG_ZMK_SPLIT_ROLE_CENTRAL)

static void share_layers(struct k_work *work);
static K_WORK_DELAYABLE_DEFINE(share_work, share_layers);

/*
 * Repeats, because the left half starts over with the default layer after a
 * restart or a lost link, and ZMK doesn't tell when it's back.
 */
static void share_layers(struct k_work *work) {
    struct zmk_behavior_binding binding = {
        .behavior_dev = DEVICE_DT_NAME(DT_DRV_INST(0)),
        .param1 = zmk_keymap_layer_state() | DEFAULT_LAYER,
    };
    struct zmk_behavior_binding_event event = {.timestamp = k_uptime_get()};

    zmk_behavior_invoke_binding(&binding, event, true);

    if (binding.param1 != DEFAULT_LAYER) {
        k_work_schedule(&share_work, SHARE_AGAIN);
    }
}

static int on_layers_changed(const zmk_event_t *eh) {
    k_work_reschedule(&share_work, K_NO_WAIT);
    return ZMK_EV_EVENT_BUBBLE;
}

ZMK_LISTENER(thirzy_key_lists, on_layers_changed);
ZMK_SUBSCRIPTION(thirzy_key_lists, zmk_layer_state_changed);

#else

static int on_link_changed(const zmk_event_t *eh) {
    if (!as_zmk_split_peripheral_status_changed(eh)->connected) {
        use_layers(DEFAULT_LAYER);
    }
    return ZMK_EV_EVENT_BUBBLE;
}

ZMK_LISTENER(thirzy_key_lists, on_link_changed);
ZMK_SUBSCRIPTION(thirzy_key_lists, zmk_split_peripheral_status_changed);

#endif
