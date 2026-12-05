idf_component_register(
    SRCS "app_state.c"
    INCLUDE_DIRS "include"
    REQUIRES esp_event
    PRIV_REQUIRES heap
)
