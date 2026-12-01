idf_component_register(
    SRCS "DrawingBoard.cpp" "assets/image_draw.c"
    INCLUDE_DIRS "."
    REQUIRES app_support bsp_extra lvgl
    WHOLE_ARCHIVE
)
