# SPDX-License-Identifier: MIT

if(CONFIG_BATTERY_LEVEL)
    zephyr_library()
    # ZMK's headers are private to its app target
    zephyr_library_include_directories(${APPLICATION_SOURCE_DIR}/include)

    zephyr_library_sources(src/battery.c)
    zephyr_library_sources_ifdef(CONFIG_BATTERY_SENSOR src/battery_sensor.c)
    zephyr_library_sources_ifdef(CONFIG_BATTERY_NPM1300 src/battery_npm1300.c)
    zephyr_library_sources_ifdef(CONFIG_BATTERY_SIDES src/sides.c)
    zephyr_library_sources_ifdef(CONFIG_BATTERY_UPDATES src/updates.c)
    zephyr_library_sources_ifdef(CONFIG_BATTERY_CUTOFF src/cutoff.c)
endif()
