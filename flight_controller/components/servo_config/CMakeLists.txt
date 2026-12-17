if (NOT NATIVE_BUILD)
    idf_component_register(
            SRCS "ServoConfig.cpp"
            INCLUDE_DIRS "."
            REQUIRES flight_com
            PRIV_REQUIRES nvs_flash
    )
else ()
    idf_component_register(
            SRCS "ServoConfig.cpp"
            INCLUDE_DIRS "."
            REQUIRES flight_com
    )
endif ()
