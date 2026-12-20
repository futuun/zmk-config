# SPDX-License-Identifier: MIT

# Nothing to build for targets without the Thirzy shield (settings_reset)
if(CONFIG_KSCAN_HALL_MATRIX OR CONFIG_THIRZY_LED_MATRIX OR CONFIG_THIRZY_BATTERY_CUTOFF
   OR CONFIG_THIRZY_INDICATOR)
    zephyr_library()
    zephyr_include_directories(include)
    # ZMK's headers are private to its app target
    zephyr_library_include_directories(${APPLICATION_SOURCE_DIR}/include)

    zephyr_library_sources_ifdef(CONFIG_KSCAN_HALL_MATRIX
                                 drivers/kscan_hall_matrix.c drivers/hall_keys.c)
    zephyr_library_sources_ifdef(CONFIG_THIRZY_LED_MATRIX drivers/led_matrix.c)
    zephyr_library_sources_ifdef(CONFIG_THIRZY_INDICATOR src/indicator.c)
    zephyr_library_sources_ifdef(CONFIG_THIRZY_BEHAVIOR_HALL_RECALIBRATE
                                 src/behavior_hall_recalibrate.c)
    zephyr_library_sources_ifdef(CONFIG_THIRZY_BATTERY_CUTOFF src/battery_cutoff.c)
    zephyr_library_sources_ifdef(CONFIG_THIRZY_ANALOG_MOUSE src/analog_mouse.c)
    zephyr_library_sources_ifdef(CONFIG_THIRZY_BEHAVIOR_ANALOG_MOUSE src/behavior_analog_mouse.c)
    zephyr_library_sources_ifdef(CONFIG_THIRZY_BEHAVIOR_ANALOG_SPEED src/behavior_analog_speed.c)
endif()
