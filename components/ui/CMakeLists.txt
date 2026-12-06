idf_component_register(
    SRCS "detail_panel.c" "aircraft_layer.c" "ui_core.c" "ui_theme.c" "lv_mem_psram.c" "status_bar.c" "popup_ota.c" "map_view.c" "aircraft_layer.c" "detail_panel.c"
         "pages/page_radar.c" "pages/page_settings.c" "pages/page_airport_input.c"
    INCLUDE_DIRS "include"
    PRIV_INCLUDE_DIRS "."
    REQUIRES board app_core storage ota map lvgl esp_lvgl_port
    PRIV_REQUIRES esp_app_format
)

# LVGL (linked earlier) calls lv_malloc_core() etc. from lv_mem_psram.c; make the
# linker pull that object out of this archive even though nothing in ui uses it.
target_link_libraries(${COMPONENT_LIB} INTERFACE "-u lv_malloc_core")
