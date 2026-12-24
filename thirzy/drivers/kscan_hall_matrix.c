/*
 * Key scan for an analog Hall-effect matrix: a linear Hall sensor (TMAG5253)
 * under each key reads its switch magnet through the board.
 *
 * Hardware: each column GPIO drives the EN pins of its sensors, and each row
 * is an ADC input shared by one sensor of every column. A disabled sensor's
 * output is tri-state, so only the enabled column drives the rows. Two
 * enabled columns would fight on the rows: a scan turns each column off
 * before the next one on, and nothing else ever turns one on.
 *
 * A scan enables a column, waits for its sensors to settle, samples every
 * row in one SAADC scan and turns the column off again. The driver programs
 * the SAADC itself, and nothing else uses it. SCAN_TIMER times each settle and
 * starts the SAADC through a PPI channel, and the SAADC's interrupt moves on
 * to the next column, so the CPU is free during a scan. The system timer's
 * interrupt starts a scan every period: the active one while keys are in
 * use, the idle one otherwise. A thread processes the newest finished scan
 * when it gets to run, so its delays don't hold up the scans. Analog keys
 * can't raise an interrupt, so the scan never stops: there is no sleep.
 *
 * hall_keys.c turns readings into presses, with a calibration per key:
 * - direction: which way the reading moves on a press. A released key reads
 *   above zero field with the magnet's north pole down, below it with south.
 * - rest: the released reading. Measured at boot, then follows slow drift.
 * - range: the reading change at bottom-out, learned from the deepest press
 *   and kept in settings. Until a key has bottomed out, an assumed one
 *   stands in.
 * - noise: measured whenever a released key sits still. No key presses or
 *   releases closer to rest than its noise allows.
 * - rapid trigger: a key can release and press again part-way down.
 * Every key presses at the same share of its travel. A dipole model of the
 * magnet (field ~ 1/distance^3), fitted to each key's rest and bottom-out
 * readings, turns that share into a reading, so neither the magnet's
 * strength nor its distance matters. The fit counts from zero field, so a
 * sensor whose zero field is off moves that key's actuation a little.
 *
 * SPDX-License-Identifier: MIT
 */

#define DT_DRV_COMPAT thirzy_kscan_hall_matrix

#include <string.h>

#include <zephyr/device.h>
#include <zephyr/devicetree.h>
#include <zephyr/drivers/gpio.h>
#include <zephyr/input/input.h>
#include <zephyr/irq.h>
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>
#include <zephyr/pm/device.h>
#include <zephyr/settings/settings.h>
#include <zephyr/spinlock.h>
#include <zephyr/sys/atomic.h>
#include <zephyr/sys/printk.h>
#include <zephyr/sys/util.h>
#include <hal/nrf_saadc.h>
#include <hal/nrf_timer.h>
#include <helpers/nrfx_gppi.h>
/* Not a public header, but the only place with nrfx_saadc_ain_get() */
#include <drivers/src/nrfx_saadc_common.h>

#include <thirzy/hall_matrix.h>
#if IS_ENABLED(CONFIG_THIRZY_INDICATOR)
#include <thirzy/indicator.h>
#endif

#include "hall_keys.h"

LOG_MODULE_REGISTER(kscan_hall_matrix, CONFIG_KSCAN_HALL_MATRIX_LOG_LEVEL);

BUILD_ASSERT(DT_NUM_INST_STATUS_OKAY(DT_DRV_COMPAT) == 1, "Exactly one Hall matrix is supported");

#define NODE DT_DRV_INST(0)

#define ROWS DT_PROP_LEN(NODE, row_inputs)
#define COLS DT_PROP_LEN(NODE, col_gpios)
#define KEYS (ROWS * COLS)

/* Key n on the silkscreen (Kn) is index n - 1, counted down the columns */
#define KEY_INDEX(row, col) ((col) * ROWS + (row))
#define KEY_ROW(key) ((key) % ROWS)
#define KEY_COL(key) ((key) / ROWS)

#define SETTLE_US DT_PROP(NODE, settle_us)
#define ACTIVE_PERIOD_US DT_PROP(NODE, active_period_us)
#define IDLE_PERIOD_US DT_PROP(NODE, idle_period_us)
#define IDLE_TIMEOUT_MS DT_PROP(NODE, idle_timeout_ms)
#define OVERSAMPLE DT_PROP(NODE, oversample)
#define DEFAULT_ACTUATION_PERCENT DT_PROP(NODE, default_actuation_percent)
#define DEFAULT_RAPID_PERCENT DT_PROP(NODE, default_rapid_trigger_percent)
#define DEFAULT_RAPID_ALWAYS DT_PROP(NODE, default_rapid_trigger_always)

BUILD_ASSERT(KEYS <= HALL_KEYS_MAX, "Too many keys");
BUILD_ASSERT(ROWS <= ARRAY_SIZE(NRF_SAADC->CH), "One SAADC channel per row");
BUILD_ASSERT(OVERSAMPLE >= 1 && OVERSAMPLE <= 256 && (OVERSAMPLE & (OVERSAMPLE - 1)) == 0,
             "oversample must be a power of two from 1 to 256");
BUILD_ASSERT(DEFAULT_ACTUATION_PERCENT >= 0 && DEFAULT_ACTUATION_PERCENT < 100,
             "default-actuation-percent must be between 0 and 99");
BUILD_ASSERT(DEFAULT_RAPID_PERCENT >= 0 && DEFAULT_RAPID_PERCENT < 100,
             "default-rapid-trigger-percent must be between 0 and 99");
BUILD_ASSERT(DT_PROP(NODE, range_min) > 0 &&
                 DT_PROP(NODE, range_min) <= DT_PROP(NODE, range_max) &&
                 DT_PROP(NODE, range_max) <= UINT16_MAX,
             "range-min must be positive and at most range-max");

/* Measuring rest: let the first scans go, then average these */
#define REST_DISCARD 8
#define REST_SAMPLES 32

/* Recalibration first waits for the finger to leave the key */
#define RECALIBRATE_DELAY_MS 500

#define CALIBRATE_TIMEOUT_US 5000
/* START and STOP take a few microseconds */
#define TASK_TIMEOUT_US 100
/* An input read: the rows and the input, 2 x (40 + 2) us for the input at most */
#define INPUT_READ_TIMEOUT_US 1000
/* How long a caller waits for the scan thread to read an input */
#define INPUT_WAIT_MS 200

/* Times the settle; the Bluetooth controller uses TIMER0 and TIMER1, or TIMER10 on the nRF54L */
#if defined(CONFIG_SOC_SERIES_NRF54L)
#define SCAN_TIMER NRF_TIMER20
#else
#define SCAN_TIMER NRF_TIMER2
#endif
/* A whole scan takes well under this */
#define SCAN_TIMEOUT_MS 10

#define ADC_NODE DT_NODELABEL(adc)

#define ERROR_LOG_PERIOD_MS 1000

static const struct gpio_dt_spec cols[] = {
    DT_FOREACH_PROP_ELEM_SEP(NODE, col_gpios, GPIO_DT_SPEC_GET_BY_IDX, (, ))};

/* SAADC input of each row (NRF_SAADC_AINx; nrfx_saadc_ain_get() has the register's value) */
static const uint8_t row_inputs[] = DT_PROP(NODE, row_inputs);

/* Keymap position to key on this half: the layout's RC(row, col), minus this half's offsets */
#define TRANSFORM DT_PHANDLE(DT_CHOSEN(zmk_physical_layout), transform)
static const uint32_t transform_map[] = DT_PROP(TRANSFORM, map);

/* Net depth of each pressed key in tenths of a percent of its travel, 0 otherwise. Read without the lock */
static atomic_t depth[KEYS];

/*
 * Settings each key should have: actuation and rapid trigger in percent, rapid
 * trigger always or not, SOCD pair (-1: the default). Set without the lock
 */
static atomic_t want_actuation[KEYS];
static atomic_t want_rapid[KEYS];
static atomic_t want_rapid_always[KEYS];
static atomic_t want_socd[KEYS];
static atomic_t settings_changed;

static void report(struct hall_keys *hk, int k, bool pressed);
#if IS_ENABLED(CONFIG_SETTINGS)
static void schedule_save(struct hall_keys *hk, bool soon);
static void save_soon(void);
#endif
#if IS_ENABLED(CONFIG_THIRZY_INDICATOR)
static void notify(struct hall_keys *hk, int k, enum hall_event event);
#endif

/* In the order of enum hall_socd_mode, like the binding's default-socd-mode */
#define DEFAULT_SOCD_MODE DT_ENUM_IDX(NODE, default_socd_mode)

#define SOCD_PAIR(node, list, i) DT_PROP_BY_IDX(node, list, i)
#define CHECK_SOCD_PAIR(node, list, i)                                                             \
    BUILD_ASSERT(SOCD_PAIR(node, list, i) > 0 && SOCD_PAIR(node, list, i) < HALL_SOCD_PAIRS,       \
                 "SOCD pairs are numbered 1 to 99");
#define FOREACH_SOCD_PAIR(list, fn)                                                                \
    IF_ENABLED(DT_NODE_HAS_PROP(NODE, list), (DT_FOREACH_PROP_ELEM(NODE, list, fn)))

FOREACH_SOCD_PAIR(socd_last_wins_pairs, CHECK_SOCD_PAIR)
FOREACH_SOCD_PAIR(socd_deepest_pairs, CHECK_SOCD_PAIR)
FOREACH_SOCD_PAIR(socd_decelerating_pairs, CHECK_SOCD_PAIR)

/* Only for the build error when a pair is listed twice: "redeclaration of 'socd_mode_of_pair_3'" */
#define SOCD_PAIR_ONCE(node, list, i) CONCAT(socd_mode_of_pair_, SOCD_PAIR(node, list, i)),
enum {
    FOREACH_SOCD_PAIR(socd_last_wins_pairs, SOCD_PAIR_ONCE)
    FOREACH_SOCD_PAIR(socd_deepest_pairs, SOCD_PAIR_ONCE)
    FOREACH_SOCD_PAIR(socd_decelerating_pairs, SOCD_PAIR_ONCE)
    socd_pairs_listed,
};

static uint8_t socd_modes[HALL_SOCD_PAIRS];

static void init_socd_modes(void) {
    memset(socd_modes, DEFAULT_SOCD_MODE, sizeof(socd_modes));
#define SET_LAST_WINS(node, list, i) socd_modes[SOCD_PAIR(node, list, i)] = HALL_SOCD_LAST_WINS;
#define SET_DEEPEST(node, list, i) socd_modes[SOCD_PAIR(node, list, i)] = HALL_SOCD_DEEPEST;
#define SET_DECELERATING(node, list, i)                                                            \
    socd_modes[SOCD_PAIR(node, list, i)] = HALL_SOCD_DECELERATING;
    FOREACH_SOCD_PAIR(socd_last_wins_pairs, SET_LAST_WINS)
    FOREACH_SOCD_PAIR(socd_deepest_pairs, SET_DEEPEST)
    FOREACH_SOCD_PAIR(socd_decelerating_pairs, SET_DECELERATING)
}

static const struct hall_keys_config keys_config = {
    .zero_field = DT_PROP(NODE, zero_field),
    .range_min = DT_PROP(NODE, range_min),
    .range_max = DT_PROP(NODE, range_max),
    .socd_modes = socd_modes,
    .rest_frozen = CONFIG_KSCAN_HALL_MATRIX_SWEEP_LOG_MS > 0,
};

static struct hall_key key_state[KEYS];

static struct {
    const struct device *dev;

    /* Held while a scan is processed, and by whatever touches the keys */
    struct k_mutex lock;
    bool suspended;
    struct k_sem resume;
    atomic_t recalibrate;

    /* The SAADC writes each column's rows here, column after column */
    int16_t samples[KEYS];
    /* Takes what a calibration leaves behind */
    int16_t scratch[2];
    /* Starts a scan every period, in the system timer's interrupt */
    struct k_timer tick;
    uint32_t period_us;
    /* Column being read by the hardware; COLS while no scan runs */
    volatile int scan_col;
    uint32_t scan_start;
    /* The newest finished scan, for the thread */
    struct k_spinlock ready_lock;
    uint16_t ready[KEYS];
    bool fresh;
    /* Kept until the thread resets the scans */
    int scan_err;
    uint32_t scan_us;
    uint32_t done_at;
    struct k_sem scan_done;
    /* Scans the thread never got to: overwritten, or skipped while one still ran */
    atomic_t missed;
    uint16_t raw[KEYS];
    struct hall_keys keys;

    int64_t next_error_log;
} hall = {
    .keys =
        {
            .config = &keys_config,
            .keys = key_state,
            .count = KEYS,
            .report = report,
#if IS_ENABLED(CONFIG_SETTINGS)
            .save = schedule_save,
#endif
#if IS_ENABLED(CONFIG_THIRZY_INDICATOR)
            .notify = notify,
#endif
        },
};

static void report(struct hall_keys *hk, int k, bool pressed) {
    input_report_abs(hall.dev, INPUT_ABS_X, KEY_COL(k), false, K_FOREVER);
    input_report_abs(hall.dev, INPUT_ABS_Y, KEY_ROW(k), false, K_FOREVER);
    input_report_key(hall.dev, INPUT_BTN_TOUCH, pressed, true, K_FOREVER);
}

#if IS_ENABLED(CONFIG_THIRZY_INDICATOR)
static void notify(struct hall_keys *hk, int k, enum hall_event event) {
    static const enum thirzy_signal signals[] = {
        [HALL_SWITCH_OUT] = THIRZY_SIGNAL_SWITCH_OUT,
        [HALL_HOLD] = THIRZY_SIGNAL_COUNTING,
        [HALL_HOLD_LONG] = THIRZY_SIGNAL_READY,
        [HALL_HOLD_SHORT] = THIRZY_SIGNAL_OFF,
        [HALL_SWITCH_IN] = THIRZY_SIGNAL_DONE,
        [HALL_STILL_OUT] = THIRZY_SIGNAL_FAILED,
    };

    thirzy_indicate(signals[event]);
}
#endif

/* "label: v v v | v v v | ...", one group per column */
static void log_keys(const char *label, const int32_t *values) {
    char line[160];
    int len = snprintk(line, sizeof(line), "%-5s", label);

    for (int k = 0; k < KEYS && len < (int)sizeof(line); k++) {
        len += snprintk(line + len, sizeof(line) - len, "%s%6d",
                        (k > 0 && k % ROWS == 0) ? " |" : "", values[k]);
    }
    LOG_INF("%s", line);
}

/*
 * Rest, bottom-out reading (0: not pressed down fully yet), range (negative:
 * the reading falls on a press), noise at rest in tenths of a count (0: not
 * measured yet), the sensor's own zero field (0: its switch hasn't been out
 * yet), actuation and rapid trigger in percent. -1: no sensor output, or no switch.
 */
static void log_calibration(void) {
    int32_t rest[KEYS], bottom[KEYS], range[KEYS], sigma[KEYS], zero[KEYS], act[KEYS],
        rapid[KEYS];

    for (int k = 0; k < KEYS; k++) {
        const struct hall_key *key = &key_state[k];

        zero[k] = key->zero;
        act[k] = key->press_percent;
        rapid[k] = key->rapid_percent;
        if (key->dead || key->no_switch) {
            rest[k] = bottom[k] = range[k] = sigma[k] = -1;
            continue;
        }
        rest[k] = key->rest;
        bottom[k] = key->learned ? key->rest + key->dir * key->range : 0;
        range[k] = key->dir * key->range;
        sigma[k] = key->sigma10;
    }

    log_keys("rest", rest);
    log_keys("bott", bottom);
    log_keys("range", range);
    log_keys("sigma", sigma);
    log_keys("zero", zero);
    log_keys("act", act);
    log_keys("rapid", rapid);
}

static void cols_off(void) {
    for (int c = 0; c < COLS; c++) {
        gpio_pin_set_dt(&cols[c], 0);
    }
}

/* Look again once the time is up: the thread may have been preempted meanwhile */
static bool saadc_wait(nrf_saadc_event_t event, uint32_t timeout_us) {
    uint32_t start = k_cycle_get_32();

    while (!nrf_saadc_event_check(NRF_SAADC, event)) {
        if (k_cyc_to_us_floor32(k_cycle_get_32() - start) > timeout_us) {
            return nrf_saadc_event_check(NRF_SAADC, event);
        }
    }
    return true;
}

/*
 * How the SAADC reads a row. Oversampling in a scan needs every channel to
 * burst through its samples (one setting for all of them on the nRF54L).
 */
static const nrf_saadc_channel_config_t row_channel = {
#if defined(CONFIG_SOC_SERIES_NRF54L)
    /* No VDD reference: the internal 0.9 V with gain 1/3 makes full scale 2.7 V */
    .gain = NRF_SAADC_GAIN1_3,
    .reference = NRF_SAADC_REFERENCE_INTERNAL,
    .acq_time = 2000 / 125 - 1, /* 2 us */
    .conv_time = 2000 / 250 - 1, /* 2 us, the longest */
#else
    /* VDD/4 with gain 1/4 makes full scale VDD, which feeds the sensors too: ratiometric */
    .gain = NRF_SAADC_GAIN1_4,
    .reference = NRF_SAADC_REFERENCE_VDD4,
    .acq_time = NRF_SAADC_ACQTIME_3US,
    .burst = OVERSAMPLE > 1 ? NRF_SAADC_BURST_ENABLED : NRF_SAADC_BURST_DISABLED,
#endif
    .mode = NRF_SAADC_MODE_SINGLE_ENDED,
};

/* Off, with no channel set up and nothing left of a failed scan */
static void saadc_reset(void) {
#if defined(CONFIG_SOC_SERIES_NRF54L)
    if (nrf_saadc_enable_check(NRF_SAADC)) {
        nrf_saadc_event_clear(NRF_SAADC, NRF_SAADC_EVENT_STOPPED);
        nrf_saadc_task_trigger(NRF_SAADC, NRF_SAADC_TASK_STOP);
        saadc_wait(NRF_SAADC_EVENT_STOPPED, TASK_TIMEOUT_US);
    }
    /* Twice: nRF54L erratum 101 */
    nrf_saadc_disable(NRF_SAADC);
    nrf_saadc_disable(NRF_SAADC);
    nrf_saadc_int_disable(NRF_SAADC, NRF_SAADC_INT_END);
    for (int r = 0; r < ROWS; r++) {
        nrf_saadc_channel_input_set(NRF_SAADC, r, NRF_SAADC_INPUT_DISABLED,
                                    NRF_SAADC_INPUT_DISABLED);
    }
#else
    nrf_saadc_disable(NRF_SAADC);
    /* Workaround for nRF52840 errata 241 and 276, see saadc_init() */
    uint32_t keep0 = *(volatile uint32_t *)0x40007640ul;
    uint32_t keep1 = *(volatile uint32_t *)0x40007644ul;
    uint32_t keep2 = *(volatile uint32_t *)0x40007648ul;
    *(volatile uint32_t *)0x40007FFCul = 0ul;
    (void)*(volatile uint32_t *)0x40007FFCul;
    *(volatile uint32_t *)0x40007FFCul = 1ul;
    *(volatile uint32_t *)0x40007640ul = keep0;
    *(volatile uint32_t *)0x40007644ul = keep1;
    *(volatile uint32_t *)0x40007648ul = keep2;
#endif
}

/*
 * Resets and calibrates the SAADC, then sets up one channel per row.
 *
 * Calibration can leave samples behind that the next START writes first.
 * Without a STOP, every reading after that lands on the next key for good.
 * So, as in nrfx, a scratch buffer takes them and a STOP drops the rest.
 * Stopping or disabling the SAADC with several channels on leaves ~0.4 mA
 * flowing (nRF52840 errata 241 and 276), so this all happens before any
 * channel is set up, and the scan never stops it.
 */
static int saadc_init(void) {
    saadc_reset();

    nrf_saadc_resolution_set(NRF_SAADC, NRF_SAADC_RESOLUTION_12BIT);
    nrf_saadc_enable(NRF_SAADC);

    nrf_saadc_event_clear(NRF_SAADC, NRF_SAADC_EVENT_CALIBRATEDONE);
    nrf_saadc_task_trigger(NRF_SAADC, NRF_SAADC_TASK_CALIBRATEOFFSET);
    if (!saadc_wait(NRF_SAADC_EVENT_CALIBRATEDONE, CALIBRATE_TIMEOUT_US)) {
        return -ETIMEDOUT;
    }

    nrf_saadc_buffer_init(NRF_SAADC, hall.scratch, ARRAY_SIZE(hall.scratch));
    nrf_saadc_event_clear(NRF_SAADC, NRF_SAADC_EVENT_STARTED);
    nrf_saadc_task_trigger(NRF_SAADC, NRF_SAADC_TASK_START);
    if (!saadc_wait(NRF_SAADC_EVENT_STARTED, TASK_TIMEOUT_US)) {
        return -ETIMEDOUT;
    }
    nrf_saadc_event_clear(NRF_SAADC, NRF_SAADC_EVENT_STOPPED);
    nrf_saadc_task_trigger(NRF_SAADC, NRF_SAADC_TASK_STOP);
    if (!saadc_wait(NRF_SAADC_EVENT_STOPPED, TASK_TIMEOUT_US)) {
        return -ETIMEDOUT;
    }

    nrf_saadc_oversample_set(NRF_SAADC, LOG2(OVERSAMPLE));
#if defined(CONFIG_SOC_SERIES_NRF54L)
    nrf_saadc_burst_set(NRF_SAADC,
                        OVERSAMPLE > 1 ? NRF_SAADC_BURST_ENABLED : NRF_SAADC_BURST_DISABLED);
#endif
    for (int r = 0; r < ROWS; r++) {
        nrf_saadc_channel_init(NRF_SAADC, r, &row_channel);
        nrf_saadc_channel_input_set(NRF_SAADC, r, nrfx_saadc_ain_get(row_inputs[r]),
                                    NRF_SAADC_INPUT_DISABLED);
    }

    nrf_saadc_event_clear(NRF_SAADC, NRF_SAADC_EVENT_END);
    nrf_saadc_int_enable(NRF_SAADC, NRF_SAADC_INT_END);
    return 0;
}

/* Column c on, and its rows sampled once the settle time is up (SCAN_TIMER -> PPI -> SAMPLE) */
static void start_column(int c) {
    nrf_saadc_buffer_init(NRF_SAADC, &hall.samples[c * ROWS], ROWS);
    nrf_saadc_task_trigger(NRF_SAADC, NRF_SAADC_TASK_START);
    gpio_pin_set_dt(&cols[c], 1);
    nrf_timer_event_clear(SCAN_TIMER, NRF_TIMER_EVENT_COMPARE0);
    nrf_timer_task_trigger(SCAN_TIMER, NRF_TIMER_TASK_START);
}

/* Hands a finished scan to the thread. In interrupt context */
static void scan_finished(int err) {
    K_SPINLOCK(&hall.ready_lock) {
        if (hall.fresh) {
            atomic_inc(&hall.missed);
        }
        if (err) {
            hall.scan_err = err;
        } else {
            for (int c = 0; c < COLS; c++) {
                for (int r = 0; r < ROWS; r++) {
                    hall.ready[KEY_INDEX(r, c)] = MAX(hall.samples[c * ROWS + r], 0);
                }
            }
        }
        hall.done_at = k_cycle_get_32();
        hall.scan_us = k_cyc_to_us_floor32(hall.done_at - hall.scan_start);
        hall.fresh = true;
    }
    k_sem_give(&hall.scan_done);
}

/* Starts a scan, unless the last one still runs. In the system timer's interrupt */
static void scan_tick(struct k_timer *timer) {
    if (hall.scan_col < COLS) {
        atomic_inc(&hall.missed);
        return;
    }
    hall.scan_start = k_cycle_get_32();
    hall.scan_col = 0;
    start_column(0);
}

/* A column's rows are in: that column off, then the next one on or the scan done */
static void saadc_isr(const void *arg) {
    nrf_saadc_event_clear(NRF_SAADC, NRF_SAADC_EVENT_END);

    int c = hall.scan_col;
    if (c >= COLS) {
        return;
    }

    gpio_pin_set_dt(&cols[c], 0);

    /* Full before this column's SAMPLE, or before its last row: readings on the wrong keys */
    if (!nrf_timer_event_check(SCAN_TIMER, NRF_TIMER_EVENT_COMPARE0) ||
        nrf_saadc_busy_check(NRF_SAADC)) {
        k_timer_stop(&hall.tick);
        hall.scan_col = COLS;
        scan_finished(-EIO);
        return;
    }

    hall.scan_col = ++c;
    if (c < COLS) {
        start_column(c);
    } else {
        scan_finished(0);
    }
}

static void scans_start(void) {
    k_timer_start(&hall.tick, K_USEC(hall.period_us), K_USEC(hall.period_us));
}

/*
 * Stops the scans, cuts short the one running and resets the SAADC, so
 * nothing of it reaches the next scan. Scans start again unless suspended.
 * Called with the lock held.
 */
static void scans_reset(void) {
    k_timer_stop(&hall.tick);
    hall.scan_col = COLS;
    nrf_timer_task_trigger(SCAN_TIMER, NRF_TIMER_TASK_STOP);
    nrf_timer_task_trigger(SCAN_TIMER, NRF_TIMER_TASK_CLEAR);
    cols_off();
    /* If this fails too, so does the next scan */
    saadc_init();

    K_SPINLOCK(&hall.ready_lock) {
        hall.fresh = false;
        hall.scan_err = 0;
    }
    k_sem_reset(&hall.scan_done);

    if (!hall.suspended) {
        scans_start();
    }
}

#if CONFIG_KSCAN_HALL_MATRIX_RAW_DUMP_MS > 0
static void dump_scan_time(uint32_t scan_us, uint32_t after_us);
#endif

#if IS_ENABLED(CONFIG_THIRZY_SCAN_VOLTAGE)

/* An input read asked for by another thread, done by the scan thread */
static K_MUTEX_DEFINE(input_lock);
static K_SEM_DEFINE(input_done, 0, 1);
static atomic_t input_wanted;
static uint8_t input_pin;
static int input_result;
static int16_t input_samples[ROWS + 1];

/*
 * One reading of an input outside the matrix, in mV at the pin. The scans
 * pause for it, every column off, and the input is a fourth channel next to
 * the rows: one channel alone with BURST on loses its events (erratum 212).
 * Internal 0.6 V reference, gain 1/3: 0-1.8 V. 40 us acquisition covers a
 * source of up to 800 kOhm, such as the XIAO's battery divider (338 kOhm).
 * Called with the lock held.
 */
static int read_input_mv(uint8_t input) {
    k_timer_stop(&hall.tick);
    for (int i = 0; i < 10 && hall.scan_col < COLS; i++) {
        k_sleep(K_USEC(200));
    }
    if (hall.scan_col < COLS) {
        scans_reset();
        return -EBUSY;
    }

    const nrf_saadc_channel_config_t channel = {
        .resistor_p = NRF_SAADC_RESISTOR_DISABLED,
        .resistor_n = NRF_SAADC_RESISTOR_DISABLED,
        .gain = NRF_SAADC_GAIN1_3,
        .reference = NRF_SAADC_REFERENCE_INTERNAL,
        .acq_time = NRF_SAADC_ACQTIME_40US,
        .mode = NRF_SAADC_MODE_SINGLE_ENDED,
        .burst = OVERSAMPLE > 1 ? NRF_SAADC_BURST_ENABLED : NRF_SAADC_BURST_DISABLED,
    };

    nrf_saadc_channel_init(NRF_SAADC, ROWS, &channel);
    nrf_saadc_channel_input_set(NRF_SAADC, ROWS, nrfx_saadc_ain_get(input),
                                NRF_SAADC_INPUT_DISABLED);
    nrf_saadc_int_disable(NRF_SAADC, NRF_SAADC_INT_END);
    nrf_saadc_buffer_init(NRF_SAADC, input_samples, ARRAY_SIZE(input_samples));
    nrf_saadc_event_clear(NRF_SAADC, NRF_SAADC_EVENT_STARTED);
    nrf_saadc_event_clear(NRF_SAADC, NRF_SAADC_EVENT_END);
    nrf_saadc_task_trigger(NRF_SAADC, NRF_SAADC_TASK_START);

    bool read = saadc_wait(NRF_SAADC_EVENT_STARTED, TASK_TIMEOUT_US);
    if (read) {
        nrf_saadc_task_trigger(NRF_SAADC, NRF_SAADC_TASK_SAMPLE);
        read = saadc_wait(NRF_SAADC_EVENT_END, INPUT_READ_TIMEOUT_US);
    }

    nrf_saadc_channel_input_set(NRF_SAADC, ROWS, NRF_SAADC_INPUT_DISABLED,
                                NRF_SAADC_INPUT_DISABLED);
    nrf_saadc_event_clear(NRF_SAADC, NRF_SAADC_EVENT_END);
    nrf_saadc_int_enable(NRF_SAADC, NRF_SAADC_INT_END);

    if (!read) {
        scans_reset();
        return -ETIMEDOUT;
    }
    scans_start();
    return MAX(input_samples[ROWS], 0) * 1800 / 4096;
}

int thirzy_hall_matrix_read_input_mv(uint8_t input) {
    k_mutex_lock(&input_lock, K_FOREVER);
    k_sem_reset(&input_done);
    input_pin = input;
    atomic_set(&input_wanted, 1);

    int mv = k_sem_take(&input_done, K_MSEC(INPUT_WAIT_MS)) ? -EAGAIN : input_result;
    if (mv == -EAGAIN) {
        atomic_set(&input_wanted, 0);
    }
    k_mutex_unlock(&input_lock);
    return mv;
}

#endif /* IS_ENABLED(CONFIG_THIRZY_SCAN_VOLTAGE) */

/*
 * Waits for the next scan and takes its readings into raw[]. Returns with
 * the lock held, also on failure: -EAGAIN while suspended, or a failed scan
 * (-EIO: out of step), after which the scans are reset.
 */
static int next_scan(void) {
    for (;;) {
        bool done =
            k_sem_take(&hall.scan_done, K_USEC(hall.period_us + SCAN_TIMEOUT_MS * 1000)) == 0;

        k_mutex_lock(&hall.lock, K_FOREVER);
        if (hall.suspended) {
            return -EAGAIN;
        }

        int err = done ? 0 : -ETIMEDOUT;
        bool fresh = false;
        uint32_t scan_us = 0, after_us = 0;

        K_SPINLOCK(&hall.ready_lock) {
            if (done) {
                err = hall.scan_err;
            }
            fresh = hall.fresh;
            if (!err && fresh) {
                memcpy(hall.raw, hall.ready, sizeof(hall.raw));
                hall.fresh = false;
                scan_us = hall.scan_us;
                after_us = k_cyc_to_us_floor32(k_cycle_get_32() - hall.done_at);
            }
        }

        if (err) {
            scans_reset();
            return err;
        }
        if (fresh) {
#if CONFIG_KSCAN_HALL_MATRIX_RAW_DUMP_MS > 0
            dump_scan_time(scan_us, after_us);
#endif
            return 0;
        }

        /* Woken by a scan that was already taken along with a newer one */
        k_mutex_unlock(&hall.lock);
    }
}

/* SCAN_TIMER (one shot of SETTLE_US, 1 us ticks), a PPI channel and the SAADC interrupt */
static int scan_hw_setup(void) {
    nrfx_gppi_handle_t ppi;

    /* The prescaler only changes while stopped */
    nrf_timer_task_trigger(SCAN_TIMER, NRF_TIMER_TASK_STOP);
    nrf_timer_task_trigger(SCAN_TIMER, NRF_TIMER_TASK_CLEAR);
    nrf_timer_mode_set(SCAN_TIMER, NRF_TIMER_MODE_TIMER);
    nrf_timer_bit_width_set(SCAN_TIMER, NRF_TIMER_BIT_WIDTH_16);
    nrf_timer_prescaler_set(SCAN_TIMER, 4);
    nrf_timer_cc_set(SCAN_TIMER, NRF_TIMER_CC_CHANNEL0, SETTLE_US);
    nrf_timer_shorts_enable(SCAN_TIMER, NRF_TIMER_SHORT_COMPARE0_STOP_MASK |
                                            NRF_TIMER_SHORT_COMPARE0_CLEAR_MASK);

    int err = nrfx_gppi_conn_alloc(
        nrf_timer_event_address_get(SCAN_TIMER, NRF_TIMER_EVENT_COMPARE0),
        nrf_saadc_task_address_get(NRF_SAADC, NRF_SAADC_TASK_SAMPLE), &ppi);
    if (err) {
        LOG_ERR("No PPI channel free (%d)", err);
        return err;
    }
    nrfx_gppi_conn_enable(ppi);

    hall.scan_col = COLS;
    IRQ_CONNECT(DT_IRQN(ADC_NODE), DT_IRQ(ADC_NODE, priority), saadc_isr, NULL, 0);
    irq_enable(DT_IRQN(ADC_NODE));

    return 0;
}

/*
 * Averages a few scans into a new rest for every key and forgets the
 * learned ranges. A key held down meanwhile is released, but keeps a wrong
 * rest until the next time, as at boot. Takes the lock per scan.
 */
static int measure_rest(void) {
    uint32_t sum[KEYS] = {0};

    for (int i = 0; i < REST_DISCARD + REST_SAMPLES; i++) {
        int err = next_scan();
        k_mutex_unlock(&hall.lock);

        if (err) {
            return err;
        }

        if (i >= REST_DISCARD) {
            for (int k = 0; k < KEYS; k++) {
                sum[k] += hall.raw[k];
            }
        }
    }

    k_mutex_lock(&hall.lock, K_FOREVER);
    int64_t now = k_uptime_get();

    for (int k = 0; k < KEYS; k++) {
        hall_key_reset(&hall.keys, k, sum[k] / REST_SAMPLES, now);
    }

    log_calibration();
    k_mutex_unlock(&hall.lock);

    return 0;
}

void thirzy_hall_matrix_recalibrate(void) { atomic_set(&hall.recalibrate, 1); }

/* This half's key at a keymap position, or -1 */
static int position_key(uint32_t position) {
    if (position >= ARRAY_SIZE(transform_map)) {
        return -1;
    }

    int row = (int)(transform_map[position] >> 8) - DT_PROP(TRANSFORM, row_offset);
    int col = (int)(transform_map[position] & 0xff) - DT_PROP(TRANSFORM, col_offset);

    return row < 0 || row >= ROWS || col < 0 || col >= COLS ? -1 : KEY_INDEX(row, col);
}

int thirzy_hall_matrix_position_depth(uint32_t position) {
    int k = position_key(position);

    return k < 0 ? -1 : (int)atomic_get(&depth[k]);
}

static void set_value(atomic_t *want, uint32_t position, int value) {
    int k = position_key(position);

    value = CLAMP(value, -1, 99);
    if (k >= 0 && atomic_set(&want[k], value) != value) {
        atomic_set(&settings_changed, 1);
    }
}

void thirzy_hall_matrix_set_actuation(uint32_t position, int percent) {
    set_value(want_actuation, position, percent);
}

void thirzy_hall_matrix_set_rapid_trigger(uint32_t position, int percent) {
    set_value(want_rapid, position, percent);
}

void thirzy_hall_matrix_set_rapid_trigger_always(uint32_t position, int always) {
    set_value(want_rapid_always, position, always);
}

void thirzy_hall_matrix_set_socd_pair(uint32_t position, int pair) {
    set_value(want_socd, position, pair);
}

/* Each key's settings as asked for */
static void apply_settings(void) {
    for (int k = 0; k < KEYS; k++) {
        int percent = (int)atomic_get(&want_actuation[k]);

        hall_key_set_actuation(&hall.keys, k, percent < 0 ? DEFAULT_ACTUATION_PERCENT : percent);

        int always = (int)atomic_get(&want_rapid_always[k]);

        percent = (int)atomic_get(&want_rapid[k]);
        hall_key_set_rapid_trigger(&hall.keys, k, percent < 0 ? DEFAULT_RAPID_PERCENT : percent,
                                   always < 0 ? DEFAULT_RAPID_ALWAYS : always);
        hall_key_set_socd(&hall.keys, k, MAX((int)atomic_get(&want_socd[k]), 0));
    }
}

/*
 * Called with the lock held, before the scan's presses go out: ZMK handles a
 * press at once, on a higher-priority thread, and &amv reads its depth then.
 * Keys above their release depth count as 0.
 */
static void update_depths(void) {
    for (int k = 0; k < KEYS; k++) {
        const struct hall_key *key = &key_state[k];
        int32_t d = key->dir * ((int32_t)hall.raw[k] - key->rest);

        atomic_set(&depth[k], !key->dead && !key->no_switch && d > key->release_at
                                  ? hall_key_net_depth(&hall.keys, k, hall.raw[k])
                                  : 0);
    }
}

static void recalibrate(void) {
    k_sleep(K_MSEC(RECALIBRATE_DELAY_MS));

    LOG_INF("Recalibrating: measuring rest again, bottom-outs forgotten");
    int err = measure_rest();
    if (err) {
        LOG_ERR("Recalibration failed (%d)", err);
        return;
    }

#if IS_ENABLED(CONFIG_THIRZY_INDICATOR)
    thirzy_indicate(THIRZY_SIGNAL_DONE);
#endif
#if IS_ENABLED(CONFIG_SETTINGS)
    /* Deliberate, so saved right away, forgotten ranges included */
    save_soon();
#endif
}

#if IS_ENABLED(CONFIG_SETTINGS)

#define STORED_VERSION 1
#define STORED_LEARNED BIT(0)

struct stored_key {
    uint16_t range;
    int8_t dir;
    uint8_t flags;
} __packed;

struct stored {
    uint8_t version;
    uint8_t keys;
    struct stored_key key[KEYS];
} __packed;

/* Each sensor's own zero field (0: not measured), kept apart so the ranges stay readable */
#define STORED_ZERO_VERSION 1

struct stored_zero {
    uint8_t version;
    uint8_t keys;
    uint16_t zero[KEYS];
} __packed;

/* Filled by the settings loader, then read once by the scan thread */
static struct stored stored;
static atomic_t stored_ready;
static struct stored_zero stored_zero;
static atomic_t stored_zero_ready;

static void save_calibration(struct k_work *work) {
    struct stored blob = {.version = STORED_VERSION, .keys = KEYS};
    struct stored_zero zeros = {.version = STORED_ZERO_VERSION, .keys = KEYS};

    k_mutex_lock(&hall.lock, K_FOREVER);
    for (int k = 0; k < KEYS; k++) {
        struct hall_key *key = &key_state[k];

        blob.key[k] = (struct stored_key){
            .range = key->range,
            .dir = key->dir,
            .flags = key->learned ? STORED_LEARNED : 0,
        };
        key->saved_range = key->range;
        zeros.zero[k] = key->zero;
    }
    k_mutex_unlock(&hall.lock);

    int err = settings_save_one("hall/cal", &blob, sizeof(blob));
    if (!err) {
        err = settings_save_one("hall/zero", &zeros, sizeof(zeros));
    }
    if (err) {
        LOG_ERR("Saving the calibration failed (%d)", err);
    } else {
        LOG_INF("Calibration saved");
    }
}

static K_WORK_DELAYABLE_DEFINE(save_work, save_calibration);

static void save_soon(void) { k_work_reschedule(&save_work, K_SECONDS(1)); }

static void schedule_save(struct hall_keys *hk, bool soon) {
    if (soon) {
        save_soon();
        return;
    }
    /* A pending save keeps its time, so a typing session saves once */
    k_work_schedule(&save_work, K_SECONDS(CONFIG_KSCAN_HALL_MATRIX_SAVE_DELAY_S));
}

/* Stored ranges, for the keys whose magnet still faces the same way */
static void apply_stored(void) {
    if (stored.version != STORED_VERSION || stored.keys != KEYS) {
        LOG_WRN("Ignoring the stored calibration (version %d, %d keys)", stored.version,
                stored.keys);
        return;
    }

    for (int k = 0; k < KEYS; k++) {
        const struct stored_key *s = &stored.key[k];

        if (!(s->flags & STORED_LEARNED) || key_state[k].dead || key_state[k].no_switch) {
            continue;
        }
        if (s->dir != key_state[k].dir) {
            LOG_INF("K%d: magnet turned around since calibration, learning again", k + 1);
            continue;
        }

        hall_key_set_range(&hall.keys, k, s->range);
    }

    LOG_INF("Stored calibration loaded");
    log_calibration();
}

static void apply_stored_zero(void) {
    if (stored_zero.version != STORED_ZERO_VERSION || stored_zero.keys != KEYS) {
        LOG_WRN("Ignoring the stored zero fields (version %d, %d keys)", stored_zero.version,
                stored_zero.keys);
        return;
    }

    for (int k = 0; k < KEYS; k++) {
        if (stored_zero.zero[k]) {
            hall_key_set_zero(&hall.keys, k, stored_zero.zero[k]);
        }
    }
}

static int settings_set(const char *name, size_t len, settings_read_cb read_cb, void *cb_arg) {
    const char *next;

    if (settings_name_steq(name, "zero", &next) && !next) {
        if (len != sizeof(stored_zero)) {
            LOG_WRN("Ignoring the stored zero fields (%zu bytes, expected %zu)", len,
                    sizeof(stored_zero));
            return 0;
        }

        int rc = read_cb(cb_arg, &stored_zero, sizeof(stored_zero));
        if (rc < 0) {
            return rc;
        }

        atomic_set(&stored_zero_ready, 1);
        return 0;
    }

    if (!settings_name_steq(name, "cal", &next) || next) {
        return -ENOENT;
    }

    if (len != sizeof(stored)) {
        LOG_WRN("Ignoring the stored calibration (%zu bytes, expected %zu)", len, sizeof(stored));
        return 0;
    }

    int rc = read_cb(cb_arg, &stored, sizeof(stored));
    if (rc < 0) {
        return rc;
    }

    atomic_set(&stored_ready, 1);
    return 0;
}

SETTINGS_STATIC_HANDLER_DEFINE(hall_matrix, "hall", NULL, settings_set, NULL, NULL);

#endif /* IS_ENABLED(CONFIG_SETTINGS) */

#if CONFIG_KSCAN_HALL_MATRIX_RAW_DUMP_MS > 0

/* Since the last dump */
static struct {
    uint16_t lo[KEYS];
    uint16_t hi[KEYS];
    int64_t next;
    /* Scan timing: scan length, how long a finished scan waited for the thread */
    uint32_t scan_sum_us;
    uint32_t scans;
    uint32_t scan_max_us;
    uint32_t after_max_us;
} dump;

static void dump_restart(void) {
    for (int k = 0; k < KEYS; k++) {
        dump.lo[k] = UINT16_MAX;
        dump.hi[k] = 0;
    }
    dump.scan_sum_us = dump.scans = dump.scan_max_us = dump.after_max_us = 0;
}

static void dump_scan_time(uint32_t scan_us, uint32_t after_us) {
    dump.scan_sum_us += scan_us;
    dump.scans++;
    dump.scan_max_us = MAX(dump.scan_max_us, scan_us);
    dump.after_max_us = MAX(dump.after_max_us, after_us);
}

/*
 * Every key's latest reading, noise (max - min since the last dump) and depth
 * (percent of travel), then the calibration (the boot log is usually missed)
 * and the scan timing
 */
static void dump_readings(int64_t now) {
    for (int k = 0; k < KEYS; k++) {
        dump.lo[k] = MIN(dump.lo[k], hall.raw[k]);
        dump.hi[k] = MAX(dump.hi[k], hall.raw[k]);
    }

    if (now < dump.next) {
        return;
    }
    dump.next = now + CONFIG_KSCAN_HALL_MATRIX_RAW_DUMP_MS;

    int32_t raw[KEYS], noise[KEYS], percent[KEYS];

    for (int k = 0; k < KEYS; k++) {
        raw[k] = hall.raw[k];
        noise[k] = dump.hi[k] - dump.lo[k];
        percent[k] = key_state[k].dead || key_state[k].no_switch
                         ? -1
                         : hall_key_depth(&hall.keys, k, raw[k]) / 10;
    }
    log_keys("raw", raw);
    log_keys("p-p", noise);
    log_keys("depth", percent);
    log_calibration();
    LOG_INF("scan  average %u us, longest %u us, processed up to %u us after, %d missed",
            dump.scans ? dump.scan_sum_us / dump.scans : 0, dump.scan_max_us, dump.after_max_us,
            (int)atomic_set(&hall.missed, 0));

    dump_restart();
}

#endif /* CONFIG_KSCAN_HALL_MATRIX_RAW_DUMP_MS > 0 */

#if CONFIG_KSCAN_HALL_MATRIX_SWEEP_LOG_MS > 0

static struct {
    uint32_t sum[KEYS];
    uint32_t scans;
    int64_t next;
} sweep;

/* Every key's average reading over the period (tenths of a count) and its depth (tenths of a percent) */
static void log_sweep(int64_t now) {
    for (int k = 0; k < KEYS; k++) {
        sweep.sum[k] += hall.raw[k];
    }
    sweep.scans++;

    if (now < sweep.next) {
        return;
    }
    sweep.next = now + CONFIG_KSCAN_HALL_MATRIX_SWEEP_LOG_MS;

    int32_t avg10[KEYS], depth10[KEYS];

    for (int k = 0; k < KEYS; k++) {
        avg10[k] = (sweep.sum[k] * 10 + sweep.scans / 2) / sweep.scans;
        depth10[k] = key_state[k].dead || key_state[k].no_switch
                         ? -1
                         : hall_key_depth(&hall.keys, k, (avg10[k] + 5) / 10);
        sweep.sum[k] = 0;
    }
    sweep.scans = 0;

    log_keys("avg10", avg10);
    log_keys("dep10", depth10);
}

#endif /* CONFIG_KSCAN_HALL_MATRIX_SWEEP_LOG_MS > 0 */

#if CONFIG_KSCAN_HALL_MATRIX_DEPTH_LOG_MS > 0

/* Each key's deepest depth while pressed since the last line, in tenths of a percent */
static int32_t depth_peak[KEYS];
static int64_t next_depth_log;

/* "down K5 63% K12 88%": how deep the keys pressed since the last line went */
static void log_depths(int64_t now) {
    for (int k = 0; k < KEYS; k++) {
        if (key_state[k].pressed) {
            depth_peak[k] = MAX(depth_peak[k], (int32_t)atomic_get(&depth[k]));
        }
    }

    if (now < next_depth_log) {
        return;
    }
    next_depth_log = now + CONFIG_KSCAN_HALL_MATRIX_DEPTH_LOG_MS;

    /* Room for every key at 100% */
    char line[200];
    int len = 0;

    for (int k = 0; k < KEYS; k++) {
        if (depth_peak[k] > 0) {
            len += snprintk(line + len, sizeof(line) - len, " K%d %d%%", k + 1, depth_peak[k] / 10);
            depth_peak[k] = 0;
        }
    }
    if (len > 0) {
        LOG_INF("down%s", line);
    }
}

#endif /* CONFIG_KSCAN_HALL_MATRIX_DEPTH_LOG_MS > 0 */

#if IS_ENABLED(CONFIG_KSCAN_HALL_MATRIX_STROKE_LOG)

#define STROKE_SAMPLES 64
/* A stroke ends after this many scans back up */
#define STROKE_END 20

static struct {
    uint16_t raw[STROKE_SAMPLES];
    int64_t start;
    uint8_t count;
    uint8_t up; /* scans in a row near rest */
    bool active;
} strokes[KEYS];

/* "stroke K5 @81234 8a18b2...": when the first scan was (ms), then each scan's reading in hex */
static void log_stroke(int k) {
    static char line[32 + 3 * STROKE_SAMPLES];
    int len = snprintk(line, sizeof(line), "stroke K%d @%u ", k + 1, (uint32_t)strokes[k].start);

    for (int i = 0; i < strokes[k].count; i++) {
        len += snprintk(line + len, sizeof(line) - len, "%03x", strokes[k].raw[i]);
    }
    LOG_INF("%s", line);
    strokes[k].count = 0;
}

/* Every scan of each key from ~13% down until it's back up */
static void record_strokes(int64_t now) {
    for (int k = 0; k < KEYS; k++) {
        const struct hall_key *key = &key_state[k];
        bool down = !key->dead && !key->no_switch &&
                    key->dir * ((int32_t)hall.raw[k] - key->rest) > key->range / 20;

        if (down) {
            strokes[k].active = true;
            strokes[k].up = 0;
        } else if (!strokes[k].active) {
            continue;
        } else if (++strokes[k].up >= STROKE_END) {
            strokes[k].active = false;
        }

        if (strokes[k].count == 0) {
            strokes[k].start = now;
        }
        strokes[k].raw[strokes[k].count++] = hall.raw[k];
        if (strokes[k].count == STROKE_SAMPLES || !strokes[k].active) {
            log_stroke(k);
        }
    }
}

#endif /* IS_ENABLED(CONFIG_KSCAN_HALL_MATRIX_STROKE_LOG) */

static void scan_thread(void *p1, void *p2, void *p3) {
    /* The only calibration: slow offset drift looks like rest drift, which the keys follow */
    int err = saadc_init();
    if (err) {
        LOG_ERR("SAADC setup failed (%d)", err);
    }

    k_mutex_lock(&hall.lock, K_FOREVER);
    hall.period_us = ACTIVE_PERIOD_US;
    if (!hall.suspended) {
        scans_start();
    }
    k_mutex_unlock(&hall.lock);

    while ((err = measure_rest()) != 0) {
        LOG_ERR("Measuring rest failed (%d), trying again", err);
        k_sleep(K_SECONDS(1));
    }

#if CONFIG_KSCAN_HALL_MATRIX_RAW_DUMP_MS > 0
    dump_restart();
#endif

    for (;;) {
        err = next_scan();
        if (err == -EAGAIN) {
            k_mutex_unlock(&hall.lock);
            k_sem_take(&hall.resume, K_FOREVER);
            continue;
        }

        int64_t now = k_uptime_get();

#if IS_ENABLED(CONFIG_SETTINGS)
        if (atomic_cas(&stored_zero_ready, 1, 0)) {
            apply_stored_zero();
        }
        if (atomic_cas(&stored_ready, 1, 0)) {
            apply_stored();
        }
#endif

        if (atomic_cas(&settings_changed, 1, 0)) {
            apply_settings();
        }

        if (!err) {
            update_depths();
            bool any_down = hall_keys_process(&hall.keys, hall.raw, now);
#if CONFIG_KSCAN_HALL_MATRIX_RAW_DUMP_MS > 0
            dump_readings(now);
#endif
#if CONFIG_KSCAN_HALL_MATRIX_DEPTH_LOG_MS > 0
            log_depths(now);
#endif
#if CONFIG_KSCAN_HALL_MATRIX_SWEEP_LOG_MS > 0
            log_sweep(now);
#endif
#if IS_ENABLED(CONFIG_KSCAN_HALL_MATRIX_STROKE_LOG)
            record_strokes(now);
#endif
            bool idle = !any_down && now - hall.keys.last_change >= IDLE_TIMEOUT_MS;
            uint32_t period = idle ? IDLE_PERIOD_US : ACTIVE_PERIOD_US;
            if (period != hall.period_us) {
                hall.period_us = period;
                scans_start();
            }
        } else if (now >= hall.next_error_log) {
            LOG_ERR("Scan failed (%d), SAADC reset", err);
            hall.next_error_log = now + ERROR_LOG_PERIOD_MS;
        }

#if IS_ENABLED(CONFIG_THIRZY_SCAN_VOLTAGE)
        if (atomic_cas(&input_wanted, 1, 0)) {
            input_result = read_input_mv(input_pin);
            k_sem_give(&input_done);
        }
#endif

        k_mutex_unlock(&hall.lock);

        if (atomic_cas(&hall.recalibrate, 1, 0)) {
            recalibrate();
        }
    }
}

K_KERNEL_STACK_DEFINE(scan_stack, CONFIG_KSCAN_HALL_MATRIX_THREAD_STACK_SIZE);
static struct k_thread scan_thread_data;

#if IS_ENABLED(CONFIG_PM_DEVICE)

static int hall_pm_action(const struct device *dev, enum pm_device_action action) {
    switch (action) {
    case PM_DEVICE_ACTION_SUSPEND:
        k_mutex_lock(&hall.lock, K_FOREVER);
        hall.suspended = true;
        scans_reset();
        k_mutex_unlock(&hall.lock);
        return 0;

    case PM_DEVICE_ACTION_RESUME:
        k_mutex_lock(&hall.lock, K_FOREVER);
        hall.suspended = false;
        scans_start();
        k_mutex_unlock(&hall.lock);
        k_sem_give(&hall.resume);
        return 0;

    default:
        return -ENOTSUP;
    }
}

#endif /* IS_ENABLED(CONFIG_PM_DEVICE) */

static int hall_init(const struct device *dev) {
    hall.dev = dev;

    /* First of all, every column off. Their pull-downs hold them off until now */
    for (int c = 0; c < COLS; c++) {
        if (!gpio_is_ready_dt(&cols[c])) {
            LOG_ERR("COL%d: GPIO not ready", c + 1);
            return -ENODEV;
        }

        int err = gpio_pin_configure_dt(&cols[c], GPIO_OUTPUT_INACTIVE);
        if (err) {
            LOG_ERR("COL%d: GPIO setup failed (%d)", c + 1, err);
            return err;
        }
    }

    k_sem_init(&hall.scan_done, 0, 1);
    k_timer_init(&hall.tick, scan_tick, NULL);
    int err = scan_hw_setup();
    if (err) {
        return err;
    }
    LOG_INF("SAADC: %d conversion(s) averaged per reading", OVERSAMPLE);

    for (int k = 0; k < KEYS; k++) {
        atomic_set(&want_actuation[k], -1);
    }
    init_socd_modes();
    apply_settings();

    k_mutex_init(&hall.lock);
    k_sem_init(&hall.resume, 0, 1);

    k_thread_create(&scan_thread_data, scan_stack, K_KERNEL_STACK_SIZEOF(scan_stack), scan_thread,
                    NULL, NULL, NULL, CONFIG_KSCAN_HALL_MATRIX_THREAD_PRIORITY, 0, K_NO_WAIT);
    k_thread_name_set(&scan_thread_data, "kscan_hall");

    return 0;
}

PM_DEVICE_DT_INST_DEFINE(0, hall_pm_action);

DEVICE_DT_INST_DEFINE(0, hall_init, PM_DEVICE_DT_INST_GET(0), NULL, NULL, POST_KERNEL,
                      CONFIG_INPUT_INIT_PRIORITY, NULL);
