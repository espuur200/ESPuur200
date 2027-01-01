# ESPuur200's additions to ZMK (keyboard plan, "Keyboard firmware" in
# docs/dev/hardware/Dev-Keyboard-Firmware.md).
if(CONFIG_E200_BENCH OR CONFIG_E200_I2C_LINK OR CONFIG_E200_MODE_SWITCH OR
   CONFIG_E200_PCF8575 OR CONFIG_E200_PCA9685_INDICATORS OR CONFIG_E200_PWM_INDICATORS OR
   CONFIG_E200_BATTERY OR CONFIG_E200_BEHAVIOR_STANDBY)
  zephyr_library()
  zephyr_include_directories(include)
  zephyr_library_include_directories(${ZEPHYR_BASE}/../zmk/app/include)
  zephyr_library_sources_ifdef(CONFIG_E200_BENCH src/bench.c)
  zephyr_library_sources_ifdef(CONFIG_E200_I2C_LINK src/i2c_link.c)
  zephyr_library_sources_ifdef(CONFIG_E200_MODE_SWITCH src/mode.c)
  zephyr_library_sources_ifdef(CONFIG_E200_BENCH_BRIDGE src/bridge.c)
  zephyr_library_sources_ifdef(CONFIG_E200_PCF8575 src/pcf8575.c)
  zephyr_library_sources_ifdef(CONFIG_E200_PCA9685_INDICATORS src/pca9685_indicators.c)
  zephyr_library_sources_ifdef(CONFIG_E200_PWM_INDICATORS src/pwm_indicators.c)
  zephyr_library_sources_ifdef(CONFIG_E200_BATTERY src/battery.c)
  zephyr_library_sources_ifdef(CONFIG_E200_BEHAVIOR_STANDBY src/behavior_standby.c)
endif()
