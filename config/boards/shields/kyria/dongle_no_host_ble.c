/*
 * Keeps the dongle invisible to hosts, see CMakeLists.txt.
 *
 * SPDX-License-Identifier: MIT
 */

#include <zephyr/bluetooth/bluetooth.h>

int __wrap_bt_le_adv_start(const struct bt_le_adv_param *param, const struct bt_data *ad,
                           size_t ad_len, const struct bt_data *sd, size_t sd_len) {
    // Report success so ZMK's advertising state settles instead of retrying
    return 0;
}
