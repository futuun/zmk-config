/*
 * Runs hall_keys.c on the host against simulated keys: a dipole magnet over
 * a linear Hall sensor, with the magnet strength, its distance, the sensor
 * offset and noise varied per key. Scans at 1 kHz like the firmware.
 *
 * ./run.sh, or ./run.sh -v for every log line.
 *
 * SPDX-License-Identifier: MIT
 */

#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "hall_keys.h"

/* What the firmware assumes: the kscan binding's defaults */
#define MODEL_MAGNET_UM 7800
#define TRAVEL_UM 3500
#define ACTUATION_UM 2000
#define HYSTERESIS_UM 200
#define ZERO_FIELD 2048
#define RANGE_MIN 600
#define RANGE_MAX 1200

#define KEYS 18

/* Rev 1 with Jade Max: rest 103-158 above zero field, bottom-out ranges 717-792 */
#define REST_FIELD 150.0

/* Rev 1 at rest: 10-19 counts peak to peak over 1000 scans */
#define NOISE 2.5

struct sim_key {
    double magnet_um;  /* true magnet distance at rest */
    double rest_field; /* reading above zero field at rest; negative: south pole down */
    double offset;     /* sensor offset and anything else that adds a constant */
    double noise;      /* standard deviation, counts */
    double depth_um;
    bool dead;
};

static struct sim_key sim[KEYS];
static struct hall_key keys[KEYS];
static struct hall_keys_config config;
static struct hall_keys hk;
static int64_t now;
static int scan_ms = 1;

struct event {
    int key;
    bool pressed;
    double depth_um;
};

static struct event events[4096];
static int n_events;
static int saves;
static int warnings;
static int failures;
static bool verbose;

void hall_log(char level, const char *fmt, ...) {
    if (level == 'W') {
        warnings++;
    }
    if (!verbose && level != 'W') {
        return;
    }

    va_list ap;
    va_start(ap, fmt);
    printf("    [%6lld ms] %c: ", (long long)now, level);
    vprintf(fmt, ap);
    printf("\n");
    va_end(ap);
}

static void on_report(struct hall_keys *h, int k, bool pressed) {
    if (n_events < (int)(sizeof(events) / sizeof(events[0]))) {
        events[n_events++] = (struct event){k, pressed, sim[k].depth_um};
    }
}

static void on_save(struct hall_keys *h) { saves++; }

static void expect(bool ok, const char *fmt, ...) {
    va_list ap;

    va_start(ap, fmt);
    printf("  %s ", ok ? "ok  " : "FAIL");
    vprintf(fmt, ap);
    printf("\n");
    va_end(ap);

    if (!ok) {
        failures++;
    }
}

static uint16_t reading(const struct sim_key *s) {
    if (s->dead) {
        return 20;
    }

    double ratio = s->magnet_um / (s->magnet_um - s->depth_um);
    double v = ZERO_FIELD + s->offset + s->rest_field * ratio * ratio * ratio;

    /* Gaussian (Box-Muller) */
    double u1 = (rand() + 1.0) / (RAND_MAX + 2.0), u2 = rand() / (RAND_MAX + 1.0);
    v += s->noise * sqrt(-2 * log(u1)) * cos(2 * M_PI * u2);
    return (uint16_t)fmax(0, fmin(4095, lround(v)));
}

static void scan(void) {
    uint16_t raw[KEYS];

    for (int k = 0; k < KEYS; k++) {
        raw[k] = reading(&sim[k]);
    }
    hall_keys_process(&hk, raw, now);
    now += scan_ms;
}

/* Like the driver's measure_rest(): skip 8 scans, average 32 */
static void boot(void) {
    int32_t sum[KEYS] = {0};

    memset(keys, 0, sizeof(keys));
    hk.last_change = 0;

    for (int i = 0; i < 40; i++, now++) {
        for (int k = 0; k < KEYS; k++) {
            if (i >= 8) {
                sum[k] += reading(&sim[k]);
            }
        }
    }
    for (int k = 0; k < KEYS; k++) {
        hall_key_reset(&hk, k, sum[k] / 32, now);
    }
}

/* A fresh board: nominal keys, nothing learned */
static void setup(const char *name) {
    printf("%s\n", name);
    srand(1);
    now = 0;
    scan_ms = 1;
    n_events = saves = warnings = 0;

    for (int k = 0; k < KEYS; k++) {
        sim[k] = (struct sim_key){
            .magnet_um = MODEL_MAGNET_UM, .rest_field = REST_FIELD, .noise = NOISE};
    }

    config = (struct hall_keys_config){
        .zero_field = ZERO_FIELD,
        .range_min = RANGE_MIN,
        .range_max = RANGE_MAX,
        .press_frac = hall_depth_frac(ACTUATION_UM, MODEL_MAGNET_UM, TRAVEL_UM),
        .release_frac = hall_depth_frac(ACTUATION_UM - HYSTERESIS_UM, MODEL_MAGNET_UM, TRAVEL_UM),
    };
    hk = (struct hall_keys){
        .config = &config,
        .keys = keys,
        .count = KEYS,
        .report = on_report,
        .save = on_save,
    };
    boot();
}

static void idle_for(int ms) {
    for (int t = 0; t < ms; t += scan_ms) {
        scan();
    }
}

/* Key k from where it is to depth `to`, evenly over `ms` */
static void move(int k, double to, int ms) {
    double from = sim[k].depth_um;

    for (int t = scan_ms; t <= ms; t += scan_ms) {
        sim[k].depth_um = from + (to - from) * t / ms;
        scan();
    }
}

/* Down to the bottom and back up, like a firm keystroke */
static void keystroke(int k) {
    move(k, TRAVEL_UM, 60);
    idle_for(20);
    move(k, 0, 60);
    idle_for(50);
}

/* Depths of the first press and release of key k since event `from` */
static bool find(int k, int from, double *press, double *release) {
    *press = *release = -1;
    for (int i = from; i < n_events; i++) {
        if (events[i].key != k) {
            continue;
        }
        if (events[i].pressed && *press < 0) {
            *press = events[i].depth_um;
        } else if (!events[i].pressed && *press >= 0) {
            *release = events[i].depth_um;
            return true;
        }
    }
    return false;
}

static int count_events(int k, int from) {
    int n = 0;

    for (int i = from; i < n_events; i++) {
        n += events[i].key == k;
    }
    return n;
}

/* Learns the range with one keystroke, then measures the next one */
static void check_learned_keystroke(int k, double tolerance_um) {
    double press, release;

    keystroke(k);
    int from = n_events;
    keystroke(k);

    bool found = find(k, from, &press, &release);
    expect(found && fabs(press - ACTUATION_UM) <= tolerance_um,
           "K%d presses at %.0f um (want %d +- %.0f)", k + 1, press, ACTUATION_UM, tolerance_um);
    expect(found && fabs(release - (ACTUATION_UM - HYSTERESIS_UM)) <= tolerance_um,
           "K%d releases at %.0f um (want %d +- %.0f)", k + 1, release,
           ACTUATION_UM - HYSTERESIS_UM, tolerance_um);
}

static void test_quiet_at_rest(void) {
    setup("Nothing presses at rest, with noise");
    for (int k = 0; k < KEYS; k++) {
        sim[k].noise = 4;
    }
    idle_for(10000);
    expect(n_events == 0, "%d events in 10 s", n_events);
    expect(warnings == 0, "%d warnings", warnings);
}

static void test_first_keystroke(void) {
    setup("First keystroke, before the bottom-out is known");
    double press, release;

    keystroke(0);
    bool found = find(0, 0, &press, &release);
    expect(found && press > 1400 && press <= ACTUATION_UM,
           "presses early but not too early: %.0f um", press);
    /* The bottom-out is learned during the stroke, so it releases where a learned key does */
    expect(found && fabs(release - (ACTUATION_UM - HYSTERESIS_UM)) <= 60,
           "releases at %.0f um, like a learned key", release);
    expect(keys[0].learned, "bottom-out learned");

    double true_range =
        REST_FIELD * (pow((double)MODEL_MAGNET_UM / (MODEL_MAGNET_UM - TRAVEL_UM), 3) - 1);
    expect(fabs(keys[0].range - true_range) < true_range * 0.02, "range %d (true %.0f)",
           keys[0].range, true_range);
    expect(saves > 0, "asked to save");
}

static void test_learned_keystroke(void) {
    setup("Keystrokes after learning");
    check_learned_keystroke(0, 60);
}

static void test_magnet_variation(void) {
    setup("Other magnet strengths and distances (model mismatch)");
    sim[0].rest_field = 128;
    sim[1].rest_field = 195;
    sim[2].magnet_um = 7400;
    sim[3].magnet_um = 8200;
    sim[4].offset = 45;
    boot();

    check_learned_keystroke(0, 60);
    check_learned_keystroke(1, 60);
    check_learned_keystroke(2, 150);
    check_learned_keystroke(3, 150);
    check_learned_keystroke(4, 60);
}

static void test_south_pole(void) {
    setup("South pole down: the reading falls on a press");
    sim[5].rest_field = -REST_FIELD;
    boot();
    expect(keys[5].dir == -1, "direction %d", keys[5].dir);
    check_learned_keystroke(5, 60);
}

static void test_no_chatter(void) {
    setup("No chatter when held right at the actuation depth");
    keystroke(6);
    sim[6].noise = 4;
    int from = n_events;

    move(6, ACTUATION_UM, 100);
    idle_for(3000);
    expect(count_events(6, from) <= 1, "%d events while held", count_events(6, from));
    move(6, 0, 100);
    idle_for(50);
    expect(!keys[6].pressed, "released after");
}

static void test_resting_finger(void) {
    setup("A finger resting part-way down doesn't move rest");
    keystroke(7);
    int32_t rest = keys[7].rest;
    int from = n_events;

    sim[7].noise = NOISE;
    move(7, 1000, 200);
    idle_for(30000);
    expect(count_events(7, from) == 0, "no press at 1.0 mm");
    expect(abs(keys[7].rest - rest) <= 2, "rest %d -> %d", rest, keys[7].rest);

    move(7, 250, 200);
    idle_for(30000);
    expect(abs(keys[7].rest - rest) <= 16, "light touch at 0.25 mm: rest %d -> %d", rest,
           keys[7].rest);

    move(7, 0, 100);
    idle_for(6000);
    check_learned_keystroke(7, 60);
}

static void test_held_at_boot(void) {
    setup("A key held down at boot");
    sim[8].depth_um = TRAVEL_UM;
    boot();
    int from = n_events;

    move(8, 0, 80);
    idle_for(400);
    expect(count_events(8, from) == 0, "no events on letting go");

    int32_t true_rest = lround(ZERO_FIELD + REST_FIELD);
    expect(abs(keys[8].rest - true_rest) <= 4, "rest %d after 0.4 s (true %d)", keys[8].rest,
           true_rest);

    double press, release;
    from = n_events;
    keystroke(8);
    expect(find(8, from, &press, &release) && press > 1400 && press <= ACTUATION_UM,
           "next keystroke presses at %.0f um", press);
}

static void test_drift(void) {
    setup("Slow drift both ways (temperature)");
    keystroke(9);
    keystroke(10);
    int from = n_events;

    for (int s = 0; s < 120; s++) {
        sim[9].offset += 0.25;
        sim[10].offset -= 0.25;
        idle_for(1000);
    }
    expect(count_events(9, from) + count_events(10, from) == 0, "no events in 2 minutes");

    int32_t up = lround(ZERO_FIELD + REST_FIELD + sim[9].offset);
    int32_t down = lround(ZERO_FIELD + REST_FIELD + sim[10].offset);
    expect(abs(keys[9].rest - up) <= 6, "drifting up: rest %d (true %d)", keys[9].rest, up);
    expect(abs(keys[10].rest - down) <= 6, "drifting down: rest %d (true %d)", keys[10].rest,
           down);
    check_learned_keystroke(9, 60);
    check_learned_keystroke(10, 60);
}

static void test_dead_sensor(void) {
    setup("Missing sensor, and one that drops out while pressed");
    sim[11].dead = true;
    boot();
    expect(keys[11].dead && warnings == 1, "flagged at boot (%d warnings)", warnings);
    idle_for(1000);
    expect(count_events(11, 0) == 0, "no events from it");

    keystroke(12);
    move(12, TRAVEL_UM, 60);
    expect(keys[12].pressed, "K13 down");
    int from = n_events;
    sim[12].dead = true;
    idle_for(10);
    expect(!keys[12].pressed && count_events(12, from) == 1, "released when it drops out");

    sim[12].dead = false;
    sim[12].depth_um = 0;
    idle_for(100);
    check_learned_keystroke(12, 60);
}

static void test_press_order(void) {
    setup("Two presses in one scan go out deepest first");
    keystroke(13);
    keystroke(14);
    int from = n_events;

    sim[13].depth_um = 2100;
    sim[14].depth_um = 2600;
    scan();
    expect(n_events - from == 2 && events[from].key == 14 && events[from + 1].key == 13,
           "order K%d, K%d", events[from].key + 1, events[from + 1].key + 1);
}

static void test_idle_rate(void) {
    setup("Keystrokes at the idle scan rate (100 Hz)");
    keystroke(15);
    scan_ms = 10;

    /* A keystroke covers ~580 um per 10 ms scan: seen within one scan past each threshold */
    double step = TRAVEL_UM * 10.0 / 60, press, release;
    int from = n_events;

    keystroke(15);
    bool found = find(15, from, &press, &release);
    expect(found && press >= ACTUATION_UM - 60 && press <= ACTUATION_UM + step,
           "presses at %.0f um (want %d to %.0f)", press, ACTUATION_UM, ACTUATION_UM + step);
    expect(found && release <= ACTUATION_UM - HYSTERESIS_UM + 60 &&
               release >= ACTUATION_UM - HYSTERESIS_UM - step,
           "releases at %.0f um", release);
}

static void test_stored_range(void) {
    setup("Range from settings: right from the first keystroke");
    keystroke(16);
    uint16_t learned = keys[16].range;

    boot();
    hall_key_set_range(&hk, 16, learned);
    double press, release;
    int from = n_events;

    keystroke(16);
    expect(find(16, from, &press, &release) && fabs(press - ACTUATION_UM) <= 60,
           "presses at %.0f um", press);
}

static void test_magnet_nearby(void) {
    setup("A magnet near a pressed key: the range stays capped");
    keystroke(17);
    move(17, TRAVEL_UM, 60);
    sim[17].offset = 900;
    idle_for(50);
    expect(keys[17].range == RANGE_MAX, "range %d", keys[17].range);
    sim[17].offset = 0;
    move(17, 0, 60);
    idle_for(50);
    expect(!keys[17].pressed, "released");

    double press, release;
    int from = n_events;
    keystroke(17);
    expect(find(17, from, &press, &release) && press < TRAVEL_UM,
           "still presses, deeper: %.0f um", press);
}

int main(int argc, char **argv) {
    verbose = argc > 1 && strcmp(argv[1], "-v") == 0;

    test_quiet_at_rest();
    test_first_keystroke();
    test_learned_keystroke();
    test_magnet_variation();
    test_south_pole();
    test_no_chatter();
    test_resting_finger();
    test_held_at_boot();
    test_drift();
    test_dead_sensor();
    test_press_order();
    test_idle_rate();
    test_stored_range();
    test_magnet_nearby();

    printf("\n%s: %d failed\n", failures ? "FAIL" : "PASS", failures);
    return failures ? 1 : 0;
}
