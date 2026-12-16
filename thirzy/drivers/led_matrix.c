/*
 * LED matrix: an IS31FL3733 on I2C driving the 11 x 11 LED board.
 *
 * Nothing is drawn yet, so the chip is kept in software shutdown (~3 uA).
 * It runs from the battery side and keeps its registers through a reset of
 * the controller, so init shuts it down explicitly in case an earlier
 * firmware left it on.
 *
 * The LED switch (SW3) holds the chip's SDB pin. While it is open the chip
 * is in hardware shutdown and only its function registers (page 3) take
 * writes: anything for the LED pages waits until the switch closes. The
 * switch also reaches an input (LED_EN), which this only ever reads.
 *
 * CONFIG_THIRZY_LED_MATRIX_TEST_PIXEL lights one pixel instead, to check the
 * board's orientation on the bench: (CS9, SW1) must be the top-left.
 *
 * Registers, IS31FL3733 datasheet rev. G: pages are picked through 0xFD,
 * which must be unlocked through 0xFE right before every write to it.
 *
 * SPDX-License-Identifier: MIT
 */

#define DT_DRV_COMPAT thirzy_led_matrix

#include <zephyr/device.h>
#include <zephyr/devicetree.h>
#include <zephyr/drivers/gpio.h>
#include <zephyr/drivers/i2c.h>
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>
#include <zephyr/pm/device.h>

#include <thirzy/led_matrix.h>

LOG_MODULE_REGISTER(thirzy_leds, CONFIG_THIRZY_LOG_LEVEL);

BUILD_ASSERT(DT_NUM_INST_STATUS_OKAY(DT_DRV_COMPAT) == 1, "Exactly one LED matrix is supported");

#define REG_PAGE 0xFD
#define REG_PAGE_LOCK 0xFE
#define PAGE_UNLOCK 0xC5

#define PAGE_LED_ONOFF 0 /* 24 bytes: one bit per LED */
#define PAGE_PWM 1       /* 192 bytes: one byte per LED */
#define PAGE_FUNCTION 3

#define FN_CONFIG 0x00
#define FN_GLOBAL_CURRENT 0x01

/*
 * Configuration register: D0 is SSD (0 = software shutdown). D5:D3 select
 * the PWM frequency on the IS31FL3733B, and are reserved on this plain
 * part: they are always written as 0, their reset value.
 */
#define CONFIG_SHUTDOWN 0x00
#define CONFIG_NORMAL 0x01

#define LED_EN_SETTLE K_MSEC(20)

static const struct i2c_dt_spec bus = I2C_DT_SPEC_INST_GET(0);
static const struct gpio_dt_spec led_en = GPIO_DT_SPEC_INST_GET(0, led_en_gpios);

static struct gpio_callback led_en_cb;
static void led_en_changed(struct k_work *work);
static K_WORK_DELAYABLE_DEFINE(led_en_work, led_en_changed);

static bool chip_answers;
static bool switch_on;

static int select_page(uint8_t page) {
    int err = i2c_reg_write_byte_dt(&bus, REG_PAGE_LOCK, PAGE_UNLOCK);

    return err ? err : i2c_reg_write_byte_dt(&bus, REG_PAGE, page);
}

static int write_function(uint8_t reg, uint8_t value) {
    int err = select_page(PAGE_FUNCTION);

    return err ? err : i2c_reg_write_byte_dt(&bus, reg, value);
}

int thirzy_led_matrix_off(void) { return write_function(FN_CONFIG, CONFIG_SHUTDOWN); }

#if IS_ENABLED(CONFIG_THIRZY_LED_MATRIX_TEST_PIXEL)

/* Low current: fine even on USB with no cell */
#define TEST_GLOBAL_CURRENT 16
#define TEST_PWM 128
#define TEST_CS 9
#define TEST_SW 1

/* A page written from register 0 on: the chip steps through the registers */
static int write_page(uint8_t page, const uint8_t *data, size_t len) {
    int err = select_page(page);

    return err ? err : i2c_burst_write_dt(&bus, 0x00, data, len);
}

/* Only (CS9, SW1) on; CS12-16 and SW12 drive nothing and stay off */
static int paint_test_pixel(void) {
    uint8_t onoff[24] = {0};
    uint8_t pwm[192] = {0};

    onoff[(TEST_SW - 1) * 2 + (TEST_CS - 1) / 8] = BIT((TEST_CS - 1) % 8);
    pwm[(TEST_SW - 1) * 16 + (TEST_CS - 1)] = TEST_PWM;

    int err = write_page(PAGE_LED_ONOFF, onoff, sizeof(onoff));
    if (!err) {
        err = write_page(PAGE_PWM, pwm, sizeof(pwm));
    }
    if (!err) {
        err = write_function(FN_GLOBAL_CURRENT, TEST_GLOBAL_CURRENT);
    }
    if (!err) {
        err = write_function(FN_CONFIG, CONFIG_NORMAL);
    }
    if (err) {
        LOG_ERR("Painting the test pixel failed (%d)", err);
    } else {
        LOG_INF("Test pixel (CS%d, SW%d) on: it should be the top-left", TEST_CS, TEST_SW);
    }
    return err;
}

#endif /* IS_ENABLED(CONFIG_THIRZY_LED_MATRIX_TEST_PIXEL) */

static void led_en_changed(struct k_work *work) {
    bool on = gpio_pin_get_dt(&led_en) > 0;

    if (on == switch_on) {
        return;
    }
    switch_on = on;
    LOG_INF("LED switch %s", on ? "on" : "off");

#if IS_ENABLED(CONFIG_THIRZY_LED_MATRIX_TEST_PIXEL)
    /* The LED pages took no writes while the switch was off */
    if (on && chip_answers) {
        paint_test_pixel();
    }
#endif
}

static void led_en_isr(const struct device *port, struct gpio_callback *cb, uint32_t pins) {
    k_work_reschedule(&led_en_work, LED_EN_SETTLE);
}

static int led_matrix_init(const struct device *dev) {
    if (!i2c_is_ready_dt(&bus)) {
        LOG_ERR("I2C bus not ready");
        return -ENODEV;
    }
    if (!gpio_is_ready_dt(&led_en)) {
        LOG_ERR("LED_EN GPIO not ready");
        return -ENODEV;
    }

    /* No pull: the board has a 1 MOhm pull-down, and the switch pulls up */
    int err = gpio_pin_configure_dt(&led_en, GPIO_INPUT);
    if (err) {
        LOG_ERR("LED_EN setup failed (%d)", err);
        return err;
    }
    switch_on = gpio_pin_get_dt(&led_en) > 0;

    /* The function page takes writes even in hardware shutdown */
    err = thirzy_led_matrix_off();
    chip_answers = !err;
    if (err) {
        LOG_WRN("IS31FL3733 at 0x%02x doesn't answer (%d)", bus.addr, err);
    } else {
        LOG_INF("IS31FL3733 in software shutdown, LED switch %s", switch_on ? "on" : "off");
    }

#if IS_ENABLED(CONFIG_THIRZY_LED_MATRIX_TEST_PIXEL)
    if (chip_answers && switch_on) {
        paint_test_pixel();
    }
#endif

    gpio_init_callback(&led_en_cb, led_en_isr, BIT(led_en.pin));
    err = gpio_add_callback_dt(&led_en, &led_en_cb);
    if (!err) {
        err = gpio_pin_interrupt_configure_dt(&led_en, GPIO_INT_EDGE_BOTH);
    }
    if (err) {
        LOG_ERR("LED_EN interrupt setup failed (%d)", err);
    }

    return 0;
}

#if IS_ENABLED(CONFIG_PM_DEVICE)

static int led_matrix_pm_action(const struct device *dev, enum pm_device_action action) {
    switch (action) {
    case PM_DEVICE_ACTION_SUSPEND:
        gpio_pin_interrupt_configure_dt(&led_en, GPIO_INT_DISABLE);
        k_work_cancel_delayable(&led_en_work);
        /* May fail if the I2C bus went first; the cutoff shuts down before */
        if (thirzy_led_matrix_off()) {
            LOG_DBG("Software shutdown on suspend failed");
        }
        return 0;

    case PM_DEVICE_ACTION_RESUME:
        return gpio_pin_interrupt_configure_dt(&led_en, GPIO_INT_EDGE_BOTH);

    default:
        return -ENOTSUP;
    }
}

#endif /* IS_ENABLED(CONFIG_PM_DEVICE) */

PM_DEVICE_DT_INST_DEFINE(0, led_matrix_pm_action);

DEVICE_DT_INST_DEFINE(0, led_matrix_init, PM_DEVICE_DT_INST_GET(0), NULL, NULL, POST_KERNEL,
                      CONFIG_THIRZY_LED_MATRIX_INIT_PRIORITY, NULL);
