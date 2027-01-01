# The Palmtop's Display Board: its own part of the port. The panel and its
# wiring are the CrowPanel's, so its display driver is that board's file,
# built here as it is; its board.h says what it asks of board.c.
# Everything else is in port/components/e200port.
set(crowpanel ../../crowpanel579/main)
idf_component_register(
  SRCS board.c audio.c codec.c controls.c storage.c ${crowpanel}/hal_display.c
  INCLUDE_DIRS .
  PRIV_INCLUDE_DIRS ${crowpanel}
  REQUIRES e200port e200core
  PRIV_REQUIRES freertos log esp_driver_i2c esp_driver_i2s esp_timer esp_pm
                esp_driver_spi esp_driver_gpio esp_hw_support esp_rom soc sdmmc
  # e200port and the core call the functions defined here.
  WHOLE_ARCHIVE)

target_compile_options(${COMPONENT_LIB} PRIVATE
  -std=gnu11 -Wextra -Wshadow -Wconversion -Wno-sign-conversion)
