/*
 * Hall-effect keys: turns sensor readings into presses and releases, and
 * keeps each key's calibration. No hardware in here: the scan driver
 * (kscan_hall_matrix.c) feeds it a reading per key every scan, and
 * tests/hall_keys runs it on the host against simulated switches.
 *
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <stdbool.h>
#include <stdint.h>

#define HALL_KEYS_MAX 32

/* Fixed point for shares of a key's range */
#define HALL_FRAC_ONE (1u << 16)

/* Below this a row reads its pull-down: no sensor drives it. 12-bit counts */
#define HALL_DEAD_BELOW 160

struct hall_keys_config {
    int32_t zero_field;    /* reading at zero field */
    uint16_t range_min;    /* range assumed until a key has bottomed out */
    uint16_t range_max;    /* largest range learning accepts */
    uint32_t press_frac;   /* share of the range at the actuation depth */
    uint32_t release_frac; /* and at the release depth */
};

struct hall_key {
    int32_t rest;         /* reading of the released key */
    uint16_t range;       /* reading change from rest to bottom-out */
    uint16_t saved_range; /* range as last saved */
    uint16_t press_at;    /* deflection (toward bottom-out) that presses */
    uint16_t release_at;  /* and that releases */
    int32_t last_d;       /* deflection in the previous scan */
    int8_t dir;           /* +1: the reading rises on a press */
    bool pressed;
    bool dead;
    bool learned; /* range comes from a real bottom-out, not range_min */
    bool grew;    /* range grew during the current press */
    bool no_switch; /* reads zero field: no switch on it, never presses */
    /* While no_switch: a switch held down since, its deepest distance from zero field */
    bool holding;
    bool held_long; /* a hold of SWITCH_HOLD_MS or more ended: waiting for it to settle */
    int64_t held_since;
    int32_t held_peak;
    int32_t held_last;
    int32_t sigma10; /* noise at rest: standard deviation, tenths of a count (0: not yet) */
    /* Rest tracking */
    int32_t still_ref;
    int32_t still_sum;
    int64_t still_sq;
    int32_t still_n;
    int64_t still_since;
};

/* For a status light: a switch taken out and brought back */
enum hall_event {
    HALL_SWITCH_OUT,  /* a key reads zero field: no switch on it */
    HALL_HOLD,        /* a switch is held down on such a key */
    HALL_HOLD_LONG,   /* ...long enough: let go now */
    HALL_HOLD_SHORT,  /* ...let go too early */
    HALL_SWITCH_IN,   /* let go after a long hold: the key works again */
    HALL_STILL_OUT,   /* let go after a long hold, but it reads zero field */
};

struct hall_keys {
    const struct hall_keys_config *config;
    struct hall_key *keys;
    int count;
    int64_t last_change; /* ms, last press or release */
    /* Every press and release, in the order they should go out */
    void (*report)(struct hall_keys *hk, int key, bool pressed);
    /* A learned range grew enough to be worth saving */
    void (*save)(struct hall_keys *hk);
    void (*notify)(struct hall_keys *hk, int key, enum hall_event event);
};

/*
 * Share of a key's range reached at a depth, in HALL_FRAC_ONE units, from a
 * dipole model of the switch magnet: the field falls as 1/distance^3, and
 * the magnet sits magnet_um from the sensor at rest.
 */
uint32_t hall_depth_frac(int32_t depth_um, int32_t magnet_um, int32_t travel_um);

/* Depth of a key at a reading, back through the same model. For logs */
int32_t hall_depth_um(const struct hall_key *key, int32_t raw, int32_t magnet_um,
                      int32_t travel_um);

/*
 * New rest (and magnet direction from it), and the range back to range_min.
 * A key still pressed is released first.
 */
void hall_key_reset(struct hall_keys *hk, int k, int32_t rest, int64_t now);

/* A range learned earlier (from settings) */
void hall_key_set_range(struct hall_keys *hk, int k, uint16_t range);

/* One scan's readings, a reading per key. Returns whether any key is down */
bool hall_keys_process(struct hall_keys *hk, const uint16_t *raw, int64_t now);
