# Decimal engine study on the ESP32-S3 (M5Stack CoreS3-SE), ESP-IDF v6.1.1.
#   . ~/esp/esp-idf/export.sh
#   idf.py -C research/decmath/platforms/esp32s3 build
#   idf.py -C research/decmath/platforms/esp32s3 -p /dev/ttyACM0 flash
# Variants for the size measurement (tools/esp_sizes.py) add an sdkconfig
# overlay: -D SDKCONFIG_DEFAULTS="sdkconfig.defaults;variants/only_X" -B build-X.
cmake_minimum_required(VERSION 3.22)
set(COMPONENTS main)
include($ENV{IDF_PATH}/tools/cmake/project.cmake)
project(decmath_s3)
