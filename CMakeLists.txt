# For more information about build system see
# https://docs.espressif.com/projects/esp-idf/en/latest/api-guides/build-system.html
# The following five lines of boilerplate have to be in your project's
# CMakeLists in this exact order for cmake to work correctly
cmake_minimum_required(VERSION 3.5)
set(EXTRA_COMPONENT_DIRS
    "${CMAKE_CURRENT_SOURCE_DIR}/third_party/esp-claw/components/claw_modules"
    "${CMAKE_CURRENT_SOURCE_DIR}/third_party/esp-claw/components/common/http_reuse")
file(GLOB app_components RELATIVE "${CMAKE_CURRENT_SOURCE_DIR}/components" "${CMAKE_CURRENT_SOURCE_DIR}/components/*")
set(COMPONENTS main ${app_components})
include($ENV{IDF_PATH}/tools/cmake/project.cmake)
project(youran)

# The pinned chat-completions backend omits the public reasoning_effort setting.
# Apply the compatibility patch to a build copy, leaving the submodule pristine.
idf_component_get_property(claw_target claw_core COMPONENT_LIB)
idf_component_get_property(claw_dir claw_core COMPONENT_DIR)
set(backend_file claw_llm_backend_openai_compatible.c)
set(backend_patch "${CMAKE_CURRENT_SOURCE_DIR}/components/xiaodou_model/esp-claw-reasoning.patch")
set(patched_dir "${CMAKE_CURRENT_BINARY_DIR}/xiaodou-claw")
file(MAKE_DIRECTORY "${patched_dir}")
configure_file("${claw_dir}/src/llm/backends/${backend_file}" "${patched_dir}/${backend_file}" COPYONLY)
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${backend_patch}")
execute_process(COMMAND ${CMAKE_COMMAND} -E env "GIT_CEILING_DIRECTORIES=${CMAKE_CURRENT_BINARY_DIR}"
                git apply --no-index "${backend_patch}"
                WORKING_DIRECTORY "${patched_dir}" RESULT_VARIABLE patch_status)
if(NOT patch_status EQUAL 0)
    message(FATAL_ERROR "Could not apply the ESP-Claw chat-completions compatibility patch")
endif()
get_target_property(claw_sources ${claw_target} SOURCES)
list(FILTER claw_sources EXCLUDE REGEX "/${backend_file}$")
set_property(TARGET ${claw_target} PROPERTY SOURCES "${claw_sources};${patched_dir}/${backend_file}")
