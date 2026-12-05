idf_component_register(SRCS "main.c" "board.c" "hal_display.c"
                       REQUIRES esp_driver_i2c esp_driver_gpio esp_driver_ledc esp_lcd esp_mm
                       PRIV_REQUIRES esp_hw_support)
