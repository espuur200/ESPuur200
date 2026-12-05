# ESP200 on the M5Stack Tab5 (ESP32-P4). Build with ESP-IDF v6.1.1:
#   . ~/esp/esp-idf/export.sh
#   idf.py -C port/tab5 set-target esp32p4   # once
#   idf.py -C port/tab5 build
#   idf.py -C port/tab5 -p /dev/ttyACM0 flash
# For now this is the first-contact probe (docs/tab5_port.md): it reads the
# I2C bus and the expanders and writes nothing. The shared port code joins later.
cmake_minimum_required(VERSION 3.22)
include($ENV{IDF_PATH}/tools/cmake/project.cmake)
project(esp200)
