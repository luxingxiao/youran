idf_component_register(SRCS "provider.c" "Xiaodou.cpp" INCLUDE_DIRS "."
    REQUIRES app_support brookesia_core claw_core esp_driver_usb_serial_jtag WHOLE_ARCHIVE)
