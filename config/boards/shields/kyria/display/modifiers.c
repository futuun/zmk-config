/*
 * Modifiers as 28x28 tiles, in right-hand home-row order: shift, cmd,
 * option, control. An active modifier turns into a lit tile with a dark
 * symbol, drawn as soon as ZMK registers it (no animation).
 *
 * The symbols are the pixel art in modifier_glyphs.c.
 *
 * SPDX-License-Identifier: MIT
 */

#include <string.h>
#include <zephyr/kernel.h>

#include <zmk/display.h>
#include <zmk/event_manager.h>
#include <zmk/events/keycode_state_changed.h>
#include <zmk/hid.h>
#include <dt-bindings/zmk/modifiers.h>

#include "modifier_glyphs.h"
#include "widgets.h"

#define SIZE MOD_GLYPH_SIZE
#define STRIDE DIV_ROUND_UP(SIZE, 8)
#define GAP 2

// I1 images start with a 2-entry palette (lv_color32_t: B, G, R, A)
#define PALETTE_SIZE 8
#define MAP_SIZE (PALETTE_SIZE + STRIDE * SIZE)

// Black is lit, see the screen style
static const uint8_t palettes[2][PALETTE_SIZE] = {
    {0xff, 0xff, 0xff, 0xff, 0x00, 0x00, 0x00, 0xff}, // idle: lit symbol
    {0x00, 0x00, 0x00, 0xff, 0xff, 0xff, 0xff, 0xff}, // active: lit tile
};

struct modifier {
    uint8_t mods;
    const char (*glyph)[SIZE + 1];
    // [0] idle, [1] active
    uint8_t maps[2][MAP_SIZE];
    lv_image_dsc_t images[2];
    lv_obj_t *obj;
    bool active;
};

static struct modifier modifiers[] = {
    {.mods = MOD_LSFT | MOD_RSFT, .glyph = mod_glyph_shift},
    {.mods = MOD_LGUI | MOD_RGUI, .glyph = mod_glyph_cmd},
    {.mods = MOD_LALT | MOD_RALT, .glyph = mod_glyph_opt},
    {.mods = MOD_LCTL | MOD_RCTL, .glyph = mod_glyph_ctrl},
};

static void build_images(struct modifier *mod) {
    for (int state = 0; state < 2; state++) {
        uint8_t *map = mod->maps[state];

        memcpy(map, palettes[state], PALETTE_SIZE);
        for (int y = 0; y < SIZE; y++) {
            uint8_t *row = map + PALETTE_SIZE + y * STRIDE;
            for (int x = 0; x < SIZE; x++) {
                if (mod->glyph[y][x] == '#') {
                    row[x / 8] |= BIT(7 - x % 8);
                }
            }
        }

        mod->images[state] = (lv_image_dsc_t){
            .header.magic = LV_IMAGE_HEADER_MAGIC,
            .header.cf = LV_COLOR_FORMAT_I1,
            .header.w = SIZE,
            .header.h = SIZE,
            .header.stride = STRIDE,
            .data_size = MAP_SIZE,
            .data = map,
        };
    }
}

struct modifiers_state {
    uint8_t mods;
};

static void modifiers_update(struct modifiers_state state) {
    for (size_t i = 0; i < ARRAY_SIZE(modifiers); i++) {
        struct modifier *mod = &modifiers[i];
        bool active = state.mods & mod->mods;

        if (active != mod->active) {
            mod->active = active;
            lv_image_set_src(mod->obj, &mod->images[active]);
        }
    }
}

static struct modifiers_state modifiers_get_state(const zmk_event_t *eh) {
    return (struct modifiers_state){.mods = zmk_hid_get_explicit_mods()};
}

ZMK_DISPLAY_WIDGET_LISTENER(widget_modifiers, struct modifiers_state, modifiers_update,
                            modifiers_get_state)
ZMK_SUBSCRIPTION(widget_modifiers, zmk_keycode_state_changed);

lv_obj_t *modifiers_init(lv_obj_t *parent) {
    lv_obj_t *row = lv_obj_create(parent);
    lv_obj_remove_style_all(row);
    lv_obj_set_size(row, ARRAY_SIZE(modifiers) * (SIZE + GAP) - GAP, SIZE);

    for (size_t i = 0; i < ARRAY_SIZE(modifiers); i++) {
        struct modifier *mod = &modifiers[i];

        build_images(mod);
        mod->obj = lv_image_create(row);
        lv_obj_set_pos(mod->obj, i * (SIZE + GAP), 0);
        lv_image_set_src(mod->obj, &mod->images[0]);
    }

    widget_modifiers_init();
    return row;
}
