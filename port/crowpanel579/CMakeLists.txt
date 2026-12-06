# ESPuur200 on Elecrow's CrowPanel ESP32-S3 5.79" E-Paper (792x272). Build with ESP-IDF
# v6.1.1:
#   . ~/esp/esp-idf/export.sh
#   idf.py -C port/crowpanel579 build
#   idf.py -C port/crowpanel579 -p /dev/ttyUSB0 flash monitor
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
