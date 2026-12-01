idf_component_register(
    SRCS "wifi_manager.c" "wifi_credentials.c" "portal_dns.c"
    INCLUDE_DIRS "."
    REQUIRES esp_wifi esp_event esp_netif nvs_flash esp_http_server esp_timer cjson lwip esp32_s3_touch_amoled_1_75c bsp_extra
    EMBED_FILES "root.html"
)
