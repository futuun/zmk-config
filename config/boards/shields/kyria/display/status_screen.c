/*
 * Dongle screen (128x64): half batteries as bars along the left and right
 * edges, layer name in the top half, modifiers in the bottom half. Style
 * after englmaxi/zmk-dongle-display.
 *
 * Layer names fit up to 8 characters between the bars.
 *
 * SPDX-License-Identifier: MIT
 */

#include <zephyr/kernel.h>

#include <zmk/display.h>
#include <zmk/event_manager.h>
#include <zmk/events/layer_state_changed.h>
#include <zmk/keymap.h>

#include "widgets.h"

LV_FONT_DECLARE(iosevka_28);

#define LAYER_AREA_H 32

static lv_obj_t *layer_label;

struct layer_state {
    uint8_t index;
    const char *name;
};

static void layer_update(struct layer_state state) {
    if (state.name) {
        lv_label_set_text(layer_label, state.name);
    } else {
        lv_label_set_text_fmt(layer_label, "%u", state.index);
    }
}

static struct layer_state layer_get_state(const zmk_event_t *eh) {
    uint8_t index = zmk_keymap_highest_layer_active();
    return (struct layer_state){.index = index, .name = zmk_keymap_layer_name(index)};
}

ZMK_DISPLAY_WIDGET_LISTENER(widget_layer, struct layer_state, layer_update, layer_get_state)
ZMK_SUBSCRIPTION(widget_layer, zmk_layer_state_changed);

// Label offset that centres capital letters (as measured on 'H') in the top
// part of the screen; a label's box also holds ascender and descender space
static int32_t layer_label_y(const lv_font_t *font) {
    lv_font_glyph_dsc_t cap;
    lv_font_get_glyph_dsc(font, &cap, 'H', 0);
    int32_t cap_top = lv_font_get_line_height(font) - font->base_line - cap.box_h - cap.ofs_y;
    return (LAYER_AREA_H - cap.box_h) / 2 - cap_top;
}

lv_obj_t *zmk_display_status_screen(void) {
    lv_obj_t *screen = lv_obj_create(NULL);

    // With the OLED's inversion-on, black is lit and white is dark
    static lv_style_t style;
    lv_style_init(&style);
    lv_style_set_bg_color(&style, lv_color_white());
    lv_style_set_bg_opa(&style, LV_OPA_COVER);
    lv_style_set_text_color(&style, lv_color_black());
    lv_style_set_text_font(&style, &lv_font_unscii_8);
    lv_style_set_text_letter_space(&style, 1);
    lv_style_set_text_line_space(&style, 1);
    lv_obj_add_style(screen, &style, LV_PART_MAIN);

    halves_battery_init(screen);

    layer_label = lv_label_create(screen);
    lv_obj_set_style_text_font(layer_label, &iosevka_28, LV_PART_MAIN);
    lv_obj_set_style_text_letter_space(layer_label, 0, LV_PART_MAIN);
    lv_obj_align(layer_label, LV_ALIGN_TOP_MID, 0, layer_label_y(&iosevka_28));
    widget_layer_init();

    // 28px tiles, centred in the bottom 32px
    lv_obj_align(modifiers_init(screen), LV_ALIGN_BOTTOM_MID, 0, -2);

    return screen;
}
