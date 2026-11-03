zephyr_library()
# ZMK's headers are private to its app target
zephyr_library_include_directories(${CMAKE_SOURCE_DIR}/include)

if(CONFIG_SHIELD_KYRIA_REV3_D_DONGLE)
    # Dongle: USB to the host only. ZMK can't build BLE split without its host
    # BLE code, so host Bluetooth is cut at link time instead: bt_le_adv_start()
    # is only called by ZMK's host profiles on a central (the halves advertise,
    # the dongle just scans for them), and the wrap turns it into a no-op.
    # Never advertising means no host can find or pair with the dongle.
    zephyr_library_sources(dongle_no_host_ble.c)
    zephyr_ld_options(-Wl,--wrap=bt_le_adv_start)

    if(CONFIG_ZMK_DISPLAY)
        zephyr_library_sources(
            display/status_screen.c
            display/halves_battery.c
            display/modifiers.c
            display/modifier_glyphs.c
            display/iosevka_28.c
        )
        # Tells the screen which half disconnected, see halves_battery.c
        zephyr_ld_options(-Wl,--wrap=zmk_input_split_peripheral_disconnected)
    endif()
else()
    # Halves: battery and USB power for the dongle's screen
    zephyr_library_sources(half_power.c)
endif()
