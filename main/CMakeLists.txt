idf_component_register(
    SRCS "main.cpp"
    INCLUDE_DIRS "."
    REQUIRES board storage app_core map net services ota ui web nvs_flash esp_app_format
)
