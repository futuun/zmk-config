/*
 * Hall-effect keys: readings in, presses and releases out. The calibration
 * per key, and why, is described in kscan_hall_matrix.c. Plain C with no
 * hardware, so tests/hall_keys can build it on the host.
 *
 * SPDX-License-Identifier: MIT
 */

#include <math.h>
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

/*
 * A released key this close to zero field has no switch on it (rev 1 reads
 * 116-165 from zero field at rest). It stays silent until a switch is held
 * down on it for SWITCH_HOLD_MS and let go. Without this, rest would follow
 * the reading down while the switch is out, and the key would press almost
 * at once, or stay pressed, when it comes back.
 */
#define NO_MAGNET_BAND 40
#define SWITCH_HOLD_MS 3000

/*
 * Noise. Each key measures its own (sigma10) whenever it sits still for
 * STILL_MS, and assumes DEFAULT_SIGMA10 until then: the noisiest so far, an
 * nRF54 on USB (rev 1 measures 2.3-2.8 counts). Its noise band is 6 sigma:
 * readings that close together count as noise. A key releases two bands above
 * its press point, so holding it in between can't make it flicker. No key
 * releases closer to rest than its noise band, or presses
 * closer than half a band further (9 sigma: ~24 counts on rev 1, about 10%
 * of the travel). A single scan decides a press, so noise alone must
 * practically never get there, however shallow actuation-percent is.
 */
#define DEFAULT_SIGMA10 46
#define MIN_SIGMA10 15

/*
 * Rest tracking. A released key whose readings stay within its noise band
 * of their average for STILL_MS has settled. Only slow drift moves rest:
 * within the noise band below it, rest follows at once; within the noise
 * band above it, DRIFT_STEP at a time, since that may be a finger resting
 * lightly on the key. Anything further is not drift: a finger resting
 * part-way down, or a magnet or a flexing plate pulling the reading down
 * for a while. So a key held while a half starts or recalibrates keeps a
 * wrong rest.
 */
#define STILL_MS 5000
#define DRIFT_STEP 4

/* Settling time for a switch going out or coming back */
#define STILL_FAST_MS 300

/*
 * No zero field is learned this soon after the start: on a flat cell, every
 * key of the nRF54 reads like an empty one until the cutoff turns it off.
 */
#define ZERO_AFTER_MS 30000

/*
 * Unless it's set to always, rapid trigger only acts this long after a press.
 * After that the key is being held (Shift on the home row, say), and easing off
 * must not let it go.
 */
#define RAPID_MS 200
/*
 * After a rapid release, this deep always presses again. Otherwise a key let
 * go near the bottom could need more travel than it has left.
 */
#define RAPID_DEEP_PERCENT 90

/* Range learning skips growth smaller than this (noise at bottom-out)... */
#define RANGE_STEP 3
/* ...and asks for a save once a range has grown this much since the last */
#define SAVE_STEP 8

/*
 * Until a key has bottomed out, assume its magnet comes this many times
 * closer to the sensor by bottom-out (r, see below). Keep it below every
 * key's real r (rev 1: 1.77-2.03): such a key then presses a little early,
 * never late, and its first full press goes past the assumed range.
 */
#define ASSUMED_R 1.7f

static int32_t min32(int32_t a, int32_t b) { return a < b ? a : b; }
static int32_t max32(int32_t a, int32_t b) { return a > b ? a : b; }

/* The key's noise band (6 sigma), in counts */
static int32_t noise_band(const struct hall_key *key) {
    int32_t sigma10 = key->sigma10 ? max32(key->sigma10, MIN_SIGMA10) : DEFAULT_SIGMA10;

    return (6 * sigma10 + 5) / 10;
}

/*
 * Readings to travel, per key. The magnet's field falls as 1/distance^3. A
 * key reads `field` from zero field at rest and field + range at bottom-out,
 * so its magnet comes r = cbrt((field + range) / field) times closer by
 * then. At a share p of the travel, it reads field / (1 - p * (1 - 1/r))^3.
 */

/* 1 - 1/r: the share of its rest distance the magnet covers by bottom-out */
static float closing(const struct hall_key *key) {
    return 1.0f - cbrtf((float)key->field / (key->field + key->range));
}

/* Reading change from rest at a share of the travel */
static int32_t deflection_at(const struct hall_key *key, float percent) {
    float s = 1.0f - percent / 100.0f * closing(key);

    return lroundf(key->field / (s * s * s)) - key->field;
}

/* The other way around: percent of the travel at a reading change above 0 */
static float percent_at(const struct hall_key *key, int32_t d) {
    return 100.0f * (1.0f - cbrtf((float)key->field / (key->field + d))) / closing(key);
}

int32_t hall_key_depth(const struct hall_keys *hk, int k, int32_t raw) {
    const struct hall_key *key = &hk->keys[k];
    int32_t d = key->dir * (raw - key->rest);

    return d <= 0 ? 0 : min32(lroundf(percent_at(key, d) * 10.0f), 1000);
}

/*
 * Rapid trigger's release and press points, counted from the key's turning
 * point. At least two noise bands away, so noise can't make it flicker.
 */
static int32_t rapid_release_at(const struct hall_key *key) {
    float percent = percent_at(key, key->turn) - key->rapid_percent;

    return min32(deflection_at(key, percent), key->turn - 2 * noise_band(key));
}

static int32_t rapid_press_at(const struct hall_key *key) {
    float percent = fminf(percent_at(key, key->turn) + key->rapid_percent, RAPID_DEEP_PERCENT);
    int32_t d = max32(deflection_at(key, percent), key->turn + 2 * noise_band(key));

    return max32(d, key->press_at);
}

/*
 * After rest is measured, or the range or the noise changes: the assumed
 * range until the key bottoms out, and the thresholds. Drift moves rest,
 * and the thresholds with it, but doesn't refit.
 */
static void update_key(const struct hall_keys *hk, struct hall_key *key) {
    const struct hall_keys_config *cfg = hk->config;

    if (!key->learned) {
        int32_t assumed = lroundf(key->field * (ASSUMED_R * ASSUMED_R * ASSUMED_R - 1.0f));

        key->range = max32(min32(assumed, cfg->range_max), cfg->range_min);
    }

    int32_t band = noise_band(key);

    key->press_at = max32(deflection_at(key, key->press_percent), band + band / 2);
    key->release_at = max32(key->press_at - 2 * band, band);
}

static void still_reset(struct hall_key *key, int32_t raw, int64_t now) {
    key->still_ref = raw;
    key->still_sum = 0;
    key->still_sq = 0;
    key->still_n = 0;
    key->still_since = now;
}

static void still_add(struct hall_key *key, int32_t raw) {
    key->still_sum += raw;
    key->still_sq += (int64_t)raw * raw;
    key->still_n++;
}

/* Standard deviation of the readings in the still window, in tenths of a count */
static int32_t still_sigma10(const struct hall_key *key) {
    int64_t n = key->still_n;
    int64_t var100 = (n * key->still_sq - (int64_t)key->still_sum * key->still_sum) * 100 / (n * n);
    int32_t s = 0;

    while ((int64_t)(s + 1) * (s + 1) <= var100) {
        s++;
    }
    return s;
}

/* The key's zero field: its sensor's own once its switch has been out, else the usual one */
static int32_t zero_of(const struct hall_keys *hk, const struct hall_key *key) {
    return key->zero ? key->zero : hk->config->zero_field;
}

static void set_rest(const struct hall_keys *hk, struct hall_key *key, int32_t rest, int64_t now) {
    int32_t zero = zero_of(hk, key);

    key->rest = rest;
    key->dir = rest >= zero ? 1 : -1;
    key->field = max32(key->dir * (rest - zero), 1);
    key->last_d = 0;
    still_reset(key, rest, now);
}

static bool near_zero_field(const struct hall_keys *hk, const struct hall_key *key, int32_t raw) {
    return abs(raw - zero_of(hk, key)) < NO_MAGNET_BAND;
}

static void set_no_switch(struct hall_key *key) {
    key->no_switch = true;
    key->holding = false;
    key->held_long = false;
}

static void send(struct hall_keys *hk, int k, bool pressed) {
    LOG_DBG("K%d %s", k + 1, pressed ? "pressed" : "released");

    if (hk->report) {
        hk->report(hk, k, pressed);
    }
}

/* The key of k's SOCD pair that went down last, other than k and with this muted, or -1 */
static int socd_other(const struct hall_keys *hk, int k, bool muted) {
    const struct hall_key *key = &hk->keys[k];
    int found = -1;

    for (int i = 0; key->socd && i < hk->count; i++) {
        const struct hall_key *other = &hk->keys[i];

        if (i != k && other->pressed && other->muted == muted && other->socd == key->socd &&
            (found < 0 || other->pressed_at > hk->keys[found].pressed_at)) {
            found = i;
        }
    }
    return found;
}

static enum hall_socd_mode socd_mode(const struct hall_keys *hk, int k) {
    return hk->config->socd_modes[hk->keys[k].socd];
}

/* Whether key k is deeper than another, by more than its noise: equally deep keys must not flicker */
static bool deeper(const struct hall_keys *hk, int k, int than) {
    const struct hall_key *key = &hk->keys[k], *other = &hk->keys[than];
    int32_t d = key->last_d - 2 * noise_band(key);

    return hall_key_depth(hk, k, key->rest + key->dir * d) >
           hall_key_depth(hk, than, other->rest + other->dir * other->last_d);
}

/* Key k takes over from the other key of its pair, if that one is down */
static void socd_win(struct hall_keys *hk, int k) {
    int loser = socd_other(hk, k, false);

    if (loser >= 0) {
        hk->keys[loser].muted = true;
        send(hk, loser, false);
    }
    hk->keys[k].muted = false;
    send(hk, k, true);
}

static void report(struct hall_keys *hk, int k, bool pressed, int64_t now) {
    struct hall_key *key = &hk->keys[k];

    key->pressed = pressed;
    key->rapid_up = false;
    hk->last_change = now;

    if (pressed) {
        int other = socd_other(hk, k, false);

        if (other >= 0 && socd_mode(hk, k) != HALL_SOCD_LAST_WINS && !deeper(hk, k, other)) {
            key->muted = true;
        } else {
            socd_win(hk, k);
        }
    } else if (key->muted) {
        key->muted = false;
    } else {
        int back = socd_other(hk, k, true);

        send(hk, k, false);
        /* Not after a layer change: it would press what the key does there */
        if (back >= 0 && hk->keys[back].next_socd == hk->keys[back].socd) {
            hk->keys[back].muted = false;
            send(hk, back, true);
        }
    }
}

/* A held key that got deeper than the other one of its pair takes over */
static void socd_follow_depth(struct hall_keys *hk) {
    for (int k = 0; k < hk->count; k++) {
        const struct hall_key *key = &hk->keys[k];

        if (!key->muted || key->next_socd != key->socd ||
            socd_mode(hk, k) == HALL_SOCD_LAST_WINS) {
            continue;
        }

        int other = socd_other(hk, k, false);
        if (other >= 0 && deeper(hk, k, other)) {
            socd_win(hk, k);
        }
    }
}

int32_t hall_key_net_depth(const struct hall_keys *hk, int k, int32_t raw) {
    int32_t depth = hall_key_depth(hk, k, raw);
    const struct hall_key *key = &hk->keys[k];

    if (socd_mode(hk, k) == HALL_SOCD_DECELERATING) {
        int i = socd_other(hk, k, !key->muted);

        if (i >= 0) {
            const struct hall_key *other = &hk->keys[i];

            depth -= hall_key_depth(hk, i, other->rest + other->dir * other->last_d);
        }
    }
    return max32(depth, HALL_DEPTH_CANCELLED);
}

static void notify(struct hall_keys *hk, int k, enum hall_event event) {
    if (hk->notify) {
        hk->notify(hk, k, event);
    }
}

void hall_key_reset(struct hall_keys *hk, int k, int32_t rest, int64_t now) {
    struct hall_key *key = &hk->keys[k];

    if (key->pressed) {
        report(hk, k, false, now);
    }

    key->dead = rest < HALL_DEAD_BELOW;
    set_rest(hk, key, rest, now);
    key->learned = false;
    key->grew = false;
    key->press_percent = key->next_press;
    key->rapid_percent = key->next_rapid;
    key->rapid_always = key->next_always;
    key->socd = key->next_socd;
    key->rapid_up = false;
    key->rearm = false;
    update_key(hk, key);
    key->no_switch = false;

    if (key->dead) {
        LOG_WRN("K%d: reads %d, no sensor output (missing sensor or column EN?)", k + 1, rest);
    } else if (near_zero_field(hk, key, rest)) {
        set_no_switch(key);
        LOG_WRN("K%d: rest %d is %d from zero field: no switch", k + 1, rest,
                rest - zero_of(hk, key));
        notify(hk, k, HALL_SWITCH_OUT);
    }
}

void hall_key_set_actuation(struct hall_keys *hk, int k, uint8_t percent) {
    hk->keys[k].next_press = percent;
}

void hall_key_set_rapid_trigger(struct hall_keys *hk, int k, uint8_t percent, bool always) {
    hk->keys[k].next_rapid = percent;
    hk->keys[k].next_always = always;
}

void hall_key_set_socd(struct hall_keys *hk, int k, uint8_t pair) {
    hk->keys[k].next_socd = pair;
}

void hall_key_set_zero(struct hall_keys *hk, int k, int32_t zero) {
    struct hall_key *key = &hk->keys[k];

    key->zero = zero;
    if (!key->dead && !key->no_switch && !key->pressed) {
        key->dir = key->rest >= zero ? 1 : -1;
        key->field = max32(key->dir * (key->rest - zero), 1);
        update_key(hk, key);
    }
}

void hall_key_set_range(struct hall_keys *hk, int k, uint16_t range) {
    struct hall_key *key = &hk->keys[k];

    key->range = max32(min32(range, hk->config->range_max), hk->config->range_min);
    key->saved_range = key->range;
    key->learned = true;
    update_key(hk, key);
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
        update_key(hk, key);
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

static void track_rest(struct hall_keys *hk, int k, int32_t raw, int64_t now) {
    struct hall_key *key = &hk->keys[k];
    int32_t ref = key->still_n ? key->still_sum / key->still_n : key->still_ref;

    if (abs(raw - ref) > noise_band(key)) {
        still_reset(key, raw, now);
        return;
    }

    still_add(key, raw);

    int64_t still_for = now - key->still_since;
    if (still_for < STILL_FAST_MS) {
        return;
    }

    int32_t avg = key->still_sum / key->still_n;
    int32_t d_avg = key->dir * (avg - key->rest);

    if (near_zero_field(hk, key, avg)) {
        set_no_switch(key);
        LOG_WRN("K%d: reads %d, zero field: switch out", k + 1, avg);
        notify(hk, k, HALL_SWITCH_OUT);
    } else if (still_for < STILL_MS) {
        return;
    } else {
        key->sigma10 = still_sigma10(key);
        if (!hk->config->rest_frozen && abs(d_avg) <= noise_band(key)) {
            /* Down: all of it. Up: DRIFT_STEP at most */
            key->rest += key->dir * min32(d_avg, DRIFT_STEP);
        }
        update_key(hk, key);
    }

    still_reset(key, raw, now);
}

/*
 * With its switch out, a key reads its sensor's own zero field. Only a
 * whole STILL_MS of it counts: a pulled switch held near the board is a
 * magnet too, but not a still one for long. A switch put back but not held
 * down yet reads well away from zero field, so it doesn't count either.
 */
static void measure_zero(struct hall_keys *hk, int k, int32_t raw, int64_t now) {
    struct hall_key *key = &hk->keys[k];
    int32_t ref = key->still_n ? key->still_sum / key->still_n : key->still_ref;

    if (now < ZERO_AFTER_MS || !near_zero_field(hk, key, raw) ||
        abs(raw - ref) > noise_band(key)) {
        still_reset(key, raw, now);
        return;
    }

    still_add(key, raw);
    if (now - key->still_since < STILL_MS) {
        return;
    }

    int32_t zero = key->still_sum / key->still_n;

    if (abs(zero - key->zero) > 1) {
        LOG_INF("K%d: zero field %d", k + 1, zero);
        key->zero = zero;
        if (hk->save) {
            hk->save(hk, true);
        }
    }
    still_reset(key, raw, now);
}

/*
 * A key with no switch: held down (range_min or more from zero field) for
 * SWITCH_HOLD_MS, then let go, it takes the reading it settles at as rest,
 * and the deepest one during the hold as its bottom-out.
 */
static void wait_for_switch(struct hall_keys *hk, int k, int32_t raw, int64_t now) {
    struct hall_key *key = &hk->keys[k];
    const struct hall_keys_config *cfg = hk->config;
    int32_t field = abs(raw - zero_of(hk, key));

    if (field >= cfg->range_min) {
        if (!key->holding) {
            key->holding = true;
            key->held_long = false;
            key->held_since = now;
            key->held_peak = 0;
            key->held_last = field;
            notify(hk, k, HALL_HOLD);
        }
        /* Two scans in a row, as in learn_range */
        key->held_peak = max32(key->held_peak, min32(field, key->held_last));
        key->held_last = field;
        if (!key->held_long && now - key->held_since >= SWITCH_HOLD_MS) {
            key->held_long = true;
            notify(hk, k, HALL_HOLD_LONG);
        }
        still_reset(key, raw, now);
        return;
    }

    if (key->holding) {
        key->holding = false;
        if (!key->held_long) {
            notify(hk, k, HALL_HOLD_SHORT);
        }
    }
    if (!key->held_long) {
        measure_zero(hk, k, raw, now);
        return;
    }

    int32_t ref = key->still_n ? key->still_sum / key->still_n : key->still_ref;

    if (abs(raw - ref) > noise_band(key)) {
        still_reset(key, raw, now);
        return;
    }

    still_add(key, raw);
    if (now - key->still_since < STILL_FAST_MS) {
        return;
    }

    int32_t rest = key->still_sum / key->still_n;

    if (near_zero_field(hk, key, rest)) {
        /* Taken out again right after the hold */
        key->held_long = false;
        still_reset(key, raw, now);
        notify(hk, k, HALL_STILL_OUT);
        return;
    }

    key->no_switch = false;
    key->held_long = false;
    set_rest(hk, key, rest, now);
    key->range = max32(min32(key->held_peak - abs(rest - zero_of(hk, key)), cfg->range_max),
                       cfg->range_min);
    key->learned = true;
    update_key(hk, key);
    LOG_INF("K%d: switch in, rest %d, bottom-out %d, range %d", k + 1, rest,
            rest + key->dir * key->range, key->range);
    notify(hk, k, HALL_SWITCH_IN);

    if (hk->save) {
        hk->save(hk, true);
    }
}

static void learn_range(struct hall_keys *hk, int k, int32_t d) {
    struct hall_key *key = &hk->keys[k];
    /* Two scans in a row, so a single noisy sample can't stretch the range */
    int32_t deep = min32(d, key->last_d);

    if (key->range >= hk->config->range_max || deep < key->range + RANGE_STEP) {
        return;
    }

    key->range = min32(deep, hk->config->range_max);
    key->learned = true;
    key->grew = true;
    update_key(hk, key);

    if (key->range >= key->saved_range + SAVE_STEP && hk->save) {
        hk->save(hk, false);
    }
}

/*
 * Releases go out as they come. Several presses in one scan go out deepest
 * first: the likeliest order they happened in.
 */
bool hall_keys_process(struct hall_keys *hk, const uint16_t *raw, int64_t now) {
    uint8_t presses[HALL_KEYS_MAX];
    int32_t depth[HALL_KEYS_MAX];
    int n_presses = 0;
    bool any_down = false;

    for (int k = 0; k < hk->count; k++) {
        struct hall_key *key = &hk->keys[k];
        int32_t r = raw[k];

        if (key_dead(hk, k, r, now)) {
            continue;
        }

        if (key->no_switch) {
            wait_for_switch(hk, k, r, now);
            continue;
        }

        int32_t d = key->dir * (r - key->rest);

        if (!key->pressed) {
            key->socd = key->next_socd;
            key->rapid_always = key->next_always;
        }
        if (!key->pressed &&
            (key->press_percent != key->next_press || key->rapid_percent != key->next_rapid)) {
            key->press_percent = key->next_press;
            key->rapid_percent = key->next_rapid;
            key->rapid_up = false;
            update_key(hk, key);
            /* Say a layer change caught it mid-stroke: no press until it's back up */
            key->rearm = d >= key->press_at;
        }

        /* Where rapid trigger releases a pressed key, or lets it press again */
        int32_t release_at = key->release_at;
        int32_t press_at = key->press_at;

        if (key->pressed && key->rapid_percent &&
            (key->rapid_always || now - key->pressed_at < RAPID_MS)) {
            key->turn = max32(key->turn, d);
            release_at = max32(release_at, rapid_release_at(key));
        } else if (key->rapid_up && d > key->release_at) {
            key->turn = min32(key->turn, d);
            press_at = rapid_press_at(key);
        }

        if (key->pressed) {
            if (d <= release_at) {
                report(hk, k, false, now);
                key->rapid_up = d > key->release_at;
                key->turn = d;
                still_reset(key, r, now);
                if (key->grew) {
                    key->grew = false;
                    LOG_INF("K%d: rest %d, bottom-out %d, range %d", k + 1, key->rest,
                            key->rest + key->dir * key->range, key->range);
                }
            } else {
                learn_range(hk, k, d);
                any_down = true;
            }
        } else if (d >= press_at && !key->rearm) {
            key->turn = d;
            key->pressed_at = now;
            int32_t at = hall_key_depth(hk, k, r);
            int i = n_presses++;

            for (; i > 0 && depth[i - 1] < at; i--) {
                presses[i] = presses[i - 1];
                depth[i] = depth[i - 1];
            }
            presses[i] = k;
            depth[i] = at;
            any_down = true;
        } else {
            if (d <= key->release_at) {
                key->rearm = false;
                key->rapid_up = false;
            }
            track_rest(hk, k, r, now);
        }

        key->last_d = d;
    }

    for (int i = 0; i < n_presses; i++) {
        report(hk, presses[i], true, now);
    }
    socd_follow_depth(hk);

    return any_down;
}
