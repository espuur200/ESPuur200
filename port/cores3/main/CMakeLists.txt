# The CoreS3-SE's own part of the port: power and I/O start-up, the LCD and
# the SD card. Everything else is in port/components/e200port.
idf_component_register(
  SRCS board.c hal_display.c storage.c
  INCLUDE_DIRS .
  REQUIRES e200port e200core
  PRIV_REQUIRES esp_timer freertos log esp_driver_i2c esp_driver_i2s heap esp_driver_spi esp_lcd esp_driver_gpio
                esp_driver_sdspi sdmmc fatfs nvs_flash
  # e200port and the core call the functions defined here.
  WHOLE_ARCHIVE)

target_compile_options(${COMPONENT_LIB} PRIVATE
  -std=gnu11 -Wextra -Wshadow -Wconversion -Wno-sign-conversion)
