#pragma once
#include <cstdint>
#include <cstddef>

#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"

#include "BluetoothManager.hpp"
#include "Packets.hpp"

class FrontendHandlerBlClass {
private:
    FrontendHandlerBlClass() = default;
    static const char* TAG_FRONTEND_BL;

    const char* local_device_name = CONFIG_BLUETOOTH_DEVICE_NAME;

public:
    ~FrontendHandlerBlClass() = delete;

    static FrontendHandlerBlClass* getInstancePtr();
    static FrontendHandlerBlClass& getInstance();

private:
    BluetoothManager bluetoothManager;
    /* Refresh requests written to the REFRESH characteristic (requestOutOfCycleUpdate),
     * one raw packet type (or BLETopics::REFRESH_ALL_TYPES) per entry, drained by
     * sendUpdateQueueTask. */
    QueueHandle_t refreshRequestQueue = nullptr;
    static constexpr size_t REFRESH_QUEUE_LENGTH = 32;

    SemaphoreHandle_t bluetoothMutex = nullptr;
public:
    void init();

private:

    void registerWriteCallbacks();

    /// Relays a packet written by the app to the STREAM characteristic: caches it and
    /// forwards it over LoRa. Type-agnostic - only the BasePacket header is read.
    void onStreamWrite(const uint8_t* data, size_t len);

    void planeDataUpdateCallback(uint32_t sourceId, PacketType type, RawSerializedPacket data, size_t len);

    /// Re-sends the cached packet of the given type for every source (a header-only
    /// BasePacket for sources without one), or every cached packet for
    /// BLETopics::REFRESH_ALL_TYPES. Types are opaque here, so packet types this firmware
    /// doesn't know are refreshed just the same.
    void sendCachedData(uint8_t requestedType);

    /// Notifies one serialized packet (of any type) over the STREAM characteristic.
    void sendRawData(RawSerializedPacket data, size_t len);

    /**
     * Enqueues a request to re-send cached packets, see sendCachedData. Called from the
     * NimBLE host task when the app writes to the REFRESH characteristic.
     */
    void requestOutOfCycleUpdate(uint8_t requestedType);

    /**
     * Task entry point for sending data to the frontend over Bluetooth. This task runs indefinitely and handles sending updates to the frontend.
     * @param param
     */
    [[noreturn]] static void sendUpdateQueueTaskEntry(void* param);

    [[noreturn]] void sendUpdateQueueTask();

    /**
     * Task entry point for sending automatic updates. It dispatches updates for all topics in a loop to update data even if it was not manually requested.
     * @param param
     */
    [[noreturn]] static void triggerPeriodicUpdateTaskEntry(void* param);

    [[noreturn]] void triggerPeriodicUpdateTask();
};

extern FrontendHandlerBlClass& FrontendHandlerBl;
