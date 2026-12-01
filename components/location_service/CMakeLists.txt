idf_component_register(
    SRCS "location_service.c"
    INCLUDE_DIRS "."
    REQUIRES esp_http_client cjson network_service
    PRIV_REQUIRES esp_timer freertos
)
