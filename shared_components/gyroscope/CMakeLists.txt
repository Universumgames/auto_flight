if(NOT NATIVE_BUILD)
FILE(GLOB accelerometer_srcs "*.cpp")

idf_component_register(
        SRCS ${accelerometer_srcs}
        INCLUDE_DIRS "."
        REQUIRES mpu6050 esp_timer freertos i2c_manager
)
else()
# Native builds only expose the driver-independent headers (GyroscopeAngles.hpp)
idf_component_register(
        INCLUDE_DIRS "."
)
endif()
