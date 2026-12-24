/*
 * Key repeat: runs a held key's whole binding again and again, with the
 * modifiers held by then. Settings per key and layer come from the lists in
 * the keymap (key_lists.c). Runs on the central, where the keymap is.
 *
 * SPDX-License-Identifier: MIT
 */

#include <zephyr/kernel.h>

#include <zmk/event_manager.h>
#include <zmk/events/layer_state_changed.h>
#include <zmk/events/position_state_changed.h>
#include <zmk/hid.h>
#include <zmk/keymap.h>

#include <thirzy/analog_speed.h>
#include <thirzy/hall_matrix.h>

#include "key_lists.h"
#include "repeat_keys.h"

#define KSCAN DT_INST(0, thirzy_kscan_hall_matrix)

/* What ZMK still has to send: &uc's digits and macros go through it */
extern struct k_msgq zmk_behavior_queue_msgq;

static void run(uint32_t position, uint8_t source, bool pressed, int64_t timestamp) {
    zmk_keymap_position_state_changed(source, position, pressed, timestamp);
}

static uint8_t modifiers(void) { return zmk_hid_get_explicit_mods(); }

static bool busy(void) { return k_msgq_num_used_get(&zmk_behavior_queue_msgq) > 0; }

static struct repeat_keys repeat = {
    .delay_ms = DT_PROP(KSCAN, repeat_delay_ms),
    .tap_ms = DT_PROP(KSCAN, repeat_tap_ms),
    .run = run,
    .modifiers = modifiers,
    .depth = thirzy_hall_matrix_position_depth,
    .speed_percent = thirzy_analog_speed_percent,
    .busy = busy,
};

/* Keys that change the layer do so just before their own press gets here */
static int64_t layers_changed_at = INT64_MIN;

static void tick(struct k_work *work);
static K_WORK_DELAYABLE_DEFINE(tick_work, tick);

static void tick(struct k_work *work) {
    int64_t now = k_uptime_get();
    int next = repeat_keys_tick(&repeat, now);

    /* From now, not from after the repeat was sent: that takes a while too */
    if (next >= 0) {
        k_work_reschedule(&tick_work, K_TIMEOUT_ABS_MS(now + next));
    }
}

static int on_event(const zmk_event_t *eh) {
    int64_t now = k_uptime_get();
    const struct zmk_position_state_changed *ev = as_zmk_position_state_changed(eh);

    if (!ev) {
        layers_changed_at = now;
        repeat_keys_stop(&repeat);
        return ZMK_EV_EVENT_BUBBLE;
    }

    if (ev->state) {
        struct repeat_settings settings = {0};

        if (layers_changed_at != now) {
            thirzy_key_lists_repeat(ev->position, &settings);
        }
        repeat_keys_press(&repeat, ev->position, ev->source, &settings, ev->timestamp, now);
    } else {
        repeat_keys_release(&repeat, ev->position, ev->source, now);
    }
    k_work_reschedule(&tick_work, K_NO_WAIT);
    return ZMK_EV_EVENT_BUBBLE;
}

ZMK_LISTENER(thirzy_key_repeat, on_event);
ZMK_SUBSCRIPTION(thirzy_key_repeat, zmk_position_state_changed);
ZMK_SUBSCRIPTION(thirzy_key_repeat, zmk_layer_state_changed);
