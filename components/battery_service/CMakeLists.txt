idf_component_register(
    SRCS "battery_service.c"
    INCLUDE_DIRS "."
    REQUIRES esp32_s3_touch_amoled_1_75c
    PRIV_REQUIRES driver freertos
)
