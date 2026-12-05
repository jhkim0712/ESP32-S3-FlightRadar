# ESP32-S3-Touch-LCD-7 Flight Radar
# ESP-IDF v6.1+
#
# Firmware version comes from version.txt -> esp_app_desc_t.version,
# used by the GitHub Release OTA check. CI overrides it from the tag.
# NOTE: keep IDF build/config files ASCII-only (Windows cp949 locale).
cmake_minimum_required(VERSION 3.16)

include($ENV{IDF_PATH}/tools/cmake/project.cmake)
project(flight_radar)

# LittleFS image of assets/ (fonts) is built and flashed together with
# the app by `idf.py flash`. It overwrites the "storage" partition.
littlefs_create_partition_image(storage assets FLASH_IN_PROJECT)
