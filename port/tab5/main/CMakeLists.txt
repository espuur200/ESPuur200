# The Tab5's own part of the port: the expanders and rails, the MIPI-DSI
# panel and the storage. Everything else is in port/components/e200port.
idf_component_register(
  SRCS board.c hal_display.c storage.c touch.c survey.c
  INCLUDE_DIRS .
  REQUIRES e200port e200core
  PRIV_REQUIRES freertos log esp_driver_i2c esp_driver_i2s espressif__esp_lcd_touch espressif__esp_lcd_touch_st7123 esp_timer esp_driver_gpio esp_driver_ledc
                esp_lcd esp_mm esp_hw_support nvs_flash sdmmc esp_driver_gpio
  # e200port and the core call the functions defined here.
  WHOLE_ARCHIVE)

target_compile_options(${COMPONENT_LIB} PRIVATE
  -std=gnu11 -Wextra -Wshadow -Wconversion -Wno-sign-conversion)
