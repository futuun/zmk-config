/*
 * Analog mouse: while one of its keys is held, moves the cursor, scrolls or
 * moves a 3D view, faster the deeper the key is pressed. The movement comes out
 * as input events of this device, and the shield says where they go.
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
#include <thirzy/analog_speed.h>
#include <thirzy/hall_matrix.h>

LOG_MODULE_REGISTER(thirzy_mouse, CONFIG_THIRZY_LOG_LEVEL);

/* Keys, or axes of keys that move several */
#define MAX_HELD 12
/* Relative input codes are small: REL_X 0, REL_Y 1, REL_HWHEEL 6, REL_WHEEL 8 */
#define CODES 16

struct held {
    uint32_t position;
    uint16_t code;
    int16_t speed;
    float deep_s; /* time held past BOOST_DEPTH so far, s */
    bool used;
};

struct mouse_config {
    int period_ms;
    bool send_speed;
    /* Depths in tenths of a percent of the travel */
    int start;
    int full;
    int boost_depth;
    float min_share;
    /* 1 for no boost */
    float boost;
    float boost_s;
};

struct mouse_data {
    const struct device *dev;
    struct k_work_delayable tick_work;
    struct k_spinlock lock;
    struct held held[MAX_HELD];
    /* Movement not sent yet (under one unit), per input code */
    float pending[CODES];
    /* Speed the other end has, per input code (send-speed) */
    int sent[CODES];
    int64_t last_tick;
};

/* Share of full speed: min_share at start, rising with the square of depth to 1 at full */
static float speed_share(const struct mouse_config *cfg, int depth) {
    float t = CLAMP((float)(depth - cfg->start) / (cfg->full - cfg->start), 0.0f, 1.0f);

    return cfg->min_share + (1.0f - cfg->min_share) * t * t;
}

/* Extra speed after deep_s seconds past boost_depth: eases in over boost_s */
static float boost(const struct mouse_config *cfg, float deep_s) {
    float t = MIN(deep_s / cfg->boost_s, 1.0f);

    return 1.0f + (cfg->boost - 1.0f) * t * t;
}

/* False if some of it couldn't go out */
static bool send_speed(struct mouse_data *data, const float speed[CODES]) {
    int last_code = -1;
    bool sent = true;

    for (int code = 0; code < CODES; code++) {
        if ((int)speed[code] != data->sent[code]) {
            last_code = code;
        }
    }
    for (int code = 0; code <= last_code; code++) {
        int now = speed[code];

        if (now == data->sent[code]) {
            continue;
        }
        if (input_report_abs(data->dev, code, now, code == last_code, K_NO_WAIT)) {
            sent = false;
        } else {
            data->sent[code] = now;
        }
    }
    return sent;
}

static void tick(struct k_work *work) {
    struct mouse_data *data =
        CONTAINER_OF(k_work_delayable_from_work(work), struct mouse_data, tick_work);
    const struct mouse_config *cfg = data->dev->config;
    int32_t out[CODES] = {0};
    float speed[CODES] = {0};
    int last_code = -1;
    bool moving = false;
    float scale = thirzy_analog_speed_percent() / 100.0f;

    K_SPINLOCK(&data->lock) {
        int64_t now = k_uptime_get();
        float dt = (now - data->last_tick) / 1000.0f;

        data->last_tick = now;

        for (int i = 0; i < MAX_HELD; i++) {
            struct held *h = &data->held[i];

            if (!h->used) {
                continue;
            }

            /* The key let go here: stop even if the release never arrives (split link lost) */
            int depth = thirzy_hall_matrix_position_depth(h->position);
            if (depth <= 0) {
                h->used = false;
                continue;
            }

            /* Coming up from past boost_depth drops the boost at once */
            h->deep_s = depth >= cfg->boost_depth ? h->deep_s + dt : 0.0f;

            float factor = depth == THIRZY_DEPTH_CANCELLED
                               ? 0.0f
                               : speed_share(cfg, depth) * boost(cfg, h->deep_s) * scale;
            speed[h->code] += h->speed * factor;
            data->pending[h->code] += h->speed * factor * dt;
            moving = true;
        }

        for (int code = 0; code < CODES; code++) {
            out[code] = (int32_t)data->pending[code];
            data->pending[code] -= out[code];
            if (out[code]) {
                last_code = code;
            }
        }

        if (!moving) {
            memset(data->pending, 0, sizeof(data->pending));
        }
    }

    if (cfg->send_speed) {
        if (!send_speed(data, speed) || moving) {
            k_work_reschedule(&data->tick_work, K_MSEC(cfg->period_ms));
        }
        return;
    }

    for (int code = 0; code <= last_code; code++) {
        if (out[code]) {
            input_report_rel(data->dev, code, out[code], code == last_code, K_NO_WAIT);
        }
    }

    if (moving) {
        k_work_reschedule(&data->tick_work, K_MSEC(cfg->period_ms));
    }
}

void thirzy_analog_mouse_press(const struct device *dev, uint32_t position, uint16_t code,
                               int16_t speed) {
    const struct mouse_config *cfg = dev->config;
    struct mouse_data *data = dev->data;
    bool added = false;
    bool start = true;

    if (code >= CODES) {
        LOG_ERR("Unsupported input code %d", code);
        return;
    }

    K_SPINLOCK(&data->lock) {
        for (int i = 0; i < MAX_HELD; i++) {
            if (data->held[i].used) {
                start = false;
            }
        }
        for (int i = 0; i < MAX_HELD && !added; i++) {
            if (!data->held[i].used) {
                data->held[i] = (struct held){
                    .position = position,
                    .code = code,
                    .speed = speed,
                    .used = true,
                };
                added = true;
            }
        }
        if (added && start) {
            /* The first update moves right away, by one period's worth */
            data->last_tick = k_uptime_get() - cfg->period_ms;
        }
    }

    if (!added) {
        LOG_WRN("More than %d axes held", MAX_HELD);
    } else if (start) {
        k_work_reschedule(&data->tick_work, K_NO_WAIT);
    }
}

void thirzy_analog_mouse_release(const struct device *dev, uint32_t position) {
    struct mouse_data *data = dev->data;

    K_SPINLOCK(&data->lock) {
        for (int i = 0; i < MAX_HELD; i++) {
            if (data->held[i].used && data->held[i].position == position) {
                data->held[i].used = false;
            }
        }
    }
}

static int init(const struct device *dev) {
    struct mouse_data *data = dev->data;

    data->dev = dev;
    k_work_init_delayable(&data->tick_work, tick);
    return 0;
}

#define HAS_BOOST(n) DT_INST_NODE_HAS_PROP(n, boost_percent)

#define ANALOG_MOUSE(n)                                                                            \
    BUILD_ASSERT(DT_INST_PROP(n, full_speed_depth_percent) >                                       \
                         DT_INST_PROP(n, start_depth_percent) &&                                   \
                     DT_INST_PROP(n, full_speed_depth_percent) <= 100,                             \
                 "full-speed-depth-percent must be deeper than start-depth-percent, "              \
                 "and at most 100");                                                               \
    BUILD_ASSERT(!HAS_BOOST(n) || DT_INST_PROP_OR(n, boost_ms, 0) > 0,                             \
                 "boost-percent needs boost-ms");                                                  \
    BUILD_ASSERT(DT_INST_PROP_OR(n, boost_percent, 101) > 100,                                     \
                 "boost-percent must be above 100; leave it out for no boost");                    \
    BUILD_ASSERT(HAS_BOOST(n) || (!DT_INST_NODE_HAS_PROP(n, boost_ms) &&                           \
                                  !DT_INST_NODE_HAS_PROP(n, boost_depth_percent)),                 \
                 "boost-ms and boost-depth-percent need boost-percent");                           \
    static const struct mouse_config config_##n = {                                                \
        .period_ms = DT_INST_PROP(n, period_ms),                                                   \
        .send_speed = DT_INST_PROP(n, send_speed),                                                 \
        .start = 10 * DT_INST_PROP(n, start_depth_percent),                                        \
        .full = 10 * DT_INST_PROP(n, full_speed_depth_percent),                                    \
        .boost_depth = 10 * DT_INST_PROP_OR(n, boost_depth_percent, 90),                           \
        .min_share = DT_INST_PROP(n, min_speed_percent) / 100.0f,                                  \
        .boost = DT_INST_PROP_OR(n, boost_percent, 100) / 100.0f,                                  \
        .boost_s = DT_INST_PROP_OR(n, boost_ms, 1000) / 1000.0f,                                   \
    };                                                                                             \
    static struct mouse_data data_##n;                                                             \
    /* Before the behaviors that use it */                                                         \
    DEVICE_DT_INST_DEFINE(n, init, NULL, &data_##n, &config_##n, POST_KERNEL,                      \
                          CONFIG_KERNEL_INIT_PRIORITY_OBJECTS, NULL);

DT_INST_FOREACH_STATUS_OKAY(ANALOG_MOUSE)
