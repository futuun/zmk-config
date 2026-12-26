# SPDX-License-Identifier: MIT

# Nothing to build for targets without the Thirzy shield (settings_reset)
if(CONFIG_KSCAN_HALL_MATRIX OR CONFIG_THIRZY_INDICATOR)
    zephyr_library()
    zephyr_include_directories(include)
    # ZMK's headers are private to its app target
    zephyr_library_include_directories(${APPLICATION_SOURCE_DIR}/include)

    zephyr_library_sources_ifdef(CONFIG_KSCAN_HALL_MATRIX
                                 drivers/kscan_hall_matrix.c drivers/hall_keys.c)
    zephyr_library_sources_ifdef(CONFIG_THIRZY_SCAN_VOLTAGE drivers/scan_voltage.c)
    zephyr_library_sources_ifdef(CONFIG_THIRZY_INDICATOR src/indicator.c)
    zephyr_library_sources_ifdef(CONFIG_THIRZY_BEHAVIOR_HALL_RECALIBRATE
                                 src/behavior_hall_recalibrate.c)
    zephyr_library_sources_ifdef(CONFIG_THIRZY_KEY_LISTS src/key_lists.c)
    zephyr_library_sources_ifdef(CONFIG_THIRZY_KEY_REPEAT src/key_repeat.c src/repeat_keys.c)
    zephyr_library_sources_ifdef(CONFIG_THIRZY_ANALOG_MOUSE src/analog_mouse.c)
    zephyr_library_sources_ifdef(CONFIG_THIRZY_ANALOG_STICK src/analog_stick.c)
    zephyr_library_sources_ifdef(CONFIG_THIRZY_HID_DEVICE
                                 src/hid_device.c src/behavior_button_press.c)
    zephyr_library_sources_ifdef(CONFIG_THIRZY_GAMEPAD src/gamepad.c)
    zephyr_library_sources_ifdef(CONFIG_THIRZY_SPACE_MOUSE src/space_mouse.c)
    zephyr_library_sources_ifdef(CONFIG_THIRZY_BEHAVIOR_ANALOG_AXIS src/behavior_analog_axis.c)
    zephyr_library_sources_ifdef(CONFIG_THIRZY_BEHAVIOR_ANALOG_SPEED src/behavior_analog_speed.c)
    zephyr_library_sources_ifdef(CONFIG_THIRZY_REPORT_RATE_TEST src/report_rate_test.c)
endif()
