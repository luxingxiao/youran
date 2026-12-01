idf_component_register(
    SRCS "bsp_board.c"
    INCLUDE_DIRS "include"
    REQUIRES esp32_s3_touch_amoled_1_75c esp_wifi esp_event esp_netif nvs_flash esp_codec_dev
    PRIV_REQUIRES driver freertos
)
