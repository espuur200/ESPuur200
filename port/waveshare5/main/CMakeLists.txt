# The ESP32-S3-Touch-LCD-5's own part of the port: the I2C bus and the
# CH422G expander, the RGB panel and the SD card. Everything else is in
# port/components/e200port.
idf_component_register(
  SRCS board.c hal_display.c storage.c
  INCLUDE_DIRS .
  REQUIRES e200port e200core
  PRIV_REQUIRES freertos log esp_driver_i2c esp_lcd esp_timer esp_pm
                esp_driver_spi esp_driver_gpio sdmmc
  # e200port and the core call the functions defined here.
  WHOLE_ARCHIVE)

target_compile_options(${COMPONENT_LIB} PRIVATE
  -std=gnu11 -Wextra -Wshadow -Wconversion -Wno-sign-conversion)
