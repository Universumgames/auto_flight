# -----------------------------------------------------------------------------
# Silences CMake configure warnings caused by ESP-IDF and third-party components.
# Compiler warnings are handled in own_code_warnings.cmake.
#
# Usage, directly before including ESP-IDF's project.cmake:
#   include(${CMAKE_CURRENT_LIST_DIR}/../cmake/idf_configure_warnings.cmake)
# -----------------------------------------------------------------------------

# Overriding message() twice would make it call itself endlessly
include_guard(GLOBAL)

# ESP-IDF adds the bootloader with ExternalProject_Add() without setting this policy (CMake >= 4.5).
# OLD is what CMake uses anyway when the policy is not set.
set(CMAKE_POLICY_DEFAULT_CMP0225 OLD)

# Some managed components (e.g. esp-nn, esp-tflite-micro) still ask for CMake 3.5, which is deprecated
set(CMAKE_POLICY_VERSION_MINIMUM 3.10)

# ESP-IDF's component validation complains about ESP-IDF's own components (esp_wifi <-> wpa_supplicant) and cannot be
# switched off. Drop these warnings, but keep them if one of our components is the cause.
# component_dir is a local variable of the calling check function: the component that is being checked.
function(message)
    if("${ARGV0}" STREQUAL "WARNING"
        AND "${ARGV}" MATCHES "(nclude directory|Source file) '[^']*' belongs to component")
        string(FIND "${component_dir}/" "$ENV{IDF_PATH}/components/" pos)
        if(pos EQUAL 0)
            return()
        endif()
    endif()

    # Forward every argument unchanged, ${ARGV} would split arguments containing semicolons
    set(args "")
    if(ARGC GREATER 0)
        math(EXPR last "${ARGC} - 1")
        foreach(i RANGE ${last})
            string(APPEND args " [==[${ARGV${i}}]==]")
        endforeach()
    endif()
    cmake_language(EVAL CODE "_message(${args})")
endfunction()
