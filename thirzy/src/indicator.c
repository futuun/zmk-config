/*
 * Status light: an RGB LED as three plain LEDs on GPIOs (the XIAO's own).
 * Shows the signals of thirzy/indicator.h as blinks, from the system work
 * queue. The latest signal replaces whatever is showing.
 *
 * SPDX-License-Identifier: MIT
 */

#define DT_DRV_COMPAT thirzy_indicator

#include <zephyr/device.h>
#include <zephyr/devicetree.h>
#include <zephyr/drivers/gpio.h>
#include <zephyr/kernel.h>
#include <zephyr/pm/device.h>
#include <zephyr/sys/atomic.h>
#include <zephyr/sys/util.h>

#include <thirzy/indicator.h>

BUILD_ASSERT(DT_NUM_INST_STATUS_OKAY(DT_DRV_COMPAT) == 1, "Exactly one indicator is supported");

#define RED BIT(0)
#define GREEN BIT(1)
#define BLUE BIT(2)

#define BLINK_MS 150

static const struct gpio_dt_spec leds[] = {
    GPIO_DT_SPEC_INST_GET(0, red_gpios),
    GPIO_DT_SPEC_INST_GET(0, green_gpios),
    GPIO_DT_SPEC_INST_GET(0, blue_gpios),
};

/* blinks: that many, then off (0: until the next signal); solid: on until the next signal */
static const struct {
    uint8_t color;
    uint8_t blinks;
    bool solid;
} looks[] = {
    [THIRZY_SIGNAL_OFF] = {0, 0, true},
    [THIRZY_SIGNAL_SWITCH_OUT] = {RED | GREEN, 1, false},
    [THIRZY_SIGNAL_COUNTING] = {BLUE, 0, false},
    [THIRZY_SIGNAL_READY] = {BLUE, 0, true},
    [THIRZY_SIGNAL_DONE] = {GREEN, 2, false},
    [THIRZY_SIGNAL_FAILED] = {RED, 2, false},
};

/* Signal waiting to be shown, -1 for none */
static atomic_t next = ATOMIC_INIT(-1);
static enum thirzy_signal showing;
static int step;

static void set_color(uint8_t color) {
    for (int i = 0; i < ARRAY_SIZE(leds); i++) {
        gpio_pin_set_dt(&leds[i], (color & BIT(i)) != 0);
    }
}

static void run(struct k_work *work);
static K_WORK_DELAYABLE_DEFINE(run_work, run);

static void run(struct k_work *work) {
    atomic_val_t signal = atomic_set(&next, -1);

    if (signal >= 0) {
        showing = signal;
        step = 0;
    }

    if (looks[showing].solid) {
        set_color(looks[showing].color);
        return;
    }
    if (looks[showing].blinks && step >= 2 * looks[showing].blinks) {
        set_color(0);
        return;
    }

    set_color(step % 2 == 0 ? looks[showing].color : 0);
    step++;
    k_work_schedule(&run_work, K_MSEC(BLINK_MS));
}

void thirzy_indicate(enum thirzy_signal signal) {
    atomic_set(&next, signal);
    k_work_reschedule(&run_work, K_NO_WAIT);
}

#if IS_ENABLED(CONFIG_PM_DEVICE)
/* Before System OFF, where the pins keep their state */
static int indicator_pm_action(const struct device *dev, enum pm_device_action action) {
    if (action == PM_DEVICE_ACTION_SUSPEND) {
        k_work_cancel_delayable(&run_work);
        set_color(0);
    }
    return 0;
}
#endif

static int indicator_init(const struct device *dev) {
    for (int i = 0; i < ARRAY_SIZE(leds); i++) {
        if (!gpio_is_ready_dt(&leds[i])) {
            return -ENODEV;
        }

        int err = gpio_pin_configure_dt(&leds[i], GPIO_OUTPUT_INACTIVE);
        if (err) {
            return err;
        }
    }
    return 0;
}

PM_DEVICE_DT_INST_DEFINE(0, indicator_pm_action);

DEVICE_DT_INST_DEFINE(0, indicator_init, PM_DEVICE_DT_INST_GET(0), NULL, NULL, POST_KERNEL,
                      CONFIG_KERNEL_INIT_PRIORITY_DEVICE, NULL);
