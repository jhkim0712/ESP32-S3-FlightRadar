# Unit tests for pure logic (ADS-B parser, airport table, Web Mercator).
# Build:  cd test ; idf.py set-target esp32s3 ; idf.py build
# Run:    idf.py -p COMx flash monitor   (tests run at boot)
# NOTE: keep IDF build/config files ASCII-only (Windows cp949 locale).
cmake_minimum_required(VERSION 3.16)

# Only what the tests need: no board/LVGL/Wi-Fi components.
set(COMPONENTS main)

include($ENV{IDF_PATH}/tools/cmake/project.cmake)
project(flight_radar_test)
