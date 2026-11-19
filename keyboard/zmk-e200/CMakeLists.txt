# ESP200's additions to ZMK (keyboard plan, "Keyboard firmware" in
# docs/architecture.md).
if(CONFIG_E200_BENCH OR CONFIG_E200_I2C_LINK)
  zephyr_library()
  zephyr_include_directories(include)
  zephyr_library_include_directories(${ZEPHYR_BASE}/../zmk/app/include)
  zephyr_library_sources_ifdef(CONFIG_E200_BENCH src/bench.c)
  zephyr_library_sources_ifdef(CONFIG_E200_I2C_LINK src/i2c_link.c)
endif()
