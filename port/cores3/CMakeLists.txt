# ESP200 on the M5Stack CoreS3-SE. Build with ESP-IDF v6.1.1:
#   . ~/esp/esp-idf/export.sh
#   idf.py -C port/cores3 build
#   idf.py -C port/cores3 -p /dev/ttyACM0 flash monitor
cmake_minimum_required(VERSION 3.22)

# The core component is shared by every board's port.
set(EXTRA_COMPONENT_DIRS ${CMAKE_CURRENT_LIST_DIR}/../components)
# Only what the port uses, to keep the build short.
set(COMPONENTS main)

include($ENV{IDF_PATH}/tools/cmake/project.cmake)
project(esp200)
