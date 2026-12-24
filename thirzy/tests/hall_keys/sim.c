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

/* The kscan binding's defaults */
#define ACTUATION_PERCENT 57
#define ZERO_FIELD 2048
#define RANGE_MIN 450
#define RANGE_MAX 1200

#define KEYS 18

/*
 * Simulated keys: Jade Max travel, and rev 1's median key (rest 140 above
 * zero field, r 1.88, so the magnet sits 7.5 mm from the sensor at rest).
 * Rev 1 measures rest 116-165, range 601-861, r 1.77-2.03.
 */
#define TRAVEL_UM 3500
#define MAGNET_UM 7500
#define REST_FIELD 140.0

/* Where a key should press */
#define ACTUATION_UM (TRAVEL_UM * ACTUATION_PERCENT / 100.0)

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
static uint8_t socd_modes[HALL_SOCD_PAIRS];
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
/* Status light events: key and hall_event */
static int notes[256][2];
static int n_notes;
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

static void on_save(struct hall_keys *h, bool soon) { saves++; }

static void on_notify(struct hall_keys *h, int k, enum hall_event e) {
    if (n_notes < (int)(sizeof(notes) / sizeof(notes[0]))) {
        notes[n_notes][0] = k;
        notes[n_notes][1] = e;
        n_notes++;
    }
}

/* Key k's status light events as letters, in the order of enum hall_event */
static const char *notes_of(int k) {
    static char s[64];
    int n = 0;

    for (int i = 0; i < n_notes && n < (int)sizeof(s) - 1; i++) {
        if (notes[i][0] == k) {
            s[n++] = "OHLSIX"[notes[i][1]];
        }
    }
    s[n] = '\0';
    return s;
}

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
static void measure_rest(void) {
    int32_t sum[KEYS] = {0};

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

/* Every key's actuation, as the kscan sets it */
static void set_actuation(int percent) {
    for (int k = 0; k < KEYS; k++) {
        hall_key_set_actuation(&hk, k, percent);
    }
}

static void boot(void) {
    memset(keys, 0, sizeof(keys));
    hk.last_change = 0;
    set_actuation(ACTUATION_PERCENT);
    measure_rest();
}

/* &hall_cal */
static void recalibrate(void) { measure_rest(); }

/* A fresh board: nominal keys, nothing learned */
static void setup(const char *name) {
    printf("%s\n", name);
    srand(1);
    now = 0;
    scan_ms = 1;
    n_events = n_notes = saves = warnings = 0;

    for (int k = 0; k < KEYS; k++) {
        sim[k] = (struct sim_key){.magnet_um = MAGNET_UM, .rest_field = REST_FIELD, .noise = NOISE};
    }

    config = (struct hall_keys_config){
        .zero_field = ZERO_FIELD,
        .range_min = RANGE_MIN,
        .range_max = RANGE_MAX,
        .socd_modes = socd_modes,
    };
    memset(socd_modes, HALL_SOCD_LAST_WINS, sizeof(socd_modes));
    hk = (struct hall_keys){
        .config = &config,
        .keys = keys,
        .count = KEYS,
        .report = on_report,
        .save = on_save,
        .notify = on_notify,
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

/* Held at the bottom for ms, then let go and left alone */
static void hold_down(int k, int ms) {
    move(k, TRAVEL_UM, 60);
    idle_for(ms);
    move(k, 0, 60);
    idle_for(500);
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

/* A stroke moves this far per scan, so a release comes up to this much late */
#define STEP_UM 60

/* How deep key k really is at its release point */
static double release_um(int k) {
    return sim[k].magnet_um * (1 - 1 / cbrt(1 + keys[k].release_at / fabs(sim[k].rest_field)));
}

/* Learns the range with one keystroke, then measures the next one */
static void check_learned_keystroke(int k, double tolerance_um) {
    double press, release;

    keystroke(k);
    int from = n_events;
    keystroke(k);

    bool found = find(k, from, &press, &release);
    expect(found && fabs(press - ACTUATION_UM) <= tolerance_um,
           "K%d presses at %.0f um (want %.0f +- %.0f)", k + 1, press, ACTUATION_UM, tolerance_um);
    expect(found && fabs(release - release_um(k)) <= tolerance_um + STEP_UM,
           "K%d releases at %.0f um (want %.0f +- %.0f)", k + 1, release, release_um(k),
           tolerance_um + STEP_UM);
}

/* The true range of a simulated key */
static double true_range(const struct sim_key *s) {
    return fabs(s->rest_field) * (pow(s->magnet_um / (s->magnet_um - TRAVEL_UM), 3) - 1);
}

static void test_noise_estimate(void) {
    setup("Noise at rest: standard deviation per key");
    sim[1].noise = 4;
    idle_for(20000);
    expect(abs(keys[0].sigma10 - 25) <= 2, "noise 2.5: sigma %.1f", keys[0].sigma10 / 10.0);
    expect(abs(keys[1].sigma10 - 40) <= 4, "noise 4: sigma %.1f", keys[1].sigma10 / 10.0);
}

static void test_noise_floor(void) {
    setup("Actuation 0%: as shallow as each key's noise allows");
    sim[1].noise = 4;
    boot();
    set_actuation(0);
    scan();
    expect(keys[0].release_at == 28 && keys[0].press_at == 42,
           "noise not measured yet: releases at %d counts, presses at %d (want 28, 42)",
           keys[0].release_at, keys[0].press_at);

    idle_for(60000);
    expect(n_events == 0, "no presses from noise in a minute (%d events)", n_events);
    expect(keys[0].press_at >= 21 && keys[0].press_at <= 24, "noise 2.5: presses at %d counts",
           keys[0].press_at);
    expect(keys[1].press_at >= 33 && keys[1].press_at <= 39, "noise 4: presses at %d counts",
           keys[1].press_at);

    double press0, release0, press1, release1;
    int from = n_events;
    keystroke(0);
    keystroke(1);
    bool found0 = find(0, from, &press0, &release0);
    bool found1 = find(1, from, &press1, &release1);
    expect(found0 && press0 < 500 && release0 < press0,
           "noise 2.5: presses at %.0f um, releases at %.0f um", press0, release0);
    expect(found0 && found1 && press1 > press0, "noise 4: presses deeper, at %.0f um", press1);
}

static void test_mouse_actuation(void) {
    setup("A mouse key at 0% next to a key at 57%");
    keystroke(0);
    keystroke(1);
    hall_key_set_actuation(&hk, 0, 0);
    idle_for(6000);

    double press0, release0, press1, release1;
    int from = n_events;
    keystroke(0);
    keystroke(1);
    bool found0 = find(0, from, &press0, &release0);
    bool found1 = find(1, from, &press1, &release1);
    expect(found0 && press0 < 500, "K1 at 0%%: presses at %.0f um", press0);
    expect(found1 && fabs(press1 - ACTUATION_UM) <= 60, "K2 at 57%%: presses at %.0f um", press1);
}

static void test_actuation_mid_stroke(void) {
    setup("Actuation changed mid-stroke (a layer change)");
    keystroke(0);
    keystroke(1);
    idle_for(6000);
    double press, release, old_release = release_um(0);

    /* K1 held down when its key becomes a mouse key, then let go */
    move(0, 2800, 60);
    hall_key_set_actuation(&hk, 0, 0);
    int from = n_events;
    idle_for(20);
    expect(keys[0].pressed && count_events(0, from) == 0, "K1, held down, stays down");
    move(0, 0, 200);
    idle_for(50);
    expect(count_events(0, from) == 1 && fabs(events[from].depth_um - old_release) <= 60,
           "lets go once, at %.0f um (its old release point), no press on the way up",
           events[from].depth_um);
    from = n_events;
    keystroke(0);
    expect(find(0, from, &press, &release) && press < 500, "then presses at %.0f um", press);

    /* And back: held as a mouse key when its layer goes away */
    move(0, 1000, 100);
    expect(keys[0].pressed, "K1 down at 1.0 mm as a mouse key");
    hall_key_set_actuation(&hk, 0, ACTUATION_PERCENT);
    idle_for(100);
    expect(keys[0].pressed, "stays down while held");
    move(0, 0, 100);
    idle_for(50);
    expect(!keys[0].pressed, "lets go once up");
    check_learned_keystroke(0, 60);

    /* K2 resting at 1.0 mm, below its old press point, past its new one */
    move(1, 1000, 100);
    hall_key_set_actuation(&hk, 1, 0);
    from = n_events;
    idle_for(500);
    expect(count_events(1, from) == 0, "K2, resting past its new press point, waits");
    move(1, 0, 100);
    idle_for(50);
    keystroke(1);
    expect(find(1, from, &press, &release) && press < 500,
           "and presses at %.0f um once it has been up", press);
}

/* Key k from where it is to a share of its travel, in percent */
static void move_to(int k, double percent, int ms) { move(k, TRAVEL_UM * percent / 100, ms); }

static void setup_rapid(const char *name) {
    setup(name);
    keystroke(0);
    idle_for(6000);
    hall_key_set_rapid_trigger(&hk, 0, 10, false);
    scan();
    n_events = 0;
}

static void test_rapid_trigger(void) {
    setup_rapid("Rapid trigger 10%: taps without coming all the way up");
    move_to(0, 100, 30);
    for (int i = 0; i < 5; i++) {
        move_to(0, 80, 20);
        move_to(0, 100, 20);
    }
    move_to(0, 0, 40);
    idle_for(50);
    expect(count_events(0, 0) == 12, "6 taps between 80%% and 100%%: %d events", n_events);
    double up = 100 * events[1].depth_um / TRAVEL_UM, down = 100 * events[2].depth_um / TRAVEL_UM;
    expect(fabs(up - 90) <= 2.5, "releases on the way up at %.1f%% (want 90)", up);
    expect(fabs(down - 90) <= 2.5, "presses on the way down at %.1f%% (want 90)", down);

    n_events = 0;
    move_to(0, 100, 30);
    move_to(0, 88, 20);
    move_to(0, 95, 20);
    idle_for(20);
    expect(keys[0].pressed && n_events == 3, "up to 88%%, back to 95%%: pressed again");
    move_to(0, 0, 40);
    idle_for(50);

    n_events = 0;
    move_to(0, 100, 30);
    move_to(0, 60, 20);
    move_to(0, 66, 10);
    idle_for(20);
    expect(!keys[0].pressed, "up to 60%%, back to 66%%: not pressed yet");
    move_to(0, 74, 10);
    expect(keys[0].pressed, "pressed by 74%%");
    move_to(0, 0, 40);
    idle_for(50);

    n_events = 0;
    keystroke(0);
    expect(n_events == 2 && fabs(events[0].depth_um - ACTUATION_UM) <= 60,
           "a full stroke still presses at %.0f um, once", events[0].depth_um);
}

static void test_rapid_bounce(void) {
    setup_rapid("Rapid trigger 10%: bounce at the bottom doesn't count");
    move_to(0, 100, 20);
    for (int i = 0; i < 5; i++) {
        move_to(0, 94, 6);
        move_to(0, 100, 6);
    }
    expect(n_events == 1, "5 bounces of 6%%: %d events (want the press)", n_events);
}

static void test_rapid_hold(void) {
    setup_rapid("Rapid trigger 10%: a held key stays down when the finger eases off");
    move_to(0, 100, 30);
    idle_for(250);
    move_to(0, 65, 300);
    idle_for(1000);
    expect(keys[0].pressed && n_events == 1, "held 250 ms, eased off to 65%%: still down");
    move_to(0, 0, 60);
    idle_for(50);
    expect(n_events == 2 && fabs(events[1].depth_um - release_um(0)) <= 60,
           "releases at %.0f um, its normal point", events[1].depth_um);
}

static void test_rapid_always(void) {
    setup_rapid("Rapid trigger 10%, always: a held key also lets go");
    hall_key_set_rapid_trigger(&hk, 0, 10, true);
    scan();
    move_to(0, 100, 30);
    idle_for(5000);
    expect(keys[0].pressed && n_events == 1, "held for 5 s: still down");
    move_to(0, 80, 40);
    expect(!keys[0].pressed && fabs(100 * events[1].depth_um / TRAVEL_UM - 90) <= 2.5,
           "releases on the way up at %.1f%% (want 90)", 100 * events[1].depth_um / TRAVEL_UM);
    idle_for(1000);
    move_to(0, 95, 40);
    expect(keys[0].pressed && n_events == 3, "back down: pressed again");
    idle_for(1000);
    move_to(0, 70, 1000);
    expect(!keys[0].pressed && n_events == 4, "eased off over 1 s: let go");
    move_to(0, 0, 40);
    idle_for(50);

    sim[0].noise = 4.6;
    idle_for(40000);
    hall_key_set_rapid_trigger(&hk, 0, 1, true);
    scan();
    n_events = 0;
    move_to(0, 70, 30);
    idle_for(60000);
    expect(n_events == 1, "1%%, held still for 60 s: %d events (want the press)", n_events);
}

static void test_rapid_noise(void) {
    setup("Rapid trigger 1%: noise can't make a key flicker");
    for (int k = 0; k < KEYS; k++) {
        sim[k].noise = k % 2 ? 4.6 : 2.5;
        keystroke(k);
    }
    idle_for(40000);
    for (int k = 0; k < KEYS; k++) {
        hall_key_set_rapid_trigger(&hk, k, 1, false);
    }
    scan();

    int extra = 0;
    for (int round = 0; round < 100; round++) {
        for (int k = 0; k < KEYS; k++) {
            sim[k].depth_um = TRAVEL_UM * (62 + 2 * k) / 100.0;
        }
        n_events = 0;
        idle_for(190);
        extra += n_events - KEYS;
        for (int k = 0; k < KEYS; k++) {
            sim[k].depth_um = TRAVEL_UM * 54 / 100.0;
        }
        n_events = 0;
        idle_for(190);
        extra += n_events - KEYS;
        for (int k = 0; k < KEYS; k++) {
            sim[k].depth_um = 0;
        }
        idle_for(50);
    }
    expect(extra == 0, "held still 3600 times, pressed or just released: %d extra events", extra);
}

static void test_rapid_layer_change(void) {
    setup_rapid("Rapid trigger turned off while a key hovers after a rapid release");
    move_to(0, 100, 30);
    move_to(0, 75, 30);
    expect(!keys[0].pressed, "released at 75%%");
    int from = n_events;
    hall_key_set_rapid_trigger(&hk, 0, 0, false);
    idle_for(100);
    move_to(0, 100, 30);
    expect(count_events(0, from) == 0, "no press until it has been up");
    move_to(0, 0, 60);
    keystroke(0);
    expect(count_events(0, from) == 2, "then presses again");
}

/* Events so far, like "+1 -1 +2" */
static const char *event_list(void) {
    static char s[256];
    int n = 0;

    s[0] = '\0';
    for (int i = 0; i < n_events && n < (int)sizeof(s) - 8; i++) {
        n += snprintf(s + n, sizeof(s) - n, "%s%c%d", i ? " " : "", events[i].pressed ? '+' : '-',
                      events[i].key + 1);
    }
    return s;
}

static void expect_events(const char *want, const char *what) {
    expect(strcmp(event_list(), want) == 0, "%s: %s (want %s)", what, event_list(), want);
    n_events = 0;
}

static void test_socd(void) {
    setup("SOCD: K1 and K2 are a pair, K3 and K4 another");
    for (int k = 0; k < 5; k++) {
        keystroke(k);
        hall_key_set_socd(&hk, k, (const int[]){1, 1, 2, 2, 0}[k]);
    }
    scan();
    n_events = 0;

    move_to(0, 100, 30);
    move_to(1, 80, 30);
    expect_events("+1 -1 +2", "K1 held, K2 pressed less deep");
    move_to(1, 0, 30);
    expect_events("-2 +1", "K2 let go");
    move_to(1, 100, 30);
    move_to(0, 0, 30);
    move_to(1, 0, 30);
    expect_events("-1 +2 -2", "K2 pressed again, K1 let go first");

    move_to(0, 100, 30);
    move_to(2, 100, 30);
    move_to(4, 100, 30);
    expect_events("+1 +3 +5", "a diagonal and a key with no pair");
    move_to(4, 0, 30);
    move_to(2, 0, 30);
    move_to(0, 0, 30);
    expect_events("-5 -3 -1", "let go");

    move_to(0, 100, 30);
    move_to(1, 100, 30);
    hall_key_set_socd(&hk, 0, 0);
    hall_key_set_socd(&hk, 1, 0);
    move_to(1, 0, 30);
    expect_events("+1 -1 +2 -2", "layer changed with both held: K1 doesn't come back");
    move_to(0, 0, 30);
    move_to(0, 100, 30);
    move_to(1, 100, 30);
    expect_events("+1 +2", "and is a normal key once it has been up");
}

/* What the mouse sees: key k's net depth, in percent */
static double net_percent(int k) { return hall_key_net_depth(&hk, k, reading(&sim[k])) / 10.0; }

static void test_socd_depth(enum hall_socd_mode mode) {
    bool slows = mode == HALL_SOCD_DECELERATING;

    setup(slows ? "SOCD decelerating" : "SOCD deepest");
    socd_modes[1] = mode;
    for (int k = 0; k < 2; k++) {
        sim[k].noise = 4.6;
        hall_key_set_actuation(&hk, k, 0);
        keystroke(k);
        hall_key_set_socd(&hk, k, 1);
    }
    idle_for(500);
    n_events = 0;

    move_to(0, 60, 30);
    move_to(1, 45, 30);
    idle_for(20);
    expect_events("+1", "K1 at 60%, K2 at 45%");
    double net = net_percent(0), want = slows ? 15 : 60;
    expect(fabs(net - want) <= 4, "K1 counts as %.1f%% deep (want %.0f)", net, want);

    move_to(1, 90, 30);
    idle_for(20);
    expect_events("-1 +2", "K2 on to 90%");
    net = net_percent(1);
    want = slows ? 30 : 90;
    expect(fabs(net - want) <= 4, "K2 counts as %.1f%% deep (want %.0f)", net, want);

    move_to(1, 0, 30);
    expect_events("-2 +1", "K2 let go");
    net = net_percent(0);
    expect(fabs(net - 60) <= 4, "K1 counts as %.1f%% deep again (want 60)", net);

    move_to(1, 60, 30);
    n_events = 0;
    idle_for(60000);
    expect(n_events == 0, "both at 60%% for a minute: %d events", n_events);
    if (slows) {
        expect(net_percent(0) < 4, "and they cancel out: %.1f%%", net_percent(0));
    }

    hall_key_set_socd(&hk, 0, 0);
    hall_key_set_socd(&hk, 1, 0);
    move_to(1, 100, 30);
    move_to(0, 0, 30);
    expect_events("-1", "layer changed with both held: K2 doesn't take over");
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
    expect(found && press > 1700 && press <= ACTUATION_UM,
           "presses early but not too early: %.0f um", press);
    /* The bottom-out is learned during the stroke, so it releases where a learned key does */
    expect(found && fabs(release - release_um(0)) <= 60 + STEP_UM, "releases at %.0f um, like a learned key",
           release);
    expect(keys[0].learned, "bottom-out learned");

    double range = true_range(&sim[0]);
    expect(fabs(keys[0].range - range) < range * 0.02, "range %d (true %.0f)", keys[0].range,
           range);
    expect(saves > 0, "asked to save");
}

static void test_learned_keystroke(void) {
    setup("Keystrokes after learning");
    check_learned_keystroke(0, 60);
}

static void test_magnet_variation(void) {
    setup("Other magnet strengths, and distances from r 1.72 to 2.05");
    sim[0].rest_field = 105;
    sim[1].rest_field = 195;
    sim[2].magnet_um = 8360; /* r 1.72 */
    sim[3].magnet_um = 6830; /* r 2.05 */
    boot();

    for (int k = 0; k < 4; k++) {
        check_learned_keystroke(k, 60);
    }
}

static void test_zero_field_error(void) {
    setup("Sensor zero field off: by 14 (the most seen on rev 1) and by 50 (datasheet limit)");
    sim[0].offset = 14;
    sim[1].offset = -14;
    sim[2].offset = 50;
    sim[3].offset = -50;
    sim[4].offset = -50; /* and a weak magnet: the worst case */
    sim[4].rest_field = 105;
    boot();

    check_learned_keystroke(0, 80);
    check_learned_keystroke(1, 80);
    check_learned_keystroke(2, 300);
    check_learned_keystroke(3, 300);
    check_learned_keystroke(4, 350);
}

static void test_zero_field_learned(void) {
    /* Within NO_MAGNET_BAND, or the key wouldn't notice its switch is out */
    setup("Zero field 30 off: right again once its switch has been out for 5 s");
    sim[0].offset = 30;
    now = 30000;
    boot();
    check_learned_keystroke(0, 300);

    /* Out 2 s: too short to count */
    sim[0].rest_field = 0;
    idle_for(2000);
    sim[0].rest_field = REST_FIELD;
    idle_for(500);
    hold_down(0, 3200);
    expect(keys[0].zero == 0, "out 2 s: not taken (%d)", keys[0].zero);

    /* Out 8 s, then put back and left 6 s before the hold */
    sim[0].rest_field = 0;
    idle_for(8000);
    expect(abs(keys[0].zero - (ZERO_FIELD + 30)) <= 1, "out 8 s: zero field %d (true %d)",
           keys[0].zero, ZERO_FIELD + 30);
    sim[0].rest_field = REST_FIELD;
    idle_for(6000);
    expect(abs(keys[0].zero - (ZERO_FIELD + 30)) <= 1, "put back, not held yet: still %d",
           keys[0].zero);
    hold_down(0, 3200);
    expect(saves > 0, "asked to save");
    check_learned_keystroke(0, 60);
}

static void test_flat_cell(void) {
    setup("nRF54 on a flat cell: every key reads like an empty one until the cutoff, 15 s in");
    for (int k = 0; k < KEYS; k++) {
        sim[k].offset = -REST_FIELD;
    }
    boot();
    idle_for(20000);
    expect(keys[0].no_switch, "taken for an empty one");
    expect(keys[0].zero == 0 && saves == 0, "but no zero field learned (%d, %d saves)", keys[0].zero,
           saves);
}

static void test_depth(void) {
    setup("Depth along the travel, for mouse keys");
    sim[3].magnet_um = 6830;
    boot();
    keystroke(3);
    sim[3].noise = 0;

    for (int um = 500; um <= 3000; um += 500) {
        sim[3].depth_um = um;
        int32_t depth = hall_key_depth(&hk, 3, reading(&sim[3]));
        double at_um = depth * TRAVEL_UM / 1000.0;

        expect(fabs(at_um - um) <= 40, "at %d um: %d.%d%% of the travel (%.0f um)", um,
               depth / 10, depth % 10, at_um);
    }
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

static void test_release_gap(void) {
    setup("Held between the press and release points, at any noise and actuation");
    for (int k = 0; k < KEYS; k++) {
        sim[k].noise = (const double[]){2.0, 2.5, 4.6}[k % 3];
        hall_key_set_actuation(&hk, k, 35 + 9 * (k / 3));
        keystroke(k);
    }

    for (int measured = 0; measured < 2; measured++) {
        if (measured) {
            scan_ms = 10; /* the idle rate, when keys measure their noise */
            idle_for(60000);
            scan_ms = 1;
        }
        double shallowest = 100, deepest = 0;
        for (int k = 0; k < KEYS; k++) {
            const struct sim_key *s = &sim[k];
            double mid = s->rest_field + (keys[k].press_at + keys[k].release_at) / 2.0;
            double gap = keys[k].press_at - keys[k].release_at;

            sim[k].depth_um = s->magnet_um * (1 - cbrt(s->rest_field / mid));
            shallowest = fmin(shallowest, gap / s->noise);
            deepest = fmax(deepest, gap / s->noise);
        }
        n_events = 0;
        idle_for(60000);
        if (measured) {
            expect(shallowest > 10.5 && deepest < 13.5, "gap is %.1f to %.1f times the noise",
                   shallowest, deepest);
        }
        expect(n_events <= KEYS, "%s: %d events in a minute on %d keys",
               measured ? "noise measured" : "right after a start", n_events, KEYS);
        for (int k = 0; k < KEYS; k++) {
            sim[k].depth_um = 0;
        }
        idle_for(100);
    }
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

static void test_rest_frozen(void) {
    setup("Rest frozen (the sweep build): a light touch held for long leaves it alone");
    config.rest_frozen = true;
    keystroke(7);
    int32_t rest = keys[7].rest;

    move(7, 250, 200);
    idle_for(30000);
    expect(keys[7].rest == rest, "light touch at 0.25 mm for 30 s: rest %d -> %d", rest,
           keys[7].rest);
}

static void test_held_at_boot(void) {
    setup("A key held down at boot: never presses by itself; a restart or &hall_cal fixes it");
    sim[8].depth_um = TRAVEL_UM;
    boot();
    int from = n_events;

    move(8, 0, 80);
    idle_for(6000);
    keystroke(8);
    expect(count_events(8, from) == 0, "no events, not even from a keystroke");

    double press, release;
    boot();
    keystroke(8);
    expect(find(8, from, &press, &release) && press > 1700 && press <= ACTUATION_UM,
           "after a restart it presses at %.0f um", press);

    sim[8].depth_um = TRAVEL_UM;
    boot();
    move(8, 0, 80);
    idle_for(1000);
    recalibrate();
    from = n_events;
    keystroke(8);
    expect(find(8, from, &press, &release) && press > 1700 && press <= ACTUATION_UM,
           "after &hall_cal it presses at %.0f um", press);
}

static void test_rest_ignores_dips(void) {
    setup("Readings pulled down for a while (magnet, flexing plate) don't move rest");
    keystroke(4);
    keystroke(5);
    int32_t rest4 = keys[4].rest, rest5 = keys[5].rest;
    int from = n_events;

    sim[4].offset = -45;
    sim[5].offset = -250;
    idle_for(6000);
    sim[4].offset = 0;
    sim[5].offset = 0;
    idle_for(2000);
    expect(count_events(4, from) + count_events(5, from) == 0, "no events");
    expect(abs(keys[4].rest - rest4) <= 2 && abs(keys[5].rest - rest5) <= 2,
           "rest %d -> %d and %d -> %d", rest4, keys[4].rest, rest5, keys[5].rest);
    check_learned_keystroke(4, 60);
    check_learned_keystroke(5, 60);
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
           "presses at %.0f um (want %.0f to %.0f)", press, ACTUATION_UM, ACTUATION_UM + step);
    expect(found && release <= release_um(0) + 60 && release >= release_um(0) - step,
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

static void test_switch_swap(void) {
    setup("Switch out and back in: silent until held down 3 s");
    keystroke(0);
    int from = n_events;

    sim[0].rest_field = 0;
    idle_for(6000);
    expect(keys[0].no_switch, "no switch while it's out");

    sim[0].rest_field = REST_FIELD;
    idle_for(2000);
    keystroke(0);
    hold_down(0, 1000);
    expect(keys[0].no_switch, "still waiting after a keystroke and a 1 s hold");

    hold_down(0, 3200);
    expect(!keys[0].no_switch && keys[0].learned, "back after a 3 s hold");
    expect(count_events(0, from) == 0, "nothing typed meanwhile (%d events)",
           count_events(0, from));
    expect(strcmp(notes_of(0), "OHSHSHLI") == 0, "light: %s (want OHSHSHLI)", notes_of(0));

    int32_t true_rest = lround(ZERO_FIELD + REST_FIELD);
    double range = true_range(&sim[0]);
    expect(abs(keys[0].rest - true_rest) <= 4, "rest %d (true %d)", keys[0].rest, true_rest);
    expect(fabs(keys[0].range - range) < range * 0.02, "range %d from the hold (true %.0f)",
           keys[0].range, range);
    expect(saves > 0, "asked to save");

    double press, release;
    from = n_events;
    keystroke(0);
    expect(find(0, from, &press, &release) && fabs(press - ACTUATION_UM) <= 60,
           "next keystroke presses at %.0f um", press);
}

static void test_switch_swap_quick(void) {
    setup("Switch out 1 s and back in, before any bottom-out: not stuck down");
    int from = n_events;

    sim[1].rest_field = 0;
    idle_for(1000);
    sim[1].rest_field = REST_FIELD;
    idle_for(3000);
    expect(!keys[1].pressed && count_events(1, from) == 0, "no press (%d events)",
           count_events(1, from));
    expect(keys[1].no_switch, "waiting for a 3 s hold");
}

static void test_switch_missing_at_boot(void) {
    setup("No switch at boot, one put in later, south pole down");
    sim[2].rest_field = 0;
    sim[2].offset = -3;
    boot();
    expect(keys[2].no_switch && warnings == 1, "no switch at boot (%d warnings)", warnings);

    sim[2].rest_field = -REST_FIELD;
    int from = n_events;
    idle_for(1000);
    hold_down(2, 3200);
    expect(!keys[2].no_switch && keys[2].dir == -1, "back, direction %d", keys[2].dir);
    expect(count_events(2, from) == 0, "nothing typed meanwhile");
    expect(strcmp(notes_of(2), "OHLI") == 0, "light: %s (want OHLI)", notes_of(2));
    check_learned_keystroke(2, 60);
}

static void test_recalibrate(void) {
    setup("&hall_cal measures every key again, releasing any held one");
    sim[3].offset = -250; /* a magnet next to K4 while the half starts */
    boot();
    sim[3].offset = 0;
    int from = n_events;

    keystroke(3);
    expect(count_events(3, from) == 0, "K4 doesn't press with its rest taken next to a magnet");

    move(10, TRAVEL_UM, 60);
    from = n_events;
    recalibrate();
    expect(!keys[10].pressed && count_events(10, from) == 1, "K11, held down, is released");
    move(10, 0, 60);

    double press, release;
    from = n_events;
    keystroke(3);
    expect(find(3, from, &press, &release) && press > 1700 && press <= ACTUATION_UM,
           "K4 presses at %.0f um after &hall_cal", press);
}

static void test_switch_taken_out_again(void) {
    setup("Held 3 s, then taken out before it settles: still no switch");
    sim[6].rest_field = 0;
    boot();
    sim[6].rest_field = REST_FIELD;
    idle_for(1000);

    move(6, TRAVEL_UM, 60);
    idle_for(3200);
    move(6, 0, 60);
    sim[6].rest_field = 0;
    idle_for(500);
    expect(keys[6].no_switch, "no switch");
    expect(strcmp(notes_of(6), "OHLX") == 0, "light: %s (want OHLX)", notes_of(6));
}

int main(int argc, char **argv) {
    verbose = argc > 1 && strcmp(argv[1], "-v") == 0;

    test_quiet_at_rest();
    test_noise_estimate();
    test_noise_floor();
    test_mouse_actuation();
    test_actuation_mid_stroke();
    test_rapid_trigger();
    test_rapid_bounce();
    test_rapid_hold();
    test_rapid_always();
    test_rapid_noise();
    test_rapid_layer_change();
    test_socd();
    test_socd_depth(HALL_SOCD_DEEPEST);
    test_socd_depth(HALL_SOCD_DECELERATING);
    test_first_keystroke();
    test_learned_keystroke();
    test_magnet_variation();
    test_zero_field_error();
    test_zero_field_learned();
    test_flat_cell();
    test_depth();
    test_south_pole();
    test_no_chatter();
    test_release_gap();
    test_resting_finger();
    test_rest_frozen();
    test_held_at_boot();
    test_rest_ignores_dips();
    test_drift();
    test_dead_sensor();
    test_press_order();
    test_idle_rate();
    test_stored_range();
    test_magnet_nearby();
    test_switch_swap();
    test_switch_swap_quick();
    test_switch_missing_at_boot();
    test_switch_taken_out_again();
    test_recalibrate();

    printf("\n%s: %d failed\n", failures ? "FAIL" : "PASS", failures);
    return failures ? 1 : 0;
}
