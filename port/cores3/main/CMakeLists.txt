idf_component_register(
  SRCS main.c board.c hal_display.c hal_keys.c hal_net.c hal_system.c hal_tls.c
       settings_upload.c dict_upload.c storage.c storage_test.c ble_keyboard.c
       i2c_keyboard.c
  INCLUDE_DIRS .
  REQUIRES e200core esp_timer heap freertos log esp_driver_i2c esp_driver_spi esp_lcd
           esp_driver_usb_serial_jtag esp_driver_gpio esp_driver_sdspi
           sdmmc fatfs wear_levelling esp_hw_support
           esp_wifi esp_netif esp_event nvs_flash mbedtls bt esp_hid
  # The core calls the e200_hal_* functions defined here, and it links after
  # this component, so keep every object.
  WHOLE_ARCHIVE)

target_compile_options(${COMPONENT_LIB} PRIVATE
  -std=gnu11 -Wextra -Wshadow -Wconversion -Wno-sign-conversion)

# ble_keyboard.c sees the HID host's link events first, to encrypt the link
# before the host reads the keyboard (see link_event there).
target_link_libraries(${COMPONENT_LIB} INTERFACE "-Wl,--wrap=ble_gap_connect")

# NimBLE's headers do not build with -Wconversion.
set_source_files_properties(ble_keyboard.c PROPERTIES COMPILE_OPTIONS -Wno-conversion)
