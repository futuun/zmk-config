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
enum { BACKSPACE, ARROW, LETTER, UNICODE, SHIFT_KEY, HOME_ROW, SPEED_KEY, FIRE, JUMP, KEYS };

static const struct repeat_settings settings[KEYS] = {
    [BACKSPACE] = {.per_second = 67},
    [ARROW] = {.per_second = 25},
    [UNICODE] = {.per_second = 17, .after_tap = true},
    [HOME_ROW] = {.per_second = 17, .after_tap = true},
    [SHIFT_KEY] = {.goes_along = true},
    [SPEED_KEY] = {.goes_along = true},
    [FIRE] = {.per_second = 10, .goes_along = true, .turbo = true},
    [JUMP] = {.per_second = 99, .goes_along = true, .turbo = true},
};

static struct repeat_keys rk;
static int64_t now, due;
static int presses[KEYS], releases[KEYS], first_at[KEYS];
/* How long a key stayed down or let go between two repeats */
static int changed_at[KEYS], shortest[KEYS], longest[KEYS];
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

    int lasted = now - changed_at[position];

    if (changed_at[position]) {
        shortest[position] = lasted < shortest[position] ? lasted : shortest[position];
        longest[position] = lasted > longest[position] ? lasted : longest[position];
    }
    changed_at[position] = now;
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
    memset(changed_at, 0, sizeof(changed_at));
    memset(longest, 0, sizeof(longest));
    for (int key = 0; key < KEYS; key++) {
        shortest[key] = 1000000;
    }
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

    setup("Turbo button");
    press(FIRE);
    wait(49);
    expect(releases[FIRE] == 0, "down for 50 ms");
    wait(1);
    expect(releases[FIRE] == 1, "then let go, without the delay");
    wait(950);
    expect(near(presses[FIRE], 10) && near(releases[FIRE], 10), "10 per second");
    expect(shortest[FIRE] == 50 && longest[FIRE] == 50, "down and let go for 50 ms each");
    release(FIRE);
    clear();
    wait(1000);
    expect(presses[FIRE] == 0, "stops when let go");

    setup("Turbo let go of between two presses");
    press(FIRE);
    wait(70);
    expect(releases[FIRE] == 1 && presses[FIRE] == 0, "is up just then");
    release(FIRE);
    wait(1000);
    expect(presses[FIRE] == 0, "isn't pressed again");

    setup("Turbo at half the depth");
    depth_now = 500;
    press(FIRE);
    wait(2000);
    expect(near(presses[FIRE], 10), "half as often");
    expect(shortest[FIRE] == 100 && longest[FIRE] == 100, "for twice as long");

    setup("Fastest turbo");
    percent = 200;
    press(JUMP);
    wait(1000);
    expect(shortest[JUMP] == 17 && longest[JUMP] == 17, "17 ms each");
    expect(near(presses[JUMP], 29), "29 per second");

    setup("Two turbo buttons and a letter");
    press(FIRE);
    wait(20);
    press(JUMP);
    wait(10);
    press(ARROW);
    clear();
    wait(1200);
    expect(near(presses[FIRE], 12) && near(presses[JUMP], 35), "both go on");
    expect(near(presses[ARROW], 26), "and so does the letter");
    release(JUMP);
    clear();
    wait(1000);
    expect(near(presses[FIRE], 10) && near(presses[ARROW], 25), "also after letting one go");

    setup("Turbo and a layer change");
    press(FIRE);
    wait(400);
    repeat_keys_stop(&rk);
    clear();
    wait(400);
    expect(presses[FIRE] == 0 && releases[FIRE] == 0, "stops");

    printf("\n%s: %d failed\n", failures ? "FAIL" : "PASS", failures);
    return failures ? 1 : 0;
}
