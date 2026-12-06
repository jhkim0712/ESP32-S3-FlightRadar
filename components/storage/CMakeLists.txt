idf_component_register(
    SRCS "app_storage.c" "settings.c" "recent_airports.c"
    INCLUDE_DIRS "include"
    REQUIRES nvs_flash littlefs
)
