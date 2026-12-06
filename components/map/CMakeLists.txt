# Map: Web Mercator math (geo.c) and aircraft tracking table (ac_track.c), both
# pure C, plus the tile LRU cache (PSRAM), the SD card tile loader task and the
# PNG tile decoder for optional online tiles (inflate from the ESP32-S3 ROM).
# No LVGL here: the UI owns drawing.
idf_component_register(
    SRCS "ac_track.c" "geo.c" "png_tile.c" "tile_cache.c" "tile_loader.c"
    INCLUDE_DIRS "include"
    REQUIRES app_core
    PRIV_REQUIRES heap esp_timer vfs esp_rom
)
