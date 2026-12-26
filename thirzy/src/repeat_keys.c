/*
 * Which held key repeats, and when. See repeat_keys.h.
 *
 * SPDX-License-Identifier: MIT
 */

#include <string.h>

#include "repeat_keys.h"

/*
 * A key held this long that brought a modifier with it is one. Longer than
 * &uc takes to send a character, since that presses Option for a moment.
 */
#define MODIFIER_AFTER_MS 100
/* How often to look for that */
#define CHECK_MS 20
#define BUSY_MS 2
#define DEPTH_MS 10
/* With &spd above 100 percent too */
#define MIN_INTERVAL_MS 10
/* Turbo: games look once per frame, which takes 16.7 ms at 60 per second */
#define MIN_TURBO_MS 17

/* The newest key that repeats, or -1 */
static int newest_repeating(const struct repeat_keys *rk) {
    int i = rk->count - 1;

    while (i >= 0 && !rk->held[i].repeats) {
        i--;
    }
    return i;
}

void repeat_keys_press(struct repeat_keys *rk, uint32_t position, uint8_t source,
                       const struct repeat_settings *settings, int64_t timestamp, int64_t now) {
    bool tapped = rk->any_pressed && rk->last_position == position &&
                  timestamp - rk->last_timestamp <= rk->tap_ms;

    rk->any_pressed = true;
    rk->last_position = position;
    rk->last_timestamp = timestamp;

    if (rk->count < REPEAT_KEYS_MAX) {
        struct repeat_key *key = &rk->held[rk->count++];
        bool repeats = settings->per_second > 0 && (tapped || !settings->after_tap);

        *key = (struct repeat_key){
            .settings = *settings,
            .position = position,
            .source = source,
            .timestamp = timestamp,
            .pressed_at = now,
            .mods_before = rk->mods,
            .goes_along = settings->goes_along,
            .repeats = repeats && !settings->turbo,
            .turbo = repeats && settings->turbo,
            .changed_at = now,
        };
        if (key->repeats) {
            rk->start_at = now + rk->delay_ms;
        }
    }
    rk->mods = rk->modifiers();
}

void repeat_keys_release(struct repeat_keys *rk, uint32_t position, uint8_t source, int64_t now) {
    rk->mods = rk->modifiers();

    for (int i = 0; i < rk->count; i++) {
        struct repeat_key *key = &rk->held[i];

        if (key->position != position || key->source != source) {
            continue;
        }
        /* An older key it stopped starts over with the delay */
        if (!key->goes_along && newest_repeating(rk) <= i) {
            rk->start_at = now + rk->delay_ms;
        }
        rk->count--;
        memmove(key, key + 1, (rk->count - i) * sizeof(*key));
        return;
    }
}

void repeat_keys_stop(struct repeat_keys *rk) {
    for (int i = 0; i < rk->count; i++) {
        rk->held[i].repeats = false;
        rk->held[i].turbo = false;
    }
}

/* Between two repeats, at the depth the key has now */
static int interval_ms(const struct repeat_keys *rk, const struct repeat_key *key) {
    int depth = rk->depth(key->position);

    if (depth < 0) {
        depth = 1000;
    }

    int64_t speed = (int64_t)key->settings.per_second * (depth > 0 ? depth : 1) * rk->speed_percent();
    int interval = speed > 0 ? 100000000 / speed : INT32_MAX;

    return interval > MIN_INTERVAL_MS ? interval : MIN_INTERVAL_MS;
}

/* Down for half of the interval, and let go for the other half */
static int turbo_tick(struct repeat_keys *rk, struct repeat_key *key, int64_t now) {
    int half = interval_ms(rk, key) / 2;

    if (half < MIN_TURBO_MS) {
        half = MIN_TURBO_MS;
    }

    int64_t left = key->changed_at + half - now;

    if (left <= 0) {
        key->let_go = !key->let_go;
        key->changed_at = now;
        rk->run(key->position, key->source, !key->let_go, now);
        left = half;
    }
    return left < DEPTH_MS ? left : DEPTH_MS;
}

static int typing_tick(struct repeat_keys *rk, int64_t now) {
    int i = newest_repeating(rk);

    if (i < 0) {
        return -1;
    }

    rk->mods = rk->modifiers();
    for (int newer = i + 1; newer < rk->count; newer++) {
        struct repeat_key *other = &rk->held[newer];

        if (!other->goes_along && now - other->pressed_at >= MODIFIER_AFTER_MS) {
            other->goes_along = rk->mods & ~other->mods_before;
        }
        if (!other->goes_along) {
            return CHECK_MS;
        }
    }

    if (now < rk->start_at) {
        return rk->start_at - now;
    }

    /* A copy: running the binding can stop the key */
    struct repeat_key key = rk->held[i];
    int interval = interval_ms(rk, &key);

    /* Looks again soon: the depth or the speed may change meanwhile */
    if (rk->last_at >= rk->start_at && now < rk->last_at + interval) {
        int64_t left = rk->last_at + interval - now;

        return left < DEPTH_MS ? left : DEPTH_MS;
    }
    if (rk->busy()) {
        return BUSY_MS;
    }

    /*
     * Pressed again at the time it was really pressed. That's within a
     * hold-tap's quick tap, so it taps at once.
     */
    rk->last_at = now;
    rk->run(key.position, key.source, false, now);
    rk->run(key.position, key.source, true, key.timestamp);
    return interval < DEPTH_MS ? interval : DEPTH_MS;
}

int repeat_keys_tick(struct repeat_keys *rk, int64_t now) {
    int next = typing_tick(rk, now);

    for (int i = 0; i < rk->count; i++) {
        if (rk->held[i].turbo) {
            int left = turbo_tick(rk, &rk->held[i], now);

            next = next < 0 || left < next ? left : next;
        }
    }
    return next;
}
