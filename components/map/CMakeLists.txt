# Map: Web Mercator math (geo.c, pure C), tile LRU cache (PSRAM) and the SD
# card tile loader task. No LVGL here: the UI owns drawing.
idf_component_register(
    SRCS "geo.c" "tile_cache.c" "tile_loader.c"
    INCLUDE_DIRS "include"
    REQUIRES app_core
    PRIV_REQUIRES heap esp_timer vfs
)
