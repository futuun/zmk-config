/*
 * Battery of each half as a bar along its edge of the screen, filling from
 * the bottom. While the half is on USB power, the bar steps up from its
 * level to full and starts over, like old phones did while charging.
 * Fed by half_power.c on the halves through their input splits.
 *
 * A disconnected half has no level to show, so its bar is hidden.
 *
 * Levels read high while charging: they are estimated from the battery
 * voltage, which the charger pushes up.
 *
 * SPDX-License-Identifier: MIT
 */

#include <zephyr/kernel.h>
#include <zephyr/device.h>
#include <zephyr/input/input.h>

#include <zmk/display.h>

#include "../half_power.h"
#include "widgets.h"

// Disconnects show up right away, this is for a half that stays connected but
// stopped reporting
#define STALE_MS (3 * HALF_POWER_RESEND_MS)
#define REFRESH_PERIOD K_SECONDS(10)

#define BAR_W 3
#define BAR_H 64

// Charging animation: one segment per step, then a pause at full
#define CHARGE_SEGMENT_H 8
#define CHARGE_STEP_MS 300
#define CHARGE_FULL_MS 600

// Nothing shown yet / half not reporting
#define SHOWN_NONE -1
#define SHOWN_GONE -2

struct half {
    lv_align_t align;
    uint8_t reg; // Of its input split
    // Written by the input and Bluetooth threads, read by the display thread
    int32_t value;
    int64_t seen_at;
    bool seen;
    // Display thread only
    int32_t shown;
    int32_t fill_h;
    lv_obj_t *bar;
};

static struct half halves[] = {
    {.align = LV_ALIGN_BOTTOM_LEFT,
     .reg = DT_REG_ADDR(DT_NODELABEL(left_split)),
     .shown = SHOWN_NONE},
    {.align = LV_ALIGN_BOTTOM_RIGHT,
     .reg = DT_REG_ADDR(DT_NODELABEL(right_split)),
     .shown = SHOWN_NONE},
};

static struct k_spinlock lock;

static void refresh(struct k_work *work);
static K_WORK_DELAYABLE_DEFINE(refresh_work, refresh);

static void charge_anim_cb(void *var, int32_t step) {
    struct half *half = var;
    lv_obj_set_height(half->bar, MIN(BAR_H, half->fill_h + step * CHARGE_SEGMENT_H));
}

static void start_charge_anim(struct half *half) {
    int32_t steps = DIV_ROUND_UP(BAR_H - half->fill_h, CHARGE_SEGMENT_H);
    if (steps == 0) {
        return; // Already full
    }

    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, half);
    lv_anim_set_exec_cb(&a, charge_anim_cb);
    // Step 0 shows the level, the last step (full) is held during the pause
    lv_anim_set_values(&a, 0, steps);
    lv_anim_set_duration(&a, steps * CHARGE_STEP_MS);
    lv_anim_set_repeat_delay(&a, CHARGE_FULL_MS);
    lv_anim_set_repeat_count(&a, LV_ANIM_REPEAT_INFINITE);
    lv_anim_start(&a);
}

static void show(struct half *half, int32_t value) {
    if (value == half->shown) {
        return;
    }
    half->shown = value;

    lv_anim_delete(half, charge_anim_cb);

    if (value == SHOWN_GONE) {
        lv_obj_add_flag(half->bar, LV_OBJ_FLAG_HIDDEN);
        return;
    }

    // At least a pixel, so a nearly empty half still shows it's there
    uint8_t level = MIN(HALF_POWER_LEVEL(value), 100);
    half->fill_h = MAX(1, DIV_ROUND_CLOSEST(level * BAR_H, 100));
    lv_obj_set_height(half->bar, half->fill_h);
    lv_obj_clear_flag(half->bar, LV_OBJ_FLAG_HIDDEN);

    if (value & HALF_POWER_USB) {
        start_charge_anim(half);
    }
}

// Runs on the display work queue, also periodically to catch halves going quiet
static void refresh(struct k_work *work) {
    int64_t now = k_uptime_get();

    for (size_t i = 0; i < ARRAY_SIZE(halves); i++) {
        struct half *half = &halves[i];
        int32_t value = SHOWN_GONE;

        K_SPINLOCK(&lock) {
            if (half->seen && now - half->seen_at <= STALE_MS) {
                value = half->value;
            }
        }
        show(half, value);
    }

    k_work_reschedule_for_queue(zmk_display_work_q(), &refresh_work, REFRESH_PERIOD);
}

static void refresh_soon(void) {
    if (zmk_display_is_initialized()) {
        k_work_reschedule_for_queue(zmk_display_work_q(), &refresh_work, K_NO_WAIT);
    }
}

// The right half's split also carries the trackpoint, hence the type check
static void on_report(struct input_event *evt, void *user_data) {
    struct half *half = user_data;

    if (evt->type != HALF_POWER_EV_TYPE || evt->code != HALF_POWER_EV_CODE) {
        return;
    }

    K_SPINLOCK(&lock) {
        half->value = evt->value;
        half->seen_at = k_uptime_get();
        half->seen = true;
    }

    refresh_soon();
}

INPUT_CALLBACK_DEFINE_NAMED(DEVICE_DT_GET(DT_NODELABEL(left_split)), on_report, &halves[0],
                            left_power_report);
INPUT_CALLBACK_DEFINE_NAMED(DEVICE_DT_GET(DT_NODELABEL(right_split)), on_report, &halves[1],
                            right_power_report);

// ZMK raises no event on the central when a half disconnects, and a Bluetooth
// connection callback couldn't tell which half it was. This is the one call
// that names it, see CMakeLists.txt.
int __real_zmk_input_split_peripheral_disconnected(uint8_t reg);

int __wrap_zmk_input_split_peripheral_disconnected(uint8_t reg) {
    for (size_t i = 0; i < ARRAY_SIZE(halves); i++) {
        if (halves[i].reg == reg) {
            K_SPINLOCK(&lock) {
                halves[i].seen = false;
            }
            refresh_soon();
        }
    }

    return __real_zmk_input_split_peripheral_disconnected(reg);
}

void halves_battery_init(lv_obj_t *parent) {
    for (size_t i = 0; i < ARRAY_SIZE(halves); i++) {
        struct half *half = &halves[i];

        // Black is lit, see the screen style
        half->bar = lv_obj_create(parent);
        lv_obj_remove_style_all(half->bar);
        lv_obj_set_style_bg_color(half->bar, lv_color_black(), LV_PART_MAIN);
        lv_obj_set_style_bg_opa(half->bar, LV_OPA_COVER, LV_PART_MAIN);
        lv_obj_set_size(half->bar, BAR_W, 0);
        lv_obj_align(half->bar, half->align, 0, 0);
        lv_obj_add_flag(half->bar, LV_OBJ_FLAG_HIDDEN);
    }

    refresh(NULL);
}
