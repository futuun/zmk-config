/*
 * For ./build.sh rate: sends mouse reports at rising rates, to see how many
 * get to the computer. tests/report_rate/listen.swift counts them there.
 *
 * SPDX-License-Identifier: MIT
 */

#include <zephyr/kernel.h>

#include <zmk/ble.h>
#include <zmk/hid.h>
#include <zmk/hog.h>

#define STEP_MS 4000
#define PAUSE_MS 1000
#define SWEEP_PAUSE_MS 10000

/* The same in listen.swift */
static const uint16_t rates[] = {100, 200, 400, 700, 1000};

/* One pixel right, one pixel left. Late reports go out as fast as they can */
static void send_at(int rate) {
    int64_t start = k_uptime_ticks();

    for (int i = 0; i < rate * STEP_MS / 1000 || i % 2; i++) {
        struct zmk_hid_mouse_report_body report = {.d_x = i % 2 ? -1 : 1};

        k_sleep(K_TIMEOUT_ABS_TICKS(start + k_us_to_ticks_near64((int64_t)i * USEC_PER_SEC / rate)));
        if (k_uptime_ticks() - start > k_ms_to_ticks_near64(STEP_MS) && i % 2 == 0) {
            return;
        }
        zmk_hog_send_mouse_report(&report);
    }
}

static void run(void *a, void *b, void *c) {
    while (true) {
        k_msleep(SWEEP_PAUSE_MS);
        for (int i = 0; i < ARRAY_SIZE(rates) && zmk_ble_active_profile_is_connected(); i++) {
            send_at(rates[i]);
            k_msleep(PAUSE_MS);
        }
    }
}

K_THREAD_DEFINE(report_rate_test, 1024, run, NULL, NULL, NULL, K_LOWEST_APPLICATION_THREAD_PRIO, 0,
                0);
