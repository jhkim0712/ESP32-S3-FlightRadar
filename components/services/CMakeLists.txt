idf_component_register(
    SRCS "net_worker.c" "adsb_client.c" "adsb_parse.c" "airport_db.c" "tile_fetch.c"
    INCLUDE_DIRS "include"
    REQUIRES app_core net storage cjson
    PRIV_REQUIRES esp_timer ota map esp_http_client mbedtls esp_app_format
)
