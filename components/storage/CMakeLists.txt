idf_component_register(
    SRCS "app_storage.c" "settings.c" "settings_logic.c"
    INCLUDE_DIRS "include"
    REQUIRES nvs_flash littlefs
)
