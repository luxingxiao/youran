idf_component_register(
    SRCS "Settings.cpp" "service/settings_service.cpp" "assets/img_app_settings.c"
    INCLUDE_DIRS "." "service"
    REQUIRES ble_service app_support bsp_extra brookesia_core lvgl esp32_s3_touch_amoled_1_75c network_service esp_netif location_service battery_service
    PRIV_REQUIRES nvs_flash esp_wifi esp_app_format esp_system esp_hw_support spi_flash esp_psram
    WHOLE_ARCHIVE
)
target_compile_options(${COMPONENT_LIB} PRIVATE -Wno-missing-field-initializers)
