/*
 * Decides which held key repeats, and when. No ZMK in here: key_repeat.c
 * connects it to the keymap, and tests/key_repeat runs it on the host.
 *
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <stdbool.h>
#include <stdint.h>

#define REPEAT_KEYS_MAX 16

struct repeat_settings {
    uint8_t per_second; /* all the way down, and less in proportion to depth. 0: doesn't repeat */
    bool after_tap;     /* only repeats when held right after a tap */
    bool goes_along;    /* doesn't stop an older key: a modifier, a mouse key, &spd */
    bool turbo;         /* a gamepad button: goes on and off, no matter what else is held */
};

struct repeat_key {
    struct repeat_settings settings;
    uint32_t position;
    uint8_t source;
    int64_t timestamp;  /* of its press event */
    int64_t pressed_at; /* when the keymap got it: later, if a hold-tap held it back */
    uint8_t mods_before;
    bool repeats;
    bool goes_along; /* from the settings, or once a hold-tap turns out to be Shift, Option... */
    /* Turbo */
    bool turbo;
    bool let_go;
    int64_t changed_at;
};

struct repeat_keys {
    int delay_ms;
    int tap_ms;
    /* Runs the key's binding */
    void (*run)(uint32_t position, uint8_t source, bool pressed, int64_t timestamp);
    uint8_t (*modifiers)(void);
    /* Tenths of a percent of the travel, negative: not known, counts as all the way down */
    int (*depth)(uint32_t position);
    /* Percent of the speed to go at, from &spd */
    int (*speed_percent)(void);
    /* The last repeat is still being sent */
    bool (*busy)(void);

    struct repeat_key held[REPEAT_KEYS_MAX]; /* oldest first */
    int count;
    int64_t start_at; /* when the delay is over */
    int64_t last_at;  /* the last repeat */
    uint8_t mods;
    uint32_t last_position;
    int64_t last_timestamp;
    bool any_pressed;
};

/* After the keymap handled the event */
void repeat_keys_press(struct repeat_keys *rk, uint32_t position, uint8_t source,
                       const struct repeat_settings *settings, int64_t timestamp, int64_t now);
void repeat_keys_release(struct repeat_keys *rk, uint32_t position, uint8_t source, int64_t now);

/* Held keys stop: a repeat would press what they do on the new layers */
void repeat_keys_stop(struct repeat_keys *rk);

/* Repeats if it's time. Returns when to call it again, in ms, or -1: not until the next event */
int repeat_keys_tick(struct repeat_keys *rk, int64_t now);
