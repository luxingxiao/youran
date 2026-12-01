idf_component_register(
    SRCS "DisplayTest.cpp" "assets/img_app_display_test.c"
    INCLUDE_DIRS "."
    REQUIRES app_support bsp_extra
    WHOLE_ARCHIVE
)
