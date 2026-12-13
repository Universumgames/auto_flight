
if (NOT NATIVE_BUILD)
    FILE(GLOB camera_srcs "*.cpp")

    idf_component_register(
            SRCS ${camera_srcs}
            INCLUDE_DIRS "."
            REQUIRES freertos esp_timer flight_com esp32-camera cam_com glm
    )
else ()
    # Camera.cpp drives the OV camera and is ESP-only; the ground footprint math is plain C++
    # and covered by the native tests (vision_controller/test).
    idf_component_register(
            SRCS "GroundIntersectionBoundingBox.cpp"
            INCLUDE_DIRS "."
            REQUIRES flight_com cam_com gyroscope glm
    )
endif ()