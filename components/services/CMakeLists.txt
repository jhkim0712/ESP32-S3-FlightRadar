idf_component_register(
    SRCS "net_worker.c" "fr24_client.c" "fr24_parse.c"
    INCLUDE_DIRS "include"
    REQUIRES app_core net cjson
    PRIV_REQUIRES storage esp_timer ota
)
