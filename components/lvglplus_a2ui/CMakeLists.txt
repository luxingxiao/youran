set(sdk "${CMAKE_CURRENT_LIST_DIR}/sdk")
set(expat "${CMAKE_CURRENT_LIST_DIR}/expat")
idf_component_register(
  SRCS "${expat}/lib/xmlparse.c" "${expat}/lib/xmlrole.c" "${expat}/lib/xmltok.c"
       "${expat}/lib/xcs.c" "${expat}/lib/random_getentropy.c" "${sdk}/a2ui/session.c" "${sdk}/a2ui/layout.c" "${sdk}/a2ui/data.c"
       "${sdk}/source/native.c" "${sdk}/source/native_model.c" "${sdk}/source/native_view.c"
       "${sdk}/source/native_xml.c" "${sdk}/src/model.c" "${sdk}/src/vm.c"
       "${sdk}/src/graphics.c" "${sdk}/src/ui.c"
  INCLUDE_DIRS "${sdk}/include"
  PRIV_INCLUDE_DIRS "${expat}/lib" "${sdk}/src"
  REQUIRES lvgl espressif__cjson)
if(NOT CMAKE_SCRIPT_MODE_FILE)
  set(BYTEORDER 1234)
  set(HAVE_GETENTROPY 1)
  set(XML_CONTEXT_BYTES 1024)
  set(XML_GE 1)
  set(PACKAGE_NAME "expat")
  configure_file("${expat}/expat_config.h.cmake" "${CMAKE_CURRENT_BINARY_DIR}/expat_config.h")
  target_include_directories(${COMPONENT_LIB} PRIVATE "${CMAKE_CURRENT_BINARY_DIR}")
  target_compile_definitions(${COMPONENT_LIB} PRIVATE XML_STATIC)
endif()
