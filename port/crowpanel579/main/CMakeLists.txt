# The CrowPanel 5.79" E-Paper's own part of the port: the supplies, the
# e-paper panel and the SD card. Everything else is in
# port/components/e200port.
idf_component_register(
  SRCS board.c hal_display.c storage.c
  INCLUDE_DIRS .
  REQUIRES e200port e200core
  PRIV_REQUIRES freertos log esp_driver_i2c esp_timer esp_pm
                esp_driver_spi esp_driver_gpio sdmmc
  # e200port and the core call the functions defined here.
  WHOLE_ARCHIVE)

target_compile_options(${COMPONENT_LIB} PRIVATE
  -std=gnu11 -Wextra -Wshadow -Wconversion -Wno-sign-conversion)
