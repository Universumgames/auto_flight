# RadioLib's EspHal refuses to build with CONFIG_FREERTOS_HZ < 1000 unless this is set. The check is about LoRaWAN
# receive windows, which we don't use; EspHal::delay() stays accurate by busy-waiting the sub-tick remainder.
idf_build_set_property(COMPILE_DEFINITIONS "RADIOLIB_RELAX_RTOS_TICK=1" APPEND)
