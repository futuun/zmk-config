/*
 * Runs repeat_keys.c on the host with a made-up keymap: what it presses, and
 * when.
 *
 * SPDX-License-Identifier: MIT
 */

#include <stdio.h>
#include <string.h>

#include "repeat_keys.h"

#define SHIFT 0x02

/* Positions */
enum { BACKSPACE, ARROW, LETTER, UNICODE, SHIFT_KEY, HOME_ROW, SPEED_KEY, KEYS };

static const struct repeat_settings settings[KEYS] = {
    [BACKSPACE] = {67, false, false}, [ARROW] = {25, false, false},   [UNICODE] = {17, true, false},
    [HOME_ROW] = {17, true, false},   [SHIFT_KEY] = {0, false, true}, [SPEED_KEY] = {0, false, true},
};

static struct repeat_keys rk;
static int64_t now, due;
static int presses[KEYS], releases[KEYS], first_at[KEYS];
static int depth_now;
static int percent;
static uint8_t mods;
static bool is_busy;
static int failures;

static void run(uint32_t position, uint8_t source, bool pressed, int64_t timestamp) {
    if (pressed && !presses[position]) {
        first_at[position] = now;
    }
    (pressed ? presses : releases)[position]++;
}
static uint8_t modifiers(void) { return mods; }
static int depth(uint32_t position) { return depth_now; }
static int speed_percent(void) { return percent; }
static bool busy(void) { return is_busy; }

static void expect(bool ok, const char *what) {
    printf("  %s %s\n", ok ? "ok  " : "FAIL", what);
    failures += !ok;
}

static void clear(void) {
    memset(presses, 0, sizeof(presses));
    memset(releases, 0, sizeof(releases));
}

static void setup(const char *name) {
    printf("%s\n", name);
    rk = (struct repeat_keys){.delay_ms = 200,
                              .tap_ms = 175,
                              .run = run,
                              .modifiers = modifiers,
                              .depth = depth,
                              .speed_percent = speed_percent,
                              .busy = busy};
    now = 1000;
    due = -1;
    depth_now = -1;
    percent = 100;
    mods = 0;
    is_busy = false;
    clear();
}

static void tick(void) {
    int next = repeat_keys_tick(&rk, now);
    due = next < 0 ? -1 : now + next;
}

static void wait(int ms) {
    for (int64_t end = now + ms; now < end;) {
        now++;
        if (due >= 0 && now >= due) {
            tick();
        }
    }
}

static void press(int key) {
    repeat_keys_press(&rk, key, 0, &settings[key], now, now);
    tick();
}

static void release(int key) {
    repeat_keys_release(&rk, key, 0, now);
    tick();
}

static bool near(int n, int want) { return n >= want - 1 && n <= want + 1; }

int main(void) {
    setup("Plain hold");
    press(ARROW);
    wait(199);
    expect(presses[ARROW] == 0, "nothing in the first 199 ms");
    wait(1001);
    expect(near(presses[ARROW], 26) && first_at[ARROW] == 1200, "then 25 per second");
    expect(presses[ARROW] == releases[ARROW], "each one let go and pressed again");
    release(ARROW);
    clear();
    wait(1000);
    expect(presses[ARROW] == 0, "stops when let go");

    setup("Faster the deeper it is");
    press(BACKSPACE);
    depth_now = 400;
    wait(1200);
    expect(near(presses[BACKSPACE], 28), "27 per second at 40%");
    depth_now = 1000;
    clear();
    wait(1000);
    /* Whole milliseconds: 14 instead of 14.9 */
    expect(presses[BACKSPACE] >= 66 && presses[BACKSPACE] <= 72, "67 at the bottom");
    depth_now = 700;
    clear();
    wait(1000);
    expect(near(presses[BACKSPACE], 48), "47 at 70%");
    depth_now = 50;
    wait(100);
    depth_now = 1000;
    clear();
    wait(100);
    expect(presses[BACKSPACE] >= 6, "speeds up at once when it goes from 5% to the bottom");

    setup("Tap, then hold");
    press(UNICODE);
    wait(1000);
    expect(presses[UNICODE] == 0, "a plain hold doesn't repeat");
    release(UNICODE);
    wait(50);
    press(UNICODE);
    wait(1000);
    expect(presses[UNICODE] == 0, "nor one long after the last press");
    release(UNICODE);
    wait(300);
    press(UNICODE);
    wait(60);
    release(UNICODE);
    wait(60);
    press(UNICODE);
    wait(1200);
    expect(near(presses[UNICODE], 18), "tapped and held: 17 per second");
    release(UNICODE);
    press(UNICODE);
    wait(20);
    release(UNICODE);
    press(LETTER);
    wait(20);
    release(LETTER);
    press(UNICODE);
    clear();
    wait(500);
    expect(presses[UNICODE] == 0, "not with another key in between");

    setup("Other keys");
    press(ARROW);
    wait(400);
    press(LETTER);
    clear();
    wait(500);
    expect(presses[ARROW] == 0, "a letter stops it");
    release(LETTER);
    wait(199);
    expect(presses[ARROW] == 0, "letting that go starts the delay again");
    wait(500);
    expect(presses[ARROW] > 10, "then it carries on");
    press(BACKSPACE);
    clear();
    wait(600);
    expect(presses[ARROW] == 0 && presses[BACKSPACE] > 5, "the last key pressed repeats");
    release(BACKSPACE);
    clear();
    wait(600);
    expect(presses[ARROW] > 5 && presses[BACKSPACE] == 0, "then the one still held");
    release(ARROW);

    setup("A speed key");
    press(BACKSPACE);
    wait(400);
    press(SPEED_KEY);
    percent = 10;
    clear();
    wait(1000);
    expect(near(presses[BACKSPACE], 7), "10 percent: goes on, at 6.7 per second");
    percent = 200;
    clear();
    wait(1000);
    expect(near(presses[BACKSPACE], 100), "200 percent: at most 100 per second");
    percent = 0;
    clear();
    wait(1000);
    expect(presses[BACKSPACE] == 0, "0 percent: stops");
    percent = 100;
    release(SPEED_KEY);
    wait(100);
    expect(presses[BACKSPACE] > 3, "back to full speed at once when let go");
    release(BACKSPACE);
    press(SPEED_KEY);
    percent = 10;
    press(BACKSPACE);
    clear();
    wait(1200);
    expect(near(presses[BACKSPACE], 7), "held before the key: the same");

    setup("Shift pressed meanwhile");
    press(ARROW);
    wait(400);
    mods = SHIFT;
    press(SHIFT_KEY);
    wait(150);
    clear();
    wait(400);
    expect(near(presses[ARROW], 10), "at once: carries on");
    mods = 0;
    release(SHIFT_KEY);
    clear();
    wait(400);
    expect(near(presses[ARROW], 10), "and after letting Shift go");
    press(HOME_ROW);
    wait(280);
    mods = SHIFT;
    clear();
    wait(400);
    expect(near(presses[ARROW], 10), "a home-row Shift, decided 280 ms later: carries on");
    mods = 0;
    release(HOME_ROW);

    setup("Still sending the last repeat");
    press(ARROW);
    is_busy = true;
    wait(400);
    expect(presses[ARROW] == 0, "waits");
    is_busy = false;
    wait(5);
    expect(presses[ARROW] == 1, "and goes on once it's out");

    setup("Layer change");
    press(ARROW);
    wait(400);
    repeat_keys_stop(&rk);
    clear();
    wait(400);
    expect(presses[ARROW] == 0, "stops");
    release(ARROW);
    press(ARROW);
    wait(400);
    expect(presses[ARROW] > 0, "until pressed again");

    printf("\n%s: %d failed\n", failures ? "FAIL" : "PASS", failures);
    return failures ? 1 : 0;
}
