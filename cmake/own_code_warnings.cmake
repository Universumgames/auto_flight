# -----------------------------------------------------------------------------
# Strict compiler warnings for our own code, none for ESP-IDF / third-party code.
# Warnings are never treated as errors.
#
# Usage, directly after project() of an ESP-IDF project:
#   include(${CMAKE_CURRENT_LIST_DIR}/../cmake/own_code_warnings.cmake)
#   af_apply_warning_policy()
# -----------------------------------------------------------------------------

option(AF_STRICT_WARNINGS "Enable strict compiler warnings for our own code" ON)

set(AF_PRELUDE_HEADER "${CMAKE_CURRENT_LIST_DIR}/own_code_prelude.h")
get_filename_component(AF_REPO_ROOT "${CMAKE_CURRENT_LIST_DIR}/.." REALPATH)

# Vendored libraries living next to our own components. Directories containing "__"
# (component registry naming, e.g. jgromes__radiolib) are always treated as third-party.
set(AF_THIRD_PARTY_COMPONENTS glm minmea homog2d clipper2)

# Components whose headers override toolchain headers (esp_libc wraps picolibc's sys/lock.h etc.).
# They must stay -I: the toolchain adds picolibc with -isystem, which would otherwise win.
set(AF_KEEP_PLAIN_INCLUDE_REGEX "/esp_libc/")

# GCC has no -Weverything, so the useful warnings beyond -Wall -Wextra are listed explicitly.
set(AF_STRICT_FLAGS
    -Wall -Wextra -Wpedantic
    # switched off globally by ESP-IDF
    -Wunused-parameter -Wsign-compare -Wenum-conversion
    -Wunused-macros -Wshadow
    -Wconversion -Wsign-conversion -Warith-conversion -Wdouble-promotion -Wfloat-equal
    -Wformat=2 -Wformat-signedness
    -Wcast-qual -Wcast-align=strict
    -Wundef -Wlogical-op -Wduplicated-cond -Wduplicated-branches -Wnull-dereference
    -Wswitch-enum -Wswitch-default -Wredundant-decls -Wmissing-declarations
)
set(AF_STRICT_CXX_FLAGS
    -Wold-style-cast -Wuseless-cast -Wnon-virtual-dtor -Woverloaded-virtual
    -Wextra-semi -Wsuggest-override -Wzero-as-null-pointer-constant
)

# Sets out_var to TRUE if source_dir belongs to our own code
function(_af_is_own_code source_dir out_var)
    set(${out_var} FALSE PARENT_SCOPE)

    # shared_components is a symlink, so compare real paths
    get_filename_component(dir "${source_dir}" REALPATH)
    get_filename_component(project_dir "${CMAKE_SOURCE_DIR}" REALPATH)

    foreach(root "${project_dir}/main" "${project_dir}/components" "${AF_REPO_ROOT}/shared_components")
        string(FIND "${dir}/" "${root}/" pos)
        if(NOT pos EQUAL 0)
            continue()
        endif()

        file(RELATIVE_PATH rel "${root}" "${dir}")
        string(REGEX REPLACE "/.*" "" component "${rel}")
        if(NOT component MATCHES "__" AND NOT component IN_LIST AF_THIRD_PARTY_COMPONENTS)
            set(${out_var} TRUE PARENT_SCOPE)
        endif()
        return()
    endforeach()
endfunction()

function(_af_apply_warning_policy_to_dir dir)
    get_property(targets DIRECTORY "${dir}" PROPERTY BUILDSYSTEM_TARGETS)
    foreach(target ${targets})
        get_target_property(type ${target} TYPE)
        if(type STREQUAL "UTILITY")
            continue()
        endif()

        get_target_property(source_dir ${target} SOURCE_DIR)
        _af_is_own_code("${source_dir}" is_own)

        if(NOT is_own)
            # Our own targets include the headers with -isystem, which silences them there too.
            # Foreign targets keep their plain -I, so the include order inside ESP-IDF is unchanged
            # (that is why the simpler SYSTEM target property is not used). TARGET_PROPERTY without
            # a target name refers to the consuming target.
            # The directories are resolved transitively, hence the filter instead of skipping a target.
            set(dirs "$<TARGET_PROPERTY:${target},INTERFACE_INCLUDE_DIRECTORIES>")
            set(dirs "$<FILTER:${dirs},EXCLUDE,${AF_KEEP_PLAIN_INCLUDE_REGEX}>")
            set_property(TARGET ${target} APPEND PROPERTY INTERFACE_SYSTEM_INCLUDE_DIRECTORIES
                "$<$<BOOL:$<TARGET_PROPERTY:AF_OWN_CODE>>:${dirs}>")
            if(NOT type STREQUAL "INTERFACE_LIBRARY")
                target_compile_options(${target} PRIVATE -w)
            endif()
        elseif(NOT type STREQUAL "INTERFACE_LIBRARY")
            set_target_properties(${target} PROPERTIES AF_OWN_CODE ON)
            # GCC prints #warning directives even from -isystem headers (e.g. LVGL deprecations)
            target_compile_options(${target} PRIVATE -Wno-cpp)
            if(AF_STRICT_WARNINGS)
                target_compile_options(${target} PRIVATE
                    "$<$<COMPILE_LANGUAGE:C,CXX>:${AF_STRICT_FLAGS}>"
                    "$<$<COMPILE_LANGUAGE:CXX>:${AF_STRICT_CXX_FLAGS}>"
                    "$<$<COMPILE_LANGUAGE:C,CXX>:SHELL:-include \"${AF_PRELUDE_HEADER}\">"
                )
            endif()
        endif()
    endforeach()

    get_property(subdirs DIRECTORY "${dir}" PROPERTY SUBDIRECTORIES)
    foreach(subdir ${subdirs})
        _af_apply_warning_policy_to_dir("${subdir}")
    endforeach()
endfunction()

function(af_apply_warning_policy)
    # Print warnings, but never fail the build because of them. ESP-IDF reads this property
    # lazily (generator expression), so changing it after project() still takes effect.
    foreach(werror -Werror -Werror=all)
        idf_build_replace_option_from_property(COMPILE_OPTIONS "${werror}" "")
    endforeach()

    _af_apply_warning_policy_to_dir("${CMAKE_SOURCE_DIR}")
endfunction()
