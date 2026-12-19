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
 * row in one SAADC scan and turns the column off again. The wait is a busy
 * wait: it is shorter than a kernel tick, and a column left on longer costs
 * more current than the CPU does. A thread repeats the scan at the active
 * rate while keys are in use and at the idle rate otherwise. Analog keys
 * can't raise an interrupt, so the scan never stops: there is no sleep.
 *
 * hall_keys.c turns readings into presses, with a calibration per key:
 * - direction: which way the reading moves on a press. A released key reads
 *   above zero field with the magnet's north pole down, below it with south.
 * - rest: the released reading. Measured at boot, then corrected whenever a
 *   released key holds still (drift, a key held at boot).
 * - range: the reading change at bottom-out, learned from the deepest press
 *   and kept in settings. Until a key has bottomed out, range-min stands in.
 * Every key presses at the same depth. A dipole model of the magnet (field
 * ~ 1/distance^3) turns that depth into a share of the range that is the
 * same for every key, so a stronger or weaker magnet only scales it.
 *
 * SPDX-License-Identifier: MIT
 */

#define DT_DRV_COMPAT thirzy_kscan_hall_matrix

#include <zephyr/device.h>
#include <zephyr/devicetree.h>
#include <zephyr/drivers/adc.h>
#include <zephyr/drivers/gpio.h>
#include <zephyr/drivers/kscan.h>
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>
#include <zephyr/pm/device.h>
#include <zephyr/settings/settings.h>
#include <zephyr/sys/atomic.h>
#include <zephyr/sys/printk.h>
#include <zephyr/sys/util.h>

#include <thirzy/hall_matrix.h>

#include "hall_keys.h"

LOG_MODULE_REGISTER(kscan_hall_matrix, CONFIG_KSCAN_HALL_MATRIX_LOG_LEVEL);

BUILD_ASSERT(DT_NUM_INST_STATUS_OKAY(DT_DRV_COMPAT) == 1, "Exactly one Hall matrix is supported");

#define NODE DT_DRV_INST(0)

#define ROWS DT_PROP_LEN(NODE, io_channels)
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
#define TRAVEL_UM DT_PROP(NODE, travel_um)
#define MAGNET_UM DT_PROP(NODE, magnet_rest_distance_um)
#define ACTUATION_UM DT_PROP(NODE, actuation_um)
#define HYSTERESIS_UM DT_PROP(NODE, release_hysteresis_um)

BUILD_ASSERT(KEYS <= HALL_KEYS_MAX, "Too many keys");
BUILD_ASSERT(MAGNET_UM > TRAVEL_UM, "magnet-rest-distance-um must be longer than travel-um");
BUILD_ASSERT(ACTUATION_UM < TRAVEL_UM, "actuation-um must be shorter than travel-um");
BUILD_ASSERT(HYSTERESIS_UM > 0 && HYSTERESIS_UM < ACTUATION_UM,
             "release-hysteresis-um must be between 0 and actuation-um");
BUILD_ASSERT(DT_PROP(NODE, range_min) > 0 &&
                 DT_PROP(NODE, range_min) <= DT_PROP(NODE, range_max) &&
                 DT_PROP(NODE, range_max) <= UINT16_MAX,
             "range-min must be positive and at most range-max");

/* Measuring rest: let the first scans go, then average these */
#define REST_DISCARD 8
#define REST_SAMPLES 32

/* Recalibration first waits for the finger to leave the key */
#define RECALIBRATE_DELAY_MS 500

/* SAADC offset calibration, repeated for temperature drift */
#define ADC_CALIBRATE_PERIOD_MS (5 * 60 * 1000)

#define ERROR_LOG_PERIOD_MS 1000

static const struct gpio_dt_spec cols[] = {
    DT_FOREACH_PROP_ELEM_SEP(NODE, col_gpios, GPIO_DT_SPEC_GET_BY_IDX, (, ))};

#define ROW_ADC(node_id, prop, idx) ADC_DT_SPEC_GET_BY_IDX(node_id, idx)
static const struct adc_dt_spec rows[] = {
    DT_FOREACH_PROP_ELEM_SEP(NODE, io_channels, ROW_ADC, (, ))};

/* Keymap position to key on this half: the layout's RC(row, col), minus this half's offsets */
#define TRANSFORM DT_PHANDLE(DT_CHOSEN(zmk_physical_layout), transform)
static const uint32_t transform_map[] = DT_PROP(TRANSFORM, map);

/* Depth in um of each pressed key, 0 otherwise. Read without the lock */
static atomic_t depth_um[KEYS];

static void report(struct hall_keys *hk, int k, bool pressed);
#if IS_ENABLED(CONFIG_SETTINGS)
static void schedule_save(struct hall_keys *hk);
static void save_soon(void);
#endif

static struct hall_keys_config keys_config = {
    .zero_field = DT_PROP(NODE, zero_field),
    .range_min = DT_PROP(NODE, range_min),
    .range_max = DT_PROP(NODE, range_max),
};

static struct hall_key key_state[KEYS];

static struct {
    const struct device *dev;
    kscan_callback_t callback;
    atomic_t enabled;

    /* Held for a whole scan and whatever touches the keys */
    struct k_mutex lock;
    bool suspended;
    struct k_sem resume;
    atomic_t recalibrate;

    struct adc_sequence seq;
    int16_t samples[ROWS];
    /* Index into samples[] of each row: the SAADC orders a scan by channel id */
    uint8_t slot[ROWS];
    uint16_t raw[KEYS];
    struct hall_keys keys;

    int64_t next_adc_calibration;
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
        },
};

static void report(struct hall_keys *hk, int k, bool pressed) {
    if (atomic_get(&hall.enabled) && hall.callback) {
        hall.callback(hall.dev, KEY_ROW(k), KEY_COL(k), pressed);
    }
}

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

/* Rest (-1: no sensor output) and range (negative: the reading falls on a press) */
static void log_calibration(void) {
    int32_t values[KEYS];

    for (int k = 0; k < KEYS; k++) {
        values[k] = key_state[k].dead ? -1 : key_state[k].rest;
    }
    log_keys("rest", values);

    for (int k = 0; k < KEYS; k++) {
        values[k] = key_state[k].dir * key_state[k].range;
    }
    log_keys("range", values);
}

static void cols_off(void) {
    for (int c = 0; c < COLS; c++) {
        gpio_pin_set_dt(&cols[c], 0);
    }
}

/* SAADC offset calibration. Every column is off, so the rows just read ~0 V */
static int adc_calibrate(void) {
    hall.seq.calibrate = true;
    int err = adc_read(rows[0].dev, &hall.seq);
    hall.seq.calibrate = false;

    return err;
}

/* One pass over the matrix, a column at a time. Called with the lock held */
static int scan(void) {
    for (int c = 0; c < COLS; c++) {
        gpio_pin_set_dt(&cols[c], 1);
        k_busy_wait(SETTLE_US);
        int err = adc_read(rows[0].dev, &hall.seq);
        gpio_pin_set_dt(&cols[c], 0);

        if (err) {
            return err;
        }

        for (int r = 0; r < ROWS; r++) {
            hall.raw[KEY_INDEX(r, c)] = MAX(hall.samples[hall.slot[r]], 0);
        }
    }

    return 0;
}

/*
 * Averages a few scans into a new rest for every key and forgets the
 * learned ranges; a key held down keeps its rest. Takes the lock per scan.
 */
static int measure_rest(void) {
    uint32_t sum[KEYS] = {0};

    for (int i = 0; i < REST_DISCARD + REST_SAMPLES; i++) {
        k_mutex_lock(&hall.lock, K_FOREVER);
        int err = hall.suspended ? -EAGAIN : scan();
        k_mutex_unlock(&hall.lock);

        if (err) {
            return err;
        }

        if (i >= REST_DISCARD) {
            for (int k = 0; k < KEYS; k++) {
                sum[k] += hall.raw[k];
            }
        }

        k_sleep(K_USEC(ACTIVE_PERIOD_US));
    }

    k_mutex_lock(&hall.lock, K_FOREVER);
    int64_t now = k_uptime_get();

    for (int k = 0; k < KEYS; k++) {
        if (key_state[k].pressed) {
            hall_key_forget_range(&hall.keys, k);
        } else {
            hall_key_reset(&hall.keys, k, sum[k] / REST_SAMPLES, now);
        }
    }

    log_calibration();
    k_mutex_unlock(&hall.lock);

    return 0;
}

void thirzy_hall_matrix_recalibrate(void) { atomic_set(&hall.recalibrate, 1); }

int thirzy_hall_matrix_position_depth_um(uint32_t position) {
    if (position >= ARRAY_SIZE(transform_map)) {
        return -1;
    }

    int row = (int)(transform_map[position] >> 8) - DT_PROP(TRANSFORM, row_offset);
    int col = (int)(transform_map[position] & 0xff) - DT_PROP(TRANSFORM, col_offset);

    if (row < 0 || row >= ROWS || col < 0 || col >= COLS) {
        return -1;
    }
    return atomic_get(&depth_um[KEY_INDEX(row, col)]);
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

        atomic_set(&depth_um[k], !key->dead && d > key->release_at
                                     ? hall_depth_um(key, hall.raw[k], MAGNET_UM, TRAVEL_UM)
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

/* Filled by the settings loader, then read once by the scan thread */
static struct stored stored;
static atomic_t stored_ready;

static void save_calibration(struct k_work *work) {
    struct stored blob = {.version = STORED_VERSION, .keys = KEYS};

    k_mutex_lock(&hall.lock, K_FOREVER);
    for (int k = 0; k < KEYS; k++) {
        struct hall_key *key = &key_state[k];

        blob.key[k] = (struct stored_key){
            .range = key->range,
            .dir = key->dir,
            .flags = key->learned ? STORED_LEARNED : 0,
        };
        key->saved_range = key->range;
    }
    k_mutex_unlock(&hall.lock);

    int err = settings_save_one("hall/cal", &blob, sizeof(blob));
    if (err) {
        LOG_ERR("Saving the calibration failed (%d)", err);
    } else {
        LOG_INF("Calibration saved");
    }
}

static K_WORK_DELAYABLE_DEFINE(save_work, save_calibration);

static void schedule_save(struct hall_keys *hk) {
    /* A pending save keeps its time, so a typing session saves once */
    k_work_schedule(&save_work, K_SECONDS(CONFIG_KSCAN_HALL_MATRIX_SAVE_DELAY_S));
}

static void save_soon(void) { k_work_reschedule(&save_work, K_SECONDS(1)); }

/* Stored ranges, for the keys whose magnet still faces the same way */
static void apply_stored(void) {
    if (stored.version != STORED_VERSION || stored.keys != KEYS) {
        LOG_WRN("Ignoring the stored calibration (version %d, %d keys)", stored.version,
                stored.keys);
        return;
    }

    for (int k = 0; k < KEYS; k++) {
        const struct stored_key *s = &stored.key[k];

        if (!(s->flags & STORED_LEARNED) || key_state[k].dead) {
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

static int settings_set(const char *name, size_t len, settings_read_cb read_cb, void *cb_arg) {
    const char *next;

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

static struct {
    uint16_t lo[KEYS];
    uint16_t hi[KEYS];
    int64_t next;
} dump;

static void dump_restart(void) {
    for (int k = 0; k < KEYS; k++) {
        dump.lo[k] = UINT16_MAX;
        dump.hi[k] = 0;
    }
}

/* Latest reading, noise (max - min since the last dump) and depth of every key */
static void dump_readings(int64_t now) {
    for (int k = 0; k < KEYS; k++) {
        dump.lo[k] = MIN(dump.lo[k], hall.raw[k]);
        dump.hi[k] = MAX(dump.hi[k], hall.raw[k]);
    }

    if (now < dump.next) {
        return;
    }
    dump.next = now + CONFIG_KSCAN_HALL_MATRIX_RAW_DUMP_MS;

    int32_t raw[KEYS], noise[KEYS], depth[KEYS];

    for (int k = 0; k < KEYS; k++) {
        raw[k] = hall.raw[k];
        noise[k] = dump.hi[k] - dump.lo[k];
        depth[k] = key_state[k].dead
                       ? -1
                       : hall_depth_um(&key_state[k], raw[k], MAGNET_UM, TRAVEL_UM);
    }
    dump_restart();

    log_keys("raw", raw);
    log_keys("p-p", noise);
    log_keys("um", depth);
}

#endif /* CONFIG_KSCAN_HALL_MATRIX_RAW_DUMP_MS > 0 */

#if IS_ENABLED(CONFIG_KSCAN_HALL_MATRIX_SETTLE_SWEEP)

static const uint16_t sweep_settle_us[] = {0, 5, 10, 15, 20, 30, 40, 50, 75, 100, 150, 200};

/* Time since the column was last on, and samples per point */
static const struct {
    uint16_t gap_ms;
    uint8_t repeat;
} sweep_gaps[] = {{1, 16}, {100, 4}};

/*
 * Mean reading of each row after each settle time, per column. The readings
 * stop moving once the sensors have settled. Scanning pauses meanwhile.
 */
static void settle_sweep(void) {
    LOG_INF("Settle sweep: mean reading per row (p-p) after each settle time");

    for (int g = 0; g < ARRAY_SIZE(sweep_gaps); g++) {
        for (int c = 0; c < COLS; c++) {
            for (int s = 0; s < ARRAY_SIZE(sweep_settle_us); s++) {
                int32_t sum[ROWS] = {0};
                int16_t lo[ROWS], hi[ROWS];

                for (int r = 0; r < ROWS; r++) {
                    lo[r] = INT16_MAX;
                    hi[r] = INT16_MIN;
                }

                for (int i = 0; i < sweep_gaps[g].repeat; i++) {
                    k_sleep(K_MSEC(sweep_gaps[g].gap_ms));

                    k_mutex_lock(&hall.lock, K_FOREVER);
                    if (hall.suspended) {
                        k_mutex_unlock(&hall.lock);
                        return;
                    }
                    gpio_pin_set_dt(&cols[c], 1);
                    k_busy_wait(sweep_settle_us[s]);
                    int err = adc_read(rows[0].dev, &hall.seq);
                    gpio_pin_set_dt(&cols[c], 0);
                    k_mutex_unlock(&hall.lock);

                    if (err) {
                        LOG_ERR("Settle sweep: ADC read failed (%d)", err);
                        return;
                    }

                    for (int r = 0; r < ROWS; r++) {
                        int16_t v = hall.samples[hall.slot[r]];

                        sum[r] += v;
                        lo[r] = MIN(lo[r], v);
                        hi[r] = MAX(hi[r], v);
                    }
                }

                char line[96];
                int len = snprintk(line, sizeof(line), "COL%d gap %3d ms settle %3d us:", c + 1,
                                   sweep_gaps[g].gap_ms, sweep_settle_us[s]);

                for (int r = 0; r < ROWS && len < (int)sizeof(line); r++) {
                    len += snprintk(line + len, sizeof(line) - len, " %4d (%d)",
                                    sum[r] / sweep_gaps[g].repeat, hi[r] - lo[r]);
                }
                LOG_INF("%s", line);
            }
        }
    }

    LOG_INF("Settle sweep done");
}

#endif /* IS_ENABLED(CONFIG_KSCAN_HALL_MATRIX_SETTLE_SWEEP) */

static int64_t uptime_us(void) { return k_ticks_to_us_floor64(k_uptime_ticks()); }

static void scan_thread(void *p1, void *p2, void *p3) {
    int err = adc_calibrate();
    if (err) {
        LOG_ERR("ADC calibration failed (%d)", err);
    }
    hall.next_adc_calibration = k_uptime_get() + ADC_CALIBRATE_PERIOD_MS;

    while ((err = measure_rest()) != 0) {
        LOG_ERR("Measuring rest failed (%d), trying again", err);
        k_sleep(K_SECONDS(1));
    }

#if CONFIG_KSCAN_HALL_MATRIX_RAW_DUMP_MS > 0
    dump_restart();
#endif
#if IS_ENABLED(CONFIG_KSCAN_HALL_MATRIX_SETTLE_SWEEP)
    bool swept = false;
#endif

    int64_t next = uptime_us();

    for (;;) {
        k_mutex_lock(&hall.lock, K_FOREVER);

        if (hall.suspended) {
            k_mutex_unlock(&hall.lock);
            k_sem_take(&hall.resume, K_FOREVER);
            next = uptime_us();
            continue;
        }

        int64_t now = k_uptime_get();

#if IS_ENABLED(CONFIG_SETTINGS)
        if (atomic_cas(&stored_ready, 1, 0)) {
            apply_stored();
        }
#endif

        if (now >= hall.next_adc_calibration) {
            adc_calibrate();
            hall.next_adc_calibration = now + ADC_CALIBRATE_PERIOD_MS;
        }

        bool any_down = false;

        err = scan();
        if (!err) {
            update_depths();
            any_down = hall_keys_process(&hall.keys, hall.raw, now);
#if CONFIG_KSCAN_HALL_MATRIX_RAW_DUMP_MS > 0
            dump_readings(now);
#endif
        } else if (now >= hall.next_error_log) {
            LOG_ERR("Scan failed (%d)", err);
            hall.next_error_log = now + ERROR_LOG_PERIOD_MS;
        }

        k_mutex_unlock(&hall.lock);

        if (atomic_cas(&hall.recalibrate, 1, 0)) {
            recalibrate();
            next = uptime_us();
            continue;
        }

#if IS_ENABLED(CONFIG_KSCAN_HALL_MATRIX_SETTLE_SWEEP)
        /* Late enough to attach a serial terminal after plugging in */
        if (!swept && now >= 10000) {
            swept = true;
            settle_sweep();
            next = uptime_us();
            continue;
        }
#endif

        bool idle = !any_down && now - hall.keys.last_change >= IDLE_TIMEOUT_MS;

        next += idle ? IDLE_PERIOD_US : ACTIVE_PERIOD_US;
        /* Held up for longer than a period: carry on from now, don't catch up */
        next = MAX(next, uptime_us());
        k_sleep(K_TIMEOUT_ABS_US(next));
    }
}

K_KERNEL_STACK_DEFINE(scan_stack, CONFIG_KSCAN_HALL_MATRIX_THREAD_STACK_SIZE);
static struct k_thread scan_thread_data;

static int adc_setup(void) {
    uint32_t channels = 0;

    for (int r = 0; r < ROWS; r++) {
        const struct adc_dt_spec *row = &rows[r];

        if (!adc_is_ready_dt(row)) {
            LOG_ERR("ROW%d: ADC not ready", r + 1);
            return -ENODEV;
        }
        if (row->dev != rows[0].dev || row->resolution != rows[0].resolution) {
            LOG_ERR("ROW%d: every row must be on one ADC, at one resolution", r + 1);
            return -EINVAL;
        }
        if (channels & BIT(row->channel_id)) {
            LOG_ERR("ROW%d: ADC channel %d is taken by another row", r + 1, row->channel_id);
            return -EINVAL;
        }

        int err = adc_channel_setup_dt(row);
        if (err) {
            LOG_ERR("ROW%d: ADC channel setup failed (%d)", r + 1, err);
            return err;
        }
        channels |= BIT(row->channel_id);
    }

    for (int r = 0; r < ROWS; r++) {
        hall.slot[r] = __builtin_popcount(channels & BIT_MASK(rows[r].channel_id));
    }

    hall.seq = (struct adc_sequence){
        .channels = channels,
        .buffer = hall.samples,
        .buffer_size = sizeof(hall.samples),
        .resolution = rows[0].resolution,
    };

    return 0;
}

static int hall_configure(const struct device *dev, kscan_callback_t callback) {
    if (!callback) {
        return -EINVAL;
    }

    hall.callback = callback;
    return 0;
}

static int hall_enable(const struct device *dev) {
    atomic_set(&hall.enabled, 1);
    return 0;
}

static int hall_disable(const struct device *dev) {
    atomic_set(&hall.enabled, 0);
    return 0;
}

static const struct kscan_driver_api hall_api = {
    .config = hall_configure,
    .enable_callback = hall_enable,
    .disable_callback = hall_disable,
};

#if IS_ENABLED(CONFIG_PM_DEVICE)

static int hall_pm_action(const struct device *dev, enum pm_device_action action) {
    switch (action) {
    case PM_DEVICE_ACTION_SUSPEND:
        /* Waits out a scan in progress */
        k_mutex_lock(&hall.lock, K_FOREVER);
        hall.suspended = true;
        cols_off();
        k_mutex_unlock(&hall.lock);
        return 0;

    case PM_DEVICE_ACTION_RESUME:
        k_mutex_lock(&hall.lock, K_FOREVER);
        hall.suspended = false;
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

    int err = adc_setup();
    if (err) {
        return err;
    }

    keys_config.press_frac = hall_depth_frac(ACTUATION_UM, MAGNET_UM, TRAVEL_UM);
    keys_config.release_frac = hall_depth_frac(ACTUATION_UM - HYSTERESIS_UM, MAGNET_UM, TRAVEL_UM);

    k_mutex_init(&hall.lock);
    k_sem_init(&hall.resume, 0, 1);

    k_thread_create(&scan_thread_data, scan_stack, K_KERNEL_STACK_SIZEOF(scan_stack), scan_thread,
                    NULL, NULL, NULL, CONFIG_KSCAN_HALL_MATRIX_THREAD_PRIORITY, 0, K_NO_WAIT);
    k_thread_name_set(&scan_thread_data, "kscan_hall");

    return 0;
}

PM_DEVICE_DT_INST_DEFINE(0, hall_pm_action);

DEVICE_DT_INST_DEFINE(0, hall_init, PM_DEVICE_DT_INST_GET(0), NULL, NULL, POST_KERNEL,
                      CONFIG_KSCAN_INIT_PRIORITY, &hall_api);
