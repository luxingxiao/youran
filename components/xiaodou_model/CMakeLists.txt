idf_component_register(SRCS "speech.cpp" "icon.c" "binding.cpp" "XiaozhiActivationClient.cpp" "provider.c" "Xiaodou.cpp" INCLUDE_DIRS "."
    REQUIRES bsp_extra lvglplus_a2ui esp_http_client app_update efuse esp_hw_support spi_flash esp_partition cjson app_support brookesia_core claw_core esp_driver_usb_serial_jtag nvs_flash network_service esp_wifi mbedtls WHOLE_ARCHIVE)
