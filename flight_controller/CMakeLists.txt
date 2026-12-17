# For more information about build system see
# https://docs.espressif.com/projects/esp-idf/en/latest/api-guides/build-system.html
# The following five lines of boilerplate have to be in your project's
# CMakeLists in this exact order for cmake to work correctly
cmake_minimum_required(VERSION 3.16)

set(ENV{IDF_COMPONENT_SUPPRESS_UNKNOWN_FILE_WARNINGS} 1)
set(ENV{KCONFIG_REPORT_VERBOSITY} quiet)

add_compile_definitions(FLIGHT_DEVICE_TYPE_PLANE=1)
set(FLIGHT_DEVICE_TYPE_PLANE 1)

# Force the native GoogleTest build even when an ESP-IDF env is active (e.g. CLion's test profile)
option(FC_NATIVE_TESTS "Build the native GoogleTest suite instead of the ESP-IDF firmware" OFF)

if(DEFINED ENV{ESP_IDF_VERSION} AND NOT FC_NATIVE_TESTS)
    set(EXTRA_COMPONENT_DIRS components shared_components)

    # Silence configure warnings caused by ESP-IDF and third-party components
    include(${CMAKE_CURRENT_LIST_DIR}/../cmake/idf_configure_warnings.cmake)
    include($ENV{IDF_PATH}/tools/cmake/project.cmake)
    project(flight_controller)

    # Strict warnings for our own code, none for ESP-IDF and third-party code
    include(${CMAKE_CURRENT_LIST_DIR}/../cmake/own_code_warnings.cmake)
    af_apply_warning_policy()
else()
    # Global compile definition for all targets
    add_compile_definitions(NATIVE_BUILD=1)
    set(NATIVE_BUILD 1)
    include(test/CMakeLists.txt)
endif()