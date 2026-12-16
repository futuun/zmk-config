/*
 * Hall-effect keys: readings in, presses and releases out. The calibration
 * per key, and why, is described in kscan_hall_matrix.c. Plain C with no
 * hardware, so tests/hall_keys can build it on the host.
 *
 * SPDX-License-Identifier: MIT
 */

#include <stdlib.h>

#include "hall_keys.h"

#ifdef __ZEPHYR__
#include <zephyr/logging/log.h>
LOG_MODULE_DECLARE(kscan_hall_matrix, CONFIG_KSCAN_HALL_MATRIX_LOG_LEVEL);
#else
/* Host build: the test supplies the log sink */
void hall_log(char level, const char *fmt, ...);
#define LOG_DBG(...) hall_log('D', __VA_ARGS__)
#define LOG_INF(...) hall_log('I', __VA_ARGS__)
#define LOG_WRN(...) hall_log('W', __VA_ARGS__)
#endif

/* A dead key counts as back once it reads this much */
#define DEAD_RECOVER 240

/* A released key this close to zero field has probably no switch on it */
#define NO_MAGNET_BAND 40

/*
 * Rest tracking. A released key whose readings stay within STILL_BAND of
 * their average has settled (rev 1 measured 10-19 counts of noise peak to
 * peak over a second at rest):
 * - below rest, rest was wrong (drift, or the key was held while rest was
 *   measured): rest moves there after STILL_MS, or after STILL_FAST_MS when
 *   it is off by more than a quarter of the range
 * - a little above rest is drift: rest follows, DRIFT_STEP per STILL_MS
 * - further above is a finger resting on the key: rest stays put, or the
 *   key would get harder to press the longer a finger rests on it
 */
#define STILL_BAND 16
#define STILL_MS 5000
#define STILL_FAST_MS 300
#define DRIFT_MAX 16
#define DRIFT_STEP 4

/* Range learning skips growth smaller than this (noise at bottom-out)... */
#define RANGE_STEP 3
/* ...and asks for a save once a range has grown this much since the last */
#define SAVE_STEP 8

/* Thresholds never get closer to rest, or to each other, than this */
#define MIN_RELEASE 16
#define MIN_HYSTERESIS 8

static int32_t min32(int32_t a, int32_t b) { return a < b ? a : b; }
static int32_t max32(int32_t a, int32_t b) { return a > b ? a : b; }

uint32_t hall_depth_frac(int32_t depth_um, int32_t magnet_um, int32_t travel_um) {
    const float d0 = magnet_um;
    float at = d0 / (d0 - depth_um);
    float bottom = d0 / (d0 - travel_um);

    return (uint32_t)((at * at * at - 1.0f) / (bottom * bottom * bottom - 1.0f) * HALL_FRAC_ONE);
}

/* Newton's method; v is between 1 and ~12 here */
static float cube_root(float v) {
    float x = 1.0f + (v - 1.0f) / 3.0f;

    for (int i = 0; i < 6; i++) {
        x -= (x * x * x - v) / (3.0f * x * x);
    }
    return x;
}

int32_t hall_depth_um(const struct hall_key *key, int32_t raw, int32_t magnet_um,
                      int32_t travel_um) {
    const float d0 = magnet_um;
    float bottom = d0 / (d0 - travel_um);
    int32_t d = key->dir * (raw - key->rest);

    if (d <= 0) {
        return 0;
    }

    float cube = 1.0f + (float)d / key->range * (bottom * bottom * bottom - 1.0f);
    return (int32_t)(d0 - d0 / cube_root(cube));
}

static void update_thresholds(const struct hall_keys *hk, struct hall_key *key) {
    int32_t release = max32(key->range * hk->config->release_frac / HALL_FRAC_ONE, MIN_RELEASE);
    int32_t press =
        max32(key->range * hk->config->press_frac / HALL_FRAC_ONE, release + MIN_HYSTERESIS);

    key->release_at = release;
    key->press_at = press;
}

static void still_reset(struct hall_key *key, int32_t raw, int64_t now) {
    key->still_ref = raw;
    key->still_sum = 0;
    key->still_n = 0;
    key->still_since = now;
}

static void set_rest(const struct hall_keys *hk, struct hall_key *key, int32_t rest, int64_t now) {
    key->rest = rest;
    key->dir = rest >= hk->config->zero_field ? 1 : -1;
    key->last_d = 0;
    still_reset(key, rest, now);
}

void hall_key_reset(struct hall_keys *hk, int k, int32_t rest, int64_t now) {
    struct hall_key *key = &hk->keys[k];

    key->dead = rest < HALL_DEAD_BELOW;
    set_rest(hk, key, rest, now);
    key->range = hk->config->range_min;
    key->learned = false;
    update_thresholds(hk, key);

    if (key->dead) {
        LOG_WRN("K%d: reads %d, no sensor output (missing sensor or column EN?)", k + 1, rest);
    } else if (abs(rest - hk->config->zero_field) < NO_MAGNET_BAND) {
        LOG_WRN("K%d: rest %d is %d from zero field: no switch on it?", k + 1, rest,
                rest - hk->config->zero_field);
    }
}

void hall_key_forget_range(struct hall_keys *hk, int k) {
    struct hall_key *key = &hk->keys[k];

    key->range = hk->config->range_min;
    key->learned = false;
    update_thresholds(hk, key);
}

void hall_key_set_range(struct hall_keys *hk, int k, uint16_t range) {
    struct hall_key *key = &hk->keys[k];

    key->range = max32(min32(range, hk->config->range_max), hk->config->range_min);
    key->saved_range = key->range;
    key->learned = true;
    update_thresholds(hk, key);
}

static void report(struct hall_keys *hk, int k, bool pressed, int64_t now) {
    hk->keys[k].pressed = pressed;
    hk->last_change = now;

    LOG_DBG("K%d %s", k + 1, pressed ? "pressed" : "released");

    if (hk->report) {
        hk->report(hk, k, pressed);
    }
}

/* Whether the key's sensor is silent this scan */
static bool key_dead(struct hall_keys *hk, int k, int32_t raw, int64_t now) {
    struct hall_key *key = &hk->keys[k];

    if (key->dead) {
        if (raw < DEAD_RECOVER) {
            return true;
        }

        /* Back from nowhere: what it reads now is the best guess for rest */
        key->dead = false;
        set_rest(hk, key, raw, now);
        LOG_INF("K%d: reading again (%d)", k + 1, raw);
        return false;
    }

    if (raw >= HALL_DEAD_BELOW) {
        return false;
    }

    key->dead = true;
    LOG_WRN("K%d: reads %d, no sensor output (missing sensor or column EN?)", k + 1, raw);
    if (key->pressed) {
        report(hk, k, false, now);
    }
    return true;
}

static void move_rest(struct hall_key *key, int k, int32_t rest) {
    if (abs(rest - key->rest) > STILL_BAND) {
        LOG_INF("K%d: rest %d -> %d", k + 1, key->rest, rest);
    }
    key->rest = rest;
}

static void track_rest(struct hall_keys *hk, int k, int32_t raw, int64_t now) {
    struct hall_key *key = &hk->keys[k];
    int32_t ref = key->still_n ? key->still_sum / key->still_n : key->still_ref;

    if (abs(raw - ref) > STILL_BAND) {
        still_reset(key, raw, now);
        return;
    }

    key->still_sum += raw;
    key->still_n++;

    int64_t still_for = now - key->still_since;
    if (still_for < STILL_FAST_MS) {
        return;
    }

    int32_t avg = key->still_sum / key->still_n;
    int32_t d_avg = key->dir * (avg - key->rest);

    if (d_avg < -(int32_t)key->range / 4) {
        move_rest(key, k, avg);
    } else if (still_for < STILL_MS) {
        return;
    } else if (d_avg < 0) {
        move_rest(key, k, avg);
    } else if (d_avg <= DRIFT_MAX) {
        move_rest(key, k, key->rest + key->dir * min32(d_avg, DRIFT_STEP));
    }

    still_reset(key, raw, now);
}

static void learn_range(struct hall_keys *hk, int k, int32_t d) {
    struct hall_key *key = &hk->keys[k];
    /* Two scans in a row, so a single noisy sample can't stretch the range */
    int32_t deep = min32(d, key->last_d);

    if (key->range >= hk->config->range_max || deep < key->range + RANGE_STEP) {
        return;
    }

    key->range = min32(deep, hk->config->range_max);
    if (!key->learned) {
        LOG_INF("K%d: bottom-out learned, range %d", k + 1, key->range);
        key->learned = true;
    }
    update_thresholds(hk, key);

    if (key->range >= key->saved_range + SAVE_STEP && hk->save) {
        hk->save(hk);
    }
}

/*
 * Releases go out as they come. Several presses in one scan go out deepest
 * first (counted past their thresholds, as a share of their range): the
 * likeliest order they happened in.
 */
bool hall_keys_process(struct hall_keys *hk, const uint16_t *raw, int64_t now) {
    uint8_t presses[HALL_KEYS_MAX];
    int32_t excess[HALL_KEYS_MAX];
    int n_presses = 0;
    bool any_down = false;

    for (int k = 0; k < hk->count; k++) {
        struct hall_key *key = &hk->keys[k];
        int32_t r = raw[k];

        if (key_dead(hk, k, r, now)) {
            continue;
        }

        int32_t d = key->dir * (r - key->rest);

        if (key->pressed) {
            if (d <= key->release_at) {
                report(hk, k, false, now);
                still_reset(key, r, now);
            } else {
                learn_range(hk, k, d);
                any_down = true;
            }
        } else if (d >= key->press_at) {
            int32_t e = ((d - key->press_at) << 8) / key->range;
            int i = n_presses++;

            for (; i > 0 && excess[i - 1] < e; i--) {
                presses[i] = presses[i - 1];
                excess[i] = excess[i - 1];
            }
            presses[i] = k;
            excess[i] = e;
            any_down = true;
        } else {
            track_rest(hk, k, r, now);
        }

        key->last_d = d;
    }

    for (int i = 0; i < n_presses; i++) {
        report(hk, presses[i], true, now);
    }

    return any_down;
}
