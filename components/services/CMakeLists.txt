idf_component_register(
    SRCS "net_worker.c"
    INCLUDE_DIRS "include"
    REQUIRES app_core net cjson
    PRIV_REQUIRES storage esp_timer ota
)
