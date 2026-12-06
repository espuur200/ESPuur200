# ESPuur200 on the M5Stack Tab5 (ESP32-P4, 1280x720 MIPI-DSI). Build with ESP-IDF
# v6.1.1:
#   . ~/esp/esp-idf/export.sh
#   idf.py -C port/tab5 set-target esp32p4   # once
#   idf.py -C port/tab5 build
#   idf.py -C port/tab5 -p /dev/serial/by-id/usb-Espressif_USB_JTAG_serial_debug_unit_* flash
# The port: docs/dev/hardware/Port-Tab5.md. Probe firmware (I2C scan, expander
# registers) that came first: git history, port/tab5/main/main.c at 599b450.
cmake_minimum_required(VERSION 3.22)

# The core and the port code are shared with every board's port.
set(EXTRA_COMPONENT_DIRS ${CMAKE_CURRENT_LIST_DIR}/../components
    # MicroLink, the tailnet client, with local changes (its README).
    ${CMAKE_CURRENT_LIST_DIR}/../../third_party/microlink)
# Only what the port uses, to keep the build short.
set(COMPONENTS main)

include($ENV{IDF_PATH}/tools/cmake/project.cmake)
project(esp200)

# MicroLink (steps 13i and 12) is built with ESP-IDF's -Werror at this project's -O2,
# where GCC flags two deliberate strncpy truncations into zeroed buffers
# (ml_peer_nvs.c, ml_wg_mgr.c) that its own CI at -Os does not see.
idf_component_get_property(microlink_lib microlink COMPONENT_LIB)
target_compile_options(${microlink_lib} PRIVATE -Wno-stringop-truncation)
