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

/* Below this a row reads its pull-down: no sensor drives it. 12-bit counts */
#define HALL_DEAD_BELOW 160

/* SOCD pairs are numbered from 1 up to below this */
#define HALL_SOCD_PAIRS 100

/* Which key of a SOCD pair counts while both are down */
enum hall_socd_mode {
    HALL_SOCD_LAST_WINS,
    HALL_SOCD_DEEPEST,
    HALL_SOCD_DECELERATING, /* the deepest, less the depth of the other */
};

struct hall_keys_config {
    int32_t zero_field; /* reading at zero field */
    uint16_t range_min; /* smallest range, assumed or learned */
    uint16_t range_max; /* largest range */
    const uint8_t *socd_modes; /* enum hall_socd_mode of each pair number */
    bool rest_frozen;   /* rest ignores drift (measuring a switch against calipers) */
};

struct hall_key {
    int32_t rest;         /* reading of the released key */
    int32_t zero;         /* its sensor's zero field, read while its switch was out (0: not yet) */
    int32_t field;        /* rest's distance from zero field when measured; drift moves only rest */
    uint16_t range;       /* reading change from rest to bottom-out (assumed until learned) */
    uint16_t saved_range; /* range as last saved */
    uint16_t press_at;    /* deflection (toward bottom-out) that presses */
    uint16_t release_at;  /* and that releases */
    uint8_t press_percent; /* share of the travel where it presses */
    uint8_t next_press;    /* asked for: takes over once the key is up */
    uint8_t rapid_percent; /* rapid trigger: how far it turns to release or press (0: off) */
    uint8_t next_rapid;
    bool rapid_always; /* also long after the press */
    bool next_always;
    bool rapid_up;      /* rapid trigger released it, and it hasn't come up to release_at yet */
    int32_t turn;       /* deepest deflection since the press, or shallowest while rapid_up */
    int64_t pressed_at; /* ms */
    uint8_t socd; /* number of its SOCD pair (0: none) */
    uint8_t next_socd;
    bool muted; /* down, but reported as up: the other key of its pair counts */
    bool rearm; /* was past its new press point then: waits until it's back up */
    int32_t last_d;       /* deflection in the previous scan */
    int8_t dir;           /* +1: the reading rises on a press */
    bool pressed;
    bool dead;
    bool learned; /* range comes from a real bottom-out */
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
    /*
     * Calibration worth saving: soon after a deliberate change (a switch put
     * back, a zero field), or batched while typing (a range grew)
     */
    void (*save)(struct hall_keys *hk, bool soon);
    void (*notify)(struct hall_keys *hk, int key, enum hall_event event);
};

/* Key k's depth at a reading, in tenths of a percent of its travel (0-1000) */
int32_t hall_key_depth(const struct hall_keys *hk, int k, int32_t raw);

/*
 * The same for a key that's down, less the depth of the other key of a
 * decelerating SOCD pair. At least HALL_DEPTH_CANCELLED.
 */
#define HALL_DEPTH_CANCELLED 1
int32_t hall_key_net_depth(const struct hall_keys *hk, int k, int32_t raw);

/*
 * New rest (and magnet direction from it), and the range back to the
 * assumed one. A key still pressed is released first.
 */
void hall_key_reset(struct hall_keys *hk, int k, int32_t rest, int64_t now);

/*
 * Where key k presses, in percent of its travel. It releases as far above that
 * as its noise needs. A pressed key keeps its old value until it's released,
 * and a key already past the new press point then has to come back up before
 * it can press.
 */
void hall_key_set_actuation(struct hall_keys *hk, int k, uint8_t percent);

/*
 * Rapid trigger for key k: it releases once it rises this much of its travel,
 * and presses again once it goes down as much. 0: off. It only releases shortly
 * after a press, unless always is set. Changes like actuation.
 */
void hall_key_set_rapid_trigger(struct hall_keys *hk, int k, uint8_t percent, bool always);

/*
 * Keys with the same number are opposites: while both are down, only one
 * counts (see enum hall_socd_mode), and letting it go brings back the other.
 * 0: none. Takes over once the key is up.
 */
void hall_key_set_socd(struct hall_keys *hk, int k, uint8_t pair);

/* A zero field measured earlier (from settings) */
void hall_key_set_zero(struct hall_keys *hk, int k, int32_t zero);

/* A range learned earlier (from settings) */
void hall_key_set_range(struct hall_keys *hk, int k, uint16_t range);

/* One scan's readings, a reading per key. Returns whether any key is down */
bool hall_keys_process(struct hall_keys *hk, const uint16_t *raw, int64_t now);
