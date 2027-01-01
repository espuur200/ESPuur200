# The port code every ESP32-S3 board shares: the start-up, keys from the
# console and the keyboards, Wi-Fi and TLS, the uploads over the console,
# the SD card, the storage checks, power states and the tailnet. Each board's project
# has a `main` component with the rest (board.c, hal_display.c, storage.c);
# port.h is the boundary between the two.
#
# A keyboard source switched off in menuconfig is left out of the build.
set(srcs main.c hal_audio.c hal_keys.c hal_system.c hal_tls.c
         settings_upload.c dict_upload.c fonts.c storage_flash.c storage_sd.c storage_test.c calc_bench.c opus_bench.c keyboard.c power.c rx8130.c)
if(CONFIG_ESP200_NETWORK)
  list(APPEND srcs hal_net.c)
else()
  list(APPEND srcs no_net.c)
endif()
if(CONFIG_ESP200_BLE_KEYBOARD)
  list(APPEND srcs ble_keyboard.c)
endif()
if(CONFIG_ESP200_I2C_KEYBOARD)
  list(APPEND srcs i2c_keyboard.c)
endif()
if(CONFIG_ESP200_TAILNET)
  list(APPEND srcs tailnet.c)
endif()
if(CONFIG_ESP200_SSH)
  list(APPEND srcs hal_ssh.c)
endif()

idf_component_register(
  SRCS ${srcs}
  INCLUDE_DIRS .
  # port.h's own includes: the keyboard's I2C bus and the core's types.
  REQUIRES e200core esp_driver_i2c esp_driver_sdmmc
  PRIV_REQUIRES esp_timer esp_app_format esp_partition heap freertos log esp_driver_usb_serial_jtag esp_driver_uart
                esp_driver_gpio esp_driver_i2s fatfs wear_levelling esp_hw_support esp_pm
                esp_driver_sdspi esp_driver_spi sdmmc
                esp_wifi esp_netif esp_event nvs_flash mbedtls bt esp_hid
                # MicroLink (third_party/microlink) is required whether or not
                # CONFIG_ESP200_TAILNET is on: this build system cannot
                # make a requirement depend on Kconfig. Without tailnet.c
                # nothing calls it and the linker leaves it out.
                microlink
                # The same for libssh2 and CONFIG_ESP200_SSH (hal_ssh.c).
                libssh2
  # The core calls the e200_hal_* functions defined here, and this
  # component calls the board's (port.h), so keep every object.
  WHOLE_ARCHIVE)

target_compile_options(${COMPONENT_LIB} PRIVATE
  -std=gnu11 -Wextra -Wshadow -Wconversion -Wno-sign-conversion)

if(CONFIG_ESP200_BLE_KEYBOARD)
  # ble_keyboard.c sees the HID host's link events first, to encrypt the
  # link before the host reads the keyboard (see link_event there).
  target_link_libraries(${COMPONENT_LIB} INTERFACE "-Wl,--wrap=ble_gap_connect")
  # NimBLE's headers do not build with -Wconversion.
  set_source_files_properties(ble_keyboard.c PROPERTIES COMPILE_OPTIONS -Wno-conversion)
endif()
