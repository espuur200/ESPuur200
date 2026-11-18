# ESP200's additions to ZMK (keyboard plan, "Keyboard firmware" in
# docs/architecture.md).
if(CONFIG_E200_BENCH)
  zephyr_library()
  zephyr_library_sources(src/bench.c)
  zephyr_library_include_directories(${ZEPHYR_BASE}/../zmk/app/include)
endif()
