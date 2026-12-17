# For more information about build system see
# https://docs.espressif.com/projects/esp-idf/en/latest/api-guides/build-system.html
cmake_minimum_required(VERSION 3.16)

set(ENV{IDF_COMPONENT_SUPPRESS_UNKNOWN_FILE_WARNINGS} 1)
set(ENV{KCONFIG_REPORT_VERBOSITY} quiet)

add_compile_definitions(FLIGHT_DEVICE_TYPE_CAMERA=1)
set(FLIGHT_DEVICE_TYPE_CAMERA 1)

# Force the native GoogleTest build even when an ESP-IDF env is active (e.g. CLion's test profile)
option(VC_NATIVE_TESTS "Build the native GoogleTest suite instead of the ESP-IDF firmware" OFF)

if(DEFINED ENV{ESP_IDF_VERSION} AND NOT VC_NATIVE_TESTS)
    set(EXTRA_COMPONENT_DIRS components shared_components)

    # Silence configure warnings caused by ESP-IDF and third-party components
    include(${CMAKE_CURRENT_LIST_DIR}/../cmake/idf_configure_warnings.cmake)
    include($ENV{IDF_PATH}/tools/cmake/project.cmake)

    # Partially initialized designated initializers (e.g. ESP-IDF config structs) are intentional,
    # keep them as warnings instead of errors.
    idf_build_set_property(COMPILE_OPTIONS "-Wno-error=missing-field-initializers" APPEND)

    project(vision_controller)

    # Strict warnings for our own code, none for ESP-IDF and third-party code
    include(${CMAKE_CURRENT_LIST_DIR}/../cmake/own_code_warnings.cmake)
    af_apply_warning_policy()
else()
    # Global compile definition for all targets
    add_compile_definitions(NATIVE_BUILD=1)
    set(NATIVE_BUILD 1)
    include(test/CMakeLists.txt)
endif()
