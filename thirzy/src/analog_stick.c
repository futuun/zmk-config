/*
 * Analog stick: holds a gamepad's sticks and triggers as far as their keys are
 * down. The positions come out as input events of this device, -127 to 127.
 *
 * SPDX-License-Identifier: MIT
 */

#define DT_DRV_COMPAT thirzy_analog_stick

#include <zephyr/device.h>
#include <zephyr/devicetree.h>
#include <zephyr/input/input.h>
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>
#include <zephyr/spinlock.h>
#include <zephyr/sys/util.h>

#include <thirzy/analog_speed.h>
#include <thirzy/analog_stick.h>
#include <thirzy/hall_matrix.h>

LOG_MODULE_REGISTER(thirzy_stick, CONFIG_THIRZY_LOG_LEVEL);

/* Keys, or axes of keys that move several */
#define MAX_HELD 12
/* INPUT_ABS_X is 0, INPUT_ABS_BRAKE 10 */
#define CODES 16
#define FULL 127

struct held {
    uint32_t position;
    uint16_t code;
    int8_t sign;
    bool used;
};

struct stick_data {
    const struct device *dev;
    struct k_work_delayable tick_work;
    struct k_spinlock lock;
    struct held held[MAX_HELD];
    int sent[CODES];
};

static void tick(struct k_work *work) {
    struct stick_data *data =
        CONTAINER_OF(k_work_delayable_from_work(work), struct stick_data, tick_work);
    const int *period_ms = data->dev->config;
    int now[CODES] = {0};
    int last_code = -1;
    bool again = false;

    K_SPINLOCK(&data->lock) {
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
            if (depth != THIRZY_DEPTH_CANCELLED) {
                now[h->code] += h->sign * depth;
            }
            again = true;
        }
    }

    for (int code = 0; code < CODES; code++) {
        now[code] = CLAMP(now[code] * thirzy_analog_speed_percent() * FULL / (1000 * 100), -FULL,
                          FULL);
        if (now[code] != data->sent[code]) {
            last_code = code;
        }
    }

    for (int code = 0; code <= last_code; code++) {
        if (now[code] == data->sent[code]) {
            continue;
        }
        if (input_report_abs(data->dev, code, now[code], code == last_code, K_NO_WAIT)) {
            /* No room: try again, or the stick could stay where it was */
            again = true;
        } else {
            data->sent[code] = now[code];
        }
    }

    if (again) {
        k_work_reschedule(&data->tick_work, K_MSEC(*period_ms));
    }
}

void thirzy_analog_stick_press(const struct device *dev, uint32_t position, uint16_t code,
                               int8_t sign) {
    struct stick_data *data = dev->data;
    bool added = false;

    if (code >= CODES) {
        LOG_ERR("Unsupported input code %d", code);
        return;
    }

    K_SPINLOCK(&data->lock) {
        for (int i = 0; i < MAX_HELD && !added; i++) {
            if (!data->held[i].used) {
                data->held[i] = (struct held){
                    .position = position,
                    .code = code,
                    .sign = sign,
                    .used = true,
                };
                added = true;
            }
        }
    }

    if (!added) {
        LOG_WRN("More than %d axes held", MAX_HELD);
        return;
    }
    k_work_reschedule(&data->tick_work, K_NO_WAIT);
}

void thirzy_analog_stick_release(const struct device *dev, uint32_t position) {
    struct stick_data *data = dev->data;
    bool released = false;

    K_SPINLOCK(&data->lock) {
        for (int i = 0; i < MAX_HELD; i++) {
            if (data->held[i].used && data->held[i].position == position) {
                data->held[i].used = false;
                released = true;
            }
        }
    }

    if (released) {
        k_work_reschedule(&data->tick_work, K_NO_WAIT);
    }
}

static int init(const struct device *dev) {
    struct stick_data *data = dev->data;

    data->dev = dev;
    k_work_init_delayable(&data->tick_work, tick);
    return 0;
}

#define ANALOG_STICK(n)                                                                            \
    static const int period_ms_##n = DT_INST_PROP(n, period_ms);                                   \
    static struct stick_data data_##n;                                                             \
    /* Before the behaviors that use it */                                                         \
    DEVICE_DT_INST_DEFINE(n, init, NULL, &data_##n, &period_ms_##n, POST_KERNEL,                   \
                          CONFIG_KERNEL_INIT_PRIORITY_OBJECTS, NULL);

DT_INST_FOREACH_STATUS_OKAY(ANALOG_STICK)
