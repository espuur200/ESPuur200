idf_component_register(
  SRCS main.c board.c hal_display.c hal_keys.c hal_net.c hal_system.c hal_tls.c
       settings_upload.c dict_upload.c storage.c storage_test.c
  INCLUDE_DIRS .
  REQUIRES e200core esp_timer heap freertos log esp_driver_i2c esp_driver_spi esp_lcd
           esp_driver_usb_serial_jtag esp_driver_gpio esp_driver_sdspi
           sdmmc fatfs wear_levelling esp_hw_support
           esp_wifi esp_netif esp_event nvs_flash mbedtls
  # The core calls the e200_hal_* functions defined here, and it links after
  # this component, so keep every object.
  WHOLE_ARCHIVE)

target_compile_options(${COMPONENT_LIB} PRIVATE
  -std=gnu11 -Wextra -Wshadow -Wconversion -Wno-sign-conversion)
