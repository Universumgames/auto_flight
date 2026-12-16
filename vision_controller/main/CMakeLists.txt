FILE(GLOB main_srcs "*.c" "*.cpp")

idf_component_register(
    SRCS ${main_srcs}
    INCLUDE_DIRS "."
    PRIV_REQUIRES camera cnn scanner_controller freertos console esp_driver_gpio esp_driver_usb_serial_jtag esp_timer mbedtls
)
