idf_component_register(
    SRCS "ButtonTest.cpp" "assets/img_app_button_test.c"
    INCLUDE_DIRS "."
    REQUIRES app_support bsp_extra
    PRIV_REQUIRES esp_timer
    WHOLE_ARCHIVE
)
