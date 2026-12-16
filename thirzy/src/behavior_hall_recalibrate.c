/*
 * &hall_cal: recalibrates the Hall-effect keys, on both halves (global
 * locality: the central runs it on every peripheral too). Acts on release,
 * so the key that triggered it is on its way up.
 *
 * SPDX-License-Identifier: MIT
 */

#define DT_DRV_COMPAT thirzy_behavior_hall_recalibrate

#include <zephyr/device.h>
#include <zephyr/logging/log.h>

#include <drivers/behavior.h>
#include <zmk/behavior.h>

#include <thirzy/hall_matrix.h>

LOG_MODULE_REGISTER(thirzy_hall_cal, CONFIG_THIRZY_LOG_LEVEL);

static int on_pressed(struct zmk_behavior_binding *binding,
                      struct zmk_behavior_binding_event event) {
    return ZMK_BEHAVIOR_OPAQUE;
}

static int on_released(struct zmk_behavior_binding *binding,
                       struct zmk_behavior_binding_event event) {
    LOG_INF("Recalibration requested");
    thirzy_hall_matrix_recalibrate();
    return ZMK_BEHAVIOR_OPAQUE;
}

static const struct behavior_driver_api behavior_hall_cal_api = {
    .binding_pressed = on_pressed,
    .binding_released = on_released,
    .locality = BEHAVIOR_LOCALITY_GLOBAL,
#if IS_ENABLED(CONFIG_ZMK_BEHAVIOR_METADATA)
    .get_parameter_metadata = zmk_behavior_get_empty_param_metadata,
#endif
};

#define HALL_CAL_INST(n)                                                                           \
    BEHAVIOR_DT_INST_DEFINE(n, NULL, NULL, NULL, NULL, POST_KERNEL,                                \
                            CONFIG_KERNEL_INIT_PRIORITY_DEFAULT, &behavior_hall_cal_api);

DT_INST_FOREACH_STATUS_OKAY(HALL_CAL_INST)
