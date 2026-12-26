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

#include <dt-bindings/thirzy/axis.h>
#include <dt-bindings/thirzy/keymap.h>
#include <dt-bindings/zmk/hid_usage.h>
#include <dt-bindings/zmk/hid_usage_pages.h>
#include <thirzy/hall_matrix.h>

#include "key_lists.h"

/* ZMK starts with only this one active, and never turns it off */
#define DEFAULT_LAYER BIT(0)

/* Has the defaults */
#define KSCAN DT_INST(0, thirzy_kscan_hall_matrix)

/* The left half gets the layers again this often, unless only the default one is active */
#define SHARE_AGAIN K_SECONDS(5)

#define CHECK_VALUE(layer, list, i, name)                                                          \
    BUILD_ASSERT(DT_PROP_BY_IDX(layer, list, i) < 100 ||                                           \
                     DT_PROP_BY_IDX(layer, list, i) == KEY_UNSET,                                  \
                 DT_NODE_PATH(layer) ": " name " at position " #i " is not _ or 0 to 99");

#define CHECK_LEN(layer, list, name)                                                               \
    IF_ENABLED(DT_NODE_HAS_PROP(layer, list),                                                      \
               (BUILD_ASSERT(DT_PROP_LEN(layer, list) == ZMK_KEYMAP_LEN,                           \
                             DT_NODE_PATH(layer) ": " name " needs one value per key");))

#define CHECK_LIST(layer, list, name)                                                              \
    CHECK_LEN(layer, list, name)                                                                   \
    IF_ENABLED(DT_NODE_HAS_PROP(layer, list),                                                      \
               (DT_FOREACH_PROP_ELEM_VARGS(layer, list, CHECK_VALUE, name)))

/* A key's own value in a list, or KEY_UNSET */
#define VALUE(layer, list, i)                                                                      \
    (COND_CODE_1(DT_NODE_HAS_PROP(layer, list), (DT_PROP_BY_IDX(layer, list, i)), (KEY_UNSET)))

#define BOUND_TO(layer, i, compat) (DT_NODE_HAS_COMPAT(DT_PHANDLE_BY_IDX(layer, bindings, i), compat))
#define IS_MOUSE(layer, i) BOUND_TO(layer, i, thirzy_behavior_analog_axis)
#define IS_HOLD_TAP(layer, i) BOUND_TO(layer, i, zmk_behavior_hold_tap)
#define PARAM(layer, i) DT_PHA_BY_IDX_OR(layer, bindings, i, param1, 0)
/* Sticks and triggers: they have no speed */
#define IS_STICK(layer, i) (IS_MOUSE(layer, i) && (PARAM(layer, i) & AXIS_GAMEPAD) != 0)
#define IS_BUTTON(layer, i) BOUND_TO(layer, i, thirzy_behavior_button_press)

/* Directions or buttons, and all of the same kind */
#define IS_WITHIN(param, mask) ((param) != 0 && ((param) & ~(mask)) == 0)
#define IS_DIRECTION(param)                                                                        \
    (IS_WITHIN(param, AXIS_MOUSE) || IS_WITHIN(param, AXIS_VIEW) || IS_WITHIN(param, AXIS_GAMEPAD))
#define IS_BUTTON_PARAM(param)                                                                     \
    (((param) & BUTTON) != 0 && (IS_WITHIN((param) & ~BUTTON, BUTTONS_GAMEPAD) ||                  \
                                 IS_WITHIN((param) & ~BUTTON, BUTTONS_VIEW)))

#define IS_MODIFIER(key)                                                                           \
    (ZMK_HID_USAGE_PAGE(key) == HID_USAGE_KEY &&                                                   \
     ZMK_HID_USAGE_ID(key) >= HID_USAGE_KEY_KEYBOARD_LEFTCONTROL &&                                \
     ZMK_HID_USAGE_ID(key) <= HID_USAGE_KEY_KEYBOARD_RIGHT_GUI)

/* Keys that type. The defaults leave the others alone: modifiers, mouse buttons, layers... */
#define IS_TYPING(layer, i)                                                                        \
    (IS_HOLD_TAP(layer, i) || BOUND_TO(layer, i, zmk_behavior_mod_morph) ||                        \
     BOUND_TO(layer, i, zmk_behavior_unicode) ||                                                   \
     (BOUND_TO(layer, i, zmk_behavior_key_press) &&                                                \
      ZMK_HID_USAGE_PAGE(PARAM(layer, i)) == HID_USAGE_KEY && !IS_MODIFIER(PARAM(layer, i))))

/* Keys that go along with a repeating key instead of stopping it, or KEY_UNSET for &trans */
#define GOES_ALONG_VALUE(layer, bindings, i)                                                       \
    (BOUND_TO(layer, i, zmk_behavior_transparent)                                                  \
         ? KEY_UNSET                                                                               \
         : (IS_MOUSE(layer, i) || BOUND_TO(layer, i, thirzy_behavior_analog_speed) ||              \
            BOUND_TO(layer, i, zmk_behavior_mouse_key_press) ||                                    \
            IS_BUTTON(layer, i) ||                                                                 \
            (BOUND_TO(layer, i, zmk_behavior_key_press) && IS_MODIFIER(PARAM(layer, i)))))

/* Repeats per second with the defaults filled in, or KEY_UNSET for &trans */
#define REPEAT_VALUE(layer, bindings, i)                                                           \
    (IS_MOUSE(layer, i)                                  ? 0                                       \
     : VALUE(layer, repeat_per_second, i) != KEY_UNSET   ? VALUE(layer, repeat_per_second, i)      \
     : BOUND_TO(layer, i, zmk_behavior_transparent)      ? KEY_UNSET                               \
     : IS_TYPING(layer, i) ? DT_PROP(KSCAN, default_repeat_per_second)                             \
                           : 0)

/* Buttons repeat in their own way, or KEY_UNSET for &trans */
#define TURBO_VALUE(layer, bindings, i)                                                            \
    (BOUND_TO(layer, i, zmk_behavior_transparent) ? KEY_UNSET : IS_BUTTON(layer, i))

/* A hold-tap can only repeat its tap: a repeat would let go of a held modifier */
#define AFTER_TAP_VALUE(layer, bindings, i)                                                        \
    (VALUE(layer, repeat_after_tap, i) != KEY_UNSET ? VALUE(layer, repeat_after_tap, i)            \
     : BOUND_TO(layer, i, zmk_behavior_transparent) ? KEY_UNSET                                    \
     : IS_HOLD_TAP(layer, i) ? 1                                                                   \
     : IS_BUTTON(layer, i)   ? 0                                                                   \
                             : DT_PROP(KSCAN, default_repeat_after_tap))

#define CHECK_REPEAT(layer, bindings, i)                                                           \
    BUILD_ASSERT(!IS_MOUSE(layer, i) || IS_DIRECTION(PARAM(layer, i)),                             \
                 DT_NODE_PATH(layer) ": &ax at position " #i                                       \
                                     " needs a direction from dt-bindings/thirzy/axis.h");         \
    BUILD_ASSERT(!IS_BUTTON(layer, i) || IS_BUTTON_PARAM(PARAM(layer, i)),                         \
                 DT_NODE_PATH(layer) ": &bp at position " #i                                       \
                                     " needs a button from dt-bindings/thirzy/axis.h");            \
    BUILD_ASSERT(!IS_STICK(layer, i) || VALUE(layer, repeat_per_second, i) == KEY_UNSET,           \
                 DT_NODE_PATH(layer) ": the stick or trigger at position " #i                      \
                                     " has no repeat-per-second, use _");                          \
    BUILD_ASSERT(!IS_MOUSE(layer, i) || IS_STICK(layer, i) ||                                      \
                     (VALUE(layer, repeat_per_second, i) > 0 &&                                    \
                      VALUE(layer, repeat_per_second, i) <= INT16_MAX),                            \
                 DT_NODE_PATH(layer) ": the mouse key at position " #i                             \
                                     " needs a repeat-per-second of 1 to 32767");                  \
    BUILD_ASSERT(IS_MOUSE(layer, i) || VALUE(layer, repeat_per_second, i) < 100 ||                 \
                     VALUE(layer, repeat_per_second, i) == KEY_UNSET,                              \
                 DT_NODE_PATH(layer) ": repeat-per-second at position " #i                         \
                                     " is not _ or 0 to 99");                                      \
    BUILD_ASSERT(!IS_HOLD_TAP(layer, i) || REPEAT_VALUE(layer, bindings, i) == 0 ||                \
                     (AFTER_TAP_VALUE(layer, bindings, i) != 0 &&                                  \
                      DT_PROP(KSCAN, repeat_tap_ms) <=                                             \
                          DT_PROP_OR(DT_PHANDLE_BY_IDX(layer, bindings, i), quick_tap_ms, 0)),     \
                 DT_NODE_PATH(layer) ": the hold-tap at position " #i " can only repeat after a "  \
                                     "tap, with a quick-tap-ms of at least repeat-tap-ms");

#define CHECK_LAYER(layer)                                                                         \
    CHECK_LIST(layer, actuation_percent, "actuation-percent")                                      \
    CHECK_LIST(layer, rapid_trigger_percent, "rapid-trigger-percent")                              \
    CHECK_LIST(layer, rapid_trigger_always, "rapid-trigger-always")                                \
    CHECK_LIST(layer, socd_pair, "socd-pair")                                                      \
    CHECK_LEN(layer, repeat_per_second, "repeat-per-second")                                       \
    CHECK_LIST(layer, repeat_after_tap, "repeat-after-tap")                                        \
    DT_FOREACH_PROP_ELEM(layer, bindings, CHECK_REPEAT)

ZMK_KEYMAP_LAYERS_FOREACH(CHECK_LAYER)

/* A layer without the list sets no key */
#define LIST(layer, list) DT_PROP_OR(layer, list, {[0 ... ZMK_KEYMAP_LEN - 1] = KEY_UNSET})
#define ACTUATION(layer) LIST(layer, actuation_percent)
#define RAPID_TRIGGER(layer) LIST(layer, rapid_trigger_percent)
#define RAPID_ALWAYS(layer) LIST(layer, rapid_trigger_always)
#define SOCD(layer) LIST(layer, socd_pair)
#define PER_SECOND(layer) LIST(layer, repeat_per_second)

static const uint16_t actuation[ZMK_KEYMAP_LAYERS_LEN][ZMK_KEYMAP_LEN] = {
    ZMK_KEYMAP_LAYERS_FOREACH_SEP(ACTUATION, (, ))};
static const uint16_t rapid_trigger[ZMK_KEYMAP_LAYERS_LEN][ZMK_KEYMAP_LEN] = {
    ZMK_KEYMAP_LAYERS_FOREACH_SEP(RAPID_TRIGGER, (, ))};
static const uint16_t rapid_always[ZMK_KEYMAP_LAYERS_LEN][ZMK_KEYMAP_LEN] = {
    ZMK_KEYMAP_LAYERS_FOREACH_SEP(RAPID_ALWAYS, (, ))};
static const uint16_t socd[ZMK_KEYMAP_LAYERS_LEN][ZMK_KEYMAP_LEN] = {
    ZMK_KEYMAP_LAYERS_FOREACH_SEP(SOCD, (, ))};
static const uint16_t per_second[ZMK_KEYMAP_LAYERS_LEN][ZMK_KEYMAP_LEN] = {
    ZMK_KEYMAP_LAYERS_FOREACH_SEP(PER_SECOND, (, ))};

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

/* The ones in use on this half */
static uint32_t used_layers = DEFAULT_LAYER;

int thirzy_key_lists_mouse_speed(uint32_t position) {
    return MAX(find_value(per_second, used_layers, position), 0);
}

static void use_layers(uint32_t layers) {
    used_layers = layers;
    for (uint32_t position = 0; position < ZMK_KEYMAP_LEN; position++) {
        thirzy_hall_matrix_set_actuation(position, find_value(actuation, layers, position));
        thirzy_hall_matrix_set_rapid_trigger(position, find_value(rapid_trigger, layers, position));
        thirzy_hall_matrix_set_rapid_trigger_always(position,
                                                    find_value(rapid_always, layers, position));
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

#define REPEAT(layer) {DT_FOREACH_PROP_ELEM_SEP(layer, bindings, REPEAT_VALUE, (, ))}
#define AFTER_TAP(layer) {DT_FOREACH_PROP_ELEM_SEP(layer, bindings, AFTER_TAP_VALUE, (, ))}
#define GOES_ALONG(layer) {DT_FOREACH_PROP_ELEM_SEP(layer, bindings, GOES_ALONG_VALUE, (, ))}
#define TURBO(layer) {DT_FOREACH_PROP_ELEM_SEP(layer, bindings, TURBO_VALUE, (, ))}

static const uint16_t repeat[ZMK_KEYMAP_LAYERS_LEN][ZMK_KEYMAP_LEN] = {
    ZMK_KEYMAP_LAYERS_FOREACH_SEP(REPEAT, (, ))};
static const uint16_t repeat_after_tap[ZMK_KEYMAP_LAYERS_LEN][ZMK_KEYMAP_LEN] = {
    ZMK_KEYMAP_LAYERS_FOREACH_SEP(AFTER_TAP, (, ))};
static const uint16_t goes_along[ZMK_KEYMAP_LAYERS_LEN][ZMK_KEYMAP_LEN] = {
    ZMK_KEYMAP_LAYERS_FOREACH_SEP(GOES_ALONG, (, ))};
static const uint16_t turbo[ZMK_KEYMAP_LAYERS_LEN][ZMK_KEYMAP_LEN] = {
    ZMK_KEYMAP_LAYERS_FOREACH_SEP(TURBO, (, ))};

void thirzy_key_lists_repeat(uint32_t position, struct repeat_settings *settings) {
    uint32_t layers = zmk_keymap_layer_state() | DEFAULT_LAYER;

    *settings = (struct repeat_settings){
        .per_second = MAX(find_value(repeat, layers, position), 0),
        .after_tap = find_value(repeat_after_tap, layers, position) > 0,
        .goes_along = find_value(goes_along, layers, position) > 0,
        .turbo = find_value(turbo, layers, position) > 0,
    };
}

#define HAS_VIEW_KEY(layer, bindings, i)                                                           \
    ((IS_BUTTON(layer, i) && (PARAM(layer, i) & BUTTONS_VIEW) != 0) ||                             \
     (IS_MOUSE(layer, i) && (PARAM(layer, i) & AXIS_VIEW) != 0))
#define HAS_VIEW(layer) (DT_FOREACH_PROP_ELEM_SEP(layer, bindings, HAS_VIEW_KEY, (||)))

static const bool has_view[] = {ZMK_KEYMAP_LAYERS_FOREACH_SEP(HAS_VIEW, (, ))};

#define HAS_GAMEPAD_KEY(layer, bindings, i)                                                        \
    (IS_STICK(layer, i) || (IS_BUTTON(layer, i) && (PARAM(layer, i) & BUTTONS_GAMEPAD) != 0))
#define HAS_GAMEPAD(layer) (DT_FOREACH_PROP_ELEM_SEP(layer, bindings, HAS_GAMEPAD_KEY, (||)))

static const bool has_gamepad[] = {ZMK_KEYMAP_LAYERS_FOREACH_SEP(HAS_GAMEPAD, (, ))};

static bool any_layer(const bool has[ZMK_KEYMAP_LAYERS_LEN], uint32_t layers) {
    for (int layer = 0; layer < ZMK_KEYMAP_LAYERS_LEN; layer++) {
        if ((layers & BIT(layer)) && has[layer]) {
            return true;
        }
    }
    return false;
}

bool thirzy_key_lists_view(uint32_t layers) { return any_layer(has_view, layers); }

bool thirzy_key_lists_gamepad(uint32_t layers) { return any_layer(has_gamepad, layers); }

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
