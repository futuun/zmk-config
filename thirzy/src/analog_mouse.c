/*
 * Analog mouse: while a key bound to &amv or &asc is held, moves the cursor or
 * scrolls, faster the deeper the key is pressed. The movement comes out as
 * input events of this device. Only the right half (the central) listens:
 * nothing carries the left half's movement over.
 *
 * SPDX-License-Identifier: MIT
 */

#define DT_DRV_COMPAT thirzy_analog_mouse

#include <string.h>

#include <zephyr/device.h>
#include <zephyr/devicetree.h>
#include <zephyr/input/input.h>
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>
#include <zephyr/spinlock.h>
#include <zephyr/sys/util.h>

#include <thirzy/analog_mouse.h>
#include <thirzy/hall_matrix.h>

LOG_MODULE_REGISTER(thirzy_mouse, CONFIG_THIRZY_LOG_LEVEL);

BUILD_ASSERT(DT_NUM_INST_STATUS_OKAY(DT_DRV_COMPAT) == 1, "Exactly one analog mouse is supported");

#define NODE DT_DRV_INST(0)

#define PERIOD_MS DT_PROP(NODE, period_ms)
/* Depths in tenths of a percent of the travel */
#define START (10 * DT_PROP(NODE, start_depth_percent))
#define FULL (10 * DT_PROP(NODE, full_speed_depth_percent))
#define MIN_SHARE (DT_PROP(NODE, min_speed_percent) / 100.0f)

BUILD_ASSERT(FULL > START && FULL <= 1000,
             "full-speed-depth-percent must be deeper than start-depth-percent, and at most 100");

/* The full-depth boost: off unless boost-percent is set */
#if DT_NODE_HAS_PROP(NODE, boost_percent)
BUILD_ASSERT(DT_NODE_HAS_PROP(NODE, boost_ms) && DT_PROP_OR(NODE, boost_ms, 0) > 0,
             "boost-percent needs boost-ms");
BUILD_ASSERT(DT_PROP(NODE, boost_percent) > 100,
             "boost-percent must be above 100; leave it out for no boost");
#define BOOST (DT_PROP(NODE, boost_percent) / 100.0f)
#define BOOST_S (DT_PROP_OR(NODE, boost_ms, 1) / 1000.0f)
#else
BUILD_ASSERT(!DT_NODE_HAS_PROP(NODE, boost_ms) && !DT_NODE_HAS_PROP(NODE, boost_depth_percent),
             "boost-ms and boost-depth-percent need boost-percent");
#define BOOST 1.0f
#define BOOST_S 1.0f
#endif
#define BOOST_DEPTH (10 * DT_PROP_OR(NODE, boost_depth_percent, 90))

#define MAX_HELD 8
#define MAX_SPEED_KEYS 4
/* Relative input codes are small: REL_X 0, REL_Y 1, REL_HWHEEL 6, REL_WHEEL 8 */
#define CODES 16

struct held {
    uint32_t position;
    uint16_t code[2];
    int16_t speed[2];
    float deep_s; /* time held past BOOST_DEPTH so far, s */
    bool used;
};

struct speed_key {
    uint32_t position;
    uint16_t percent;
};

static const struct device *const mouse = DEVICE_DT_INST_GET(0);

static struct k_spinlock lock;
static struct held held[MAX_HELD];
/* Speed keys held, in the order they went down: the last one sets the speed */
static struct speed_key speed_keys[MAX_SPEED_KEYS];
static int speed_count;
/* Movement not sent yet (under one unit), per input code */
static float pending[CODES];
static int64_t last_tick;

static void tick(struct k_work *work);
static K_WORK_DELAYABLE_DEFINE(tick_work, tick);

/* Share of full speed: MIN_SHARE at START, rising with the square of depth to 1 at FULL */
static float speed_share(int depth) {
    float t = CLAMP((float)(depth - START) / (FULL - START), 0.0f, 1.0f);

    return MIN_SHARE + (1.0f - MIN_SHARE) * t * t;
}

/* Extra speed after deep_s seconds past BOOST_DEPTH: eases in to BOOST over BOOST_S */
static float boost(float deep_s) {
    float t = MIN(deep_s / BOOST_S, 1.0f);

    return 1.0f + (BOOST - 1.0f) * t * t;
}

static void tick(struct k_work *work) {
    int32_t out[CODES] = {0};
    int last_code = -1;
    bool moving = false;

    K_SPINLOCK(&lock) {
        int64_t now = k_uptime_get();
        float dt = (now - last_tick) / 1000.0f;
        float scale = speed_count ? speed_keys[speed_count - 1].percent / 100.0f : 1.0f;

        last_tick = now;

        for (int i = 0; i < MAX_HELD; i++) {
            struct held *h = &held[i];

            if (!h->used) {
                continue;
            }

            /* The key let go here: stop even if the release never arrives (split link lost) */
            int depth = thirzy_hall_matrix_position_depth(h->position);
            if (depth <= 0) {
                h->used = false;
                continue;
            }

            /* Coming up from past BOOST_DEPTH drops the boost at once */
            h->deep_s = depth >= BOOST_DEPTH ? h->deep_s + dt : 0.0f;

            float factor = depth == THIRZY_DEPTH_CANCELLED
                               ? 0.0f
                               : speed_share(depth) * boost(h->deep_s) * scale;
            for (int axis = 0; axis < 2; axis++) {
                pending[h->code[axis]] += h->speed[axis] * factor * dt;
            }
            moving = true;
        }

        for (int code = 0; code < CODES; code++) {
            out[code] = (int32_t)pending[code];
            pending[code] -= out[code];
            if (out[code]) {
                last_code = code;
            }
        }

        if (!moving) {
            memset(pending, 0, sizeof(pending));
        }
    }

    for (int code = 0; code <= last_code; code++) {
        if (out[code]) {
            input_report_rel(mouse, code, out[code], code == last_code, K_NO_WAIT);
        }
    }

    if (moving) {
        k_work_reschedule(&tick_work, K_MSEC(PERIOD_MS));
    }
}

void thirzy_analog_mouse_press(uint32_t position, uint16_t x_code, uint16_t y_code, int16_t x,
                               int16_t y) {
    bool added = false;
    bool start = true;

    if (x_code >= CODES || y_code >= CODES) {
        LOG_ERR("Unsupported input code %d/%d", x_code, y_code);
        return;
    }

    K_SPINLOCK(&lock) {
        for (int i = 0; i < MAX_HELD; i++) {
            if (held[i].used) {
                start = false;
            }
        }
        for (int i = 0; i < MAX_HELD && !added; i++) {
            if (!held[i].used) {
                held[i] = (struct held){
                    .position = position,
                    .code = {x_code, y_code},
                    .speed = {x, y},
                    .used = true,
                };
                added = true;
            }
        }
        if (added && start) {
            /* The first update moves right away, by one period's worth */
            last_tick = k_uptime_get() - PERIOD_MS;
        }
    }

    if (!added) {
        LOG_WRN("More than %d mouse keys held", MAX_HELD);
    } else if (start) {
        k_work_reschedule(&tick_work, K_NO_WAIT);
    }
}

void thirzy_analog_mouse_speed_press(uint32_t position, uint16_t percent) {
    K_SPINLOCK(&lock) {
        if (speed_count < MAX_SPEED_KEYS) {
            speed_keys[speed_count++] = (struct speed_key){position, percent};
        }
    }
}

void thirzy_analog_mouse_speed_release(uint32_t position) {
    K_SPINLOCK(&lock) {
        for (int i = 0; i < speed_count; i++) {
            if (speed_keys[i].position == position) {
                memmove(&speed_keys[i], &speed_keys[i + 1],
                        (speed_count - i - 1) * sizeof(speed_keys[0]));
                speed_count--;
                break;
            }
        }
    }
}

void thirzy_analog_mouse_release(uint32_t position) {
    K_SPINLOCK(&lock) {
        for (int i = 0; i < MAX_HELD; i++) {
            if (held[i].used && held[i].position == position) {
                held[i].used = false;
            }
        }
    }
}

DEVICE_DT_INST_DEFINE(0, NULL, NULL, NULL, NULL, POST_KERNEL, CONFIG_KERNEL_INIT_PRIORITY_DEVICE,
                      NULL);
