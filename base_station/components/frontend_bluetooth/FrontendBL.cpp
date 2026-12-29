#include "FrontendBl.hpp"
#include "esp_log.h"
#include "Barometer.hpp"

#include <algorithm>
#include <cinttypes>
#include <cstring>

#include <nlohmann/json.hpp>

#include "Battery.hpp"
#include "Cache.hpp"
#include "GPS_Reader.hpp"
#include "LoRa_Communication.hpp"

#define WITH_RECURSIVE_MUTEX(mutex) \
for (bool _once = (xSemaphoreTakeRecursive((mutex), portMAX_DELAY) == pdTRUE); \
_once; \
_once = false, xSemaphoreGiveRecursive((mutex)))

const char* FrontendHandlerBlClass::TAG_FRONTEND_BL = "FrontendBL";

static FrontendHandlerBlClass* instanceBL = nullptr;

FrontendHandlerBlClass& FrontendHandlerBl = FrontendHandlerBlClass::getInstance();

FrontendHandlerBlClass* FrontendHandlerBlClass::getInstancePtr() {
    if (instanceBL == nullptr) {
        instanceBL = new FrontendHandlerBlClass();
    }
    return instanceBL;
}

FrontendHandlerBlClass& FrontendHandlerBlClass::getInstance() {
    return *getInstancePtr();
}

void FrontendHandlerBlClass::init() {
    bluetoothMutex = xSemaphoreCreateRecursiveMutex();
    if (bluetoothMutex == nullptr) {
        ESP_LOGE(TAG_FRONTEND_BL, "Failed to create bluetooth mutex");
        return;
    }

    // Fixed and independent of the packet types: every packet, including types this
    // firmware was built without, travels over STREAM and is routed by its own type field.
    const std::vector<BluetoothManager::Characteristic> characteristics = {
        {
            .topicID = BLETopics::STREAM,
            .uuid = BLETopics::getUUIDForCharacteristic(BLETopics::STREAM),
            .flags = BLE_GATT_CHR_F_WRITE | BLE_GATT_CHR_F_NOTIFY,
            .fragmentedWrites = true,
            .val_handle = 0
        },
        {
            .topicID = BLETopics::REFRESH,
            .uuid = BLETopics::getUUIDForCharacteristic(BLETopics::REFRESH),
            .flags = BLE_GATT_CHR_F_WRITE | BLE_GATT_CHR_F_WRITE_NO_RSP,
            .fragmentedWrites = false,
            .val_handle = 0
        },
    };
    bluetoothManager.init(characteristics);

    refreshRequestQueue = xQueueCreate(REFRESH_QUEUE_LENGTH, sizeof(uint8_t));

    registerWriteCallbacks();
    Cache.registerPacketCallback([this](uint32_t sourceId, PacketType type, RawSerializedPacket data, size_t len) {
        planeDataUpdateCallback(sourceId, type, data, len);
    });

    xTaskCreate(
        sendUpdateQueueTaskEntry,
        "bl_update_task",
        4096,
        nullptr,
        tskIDLE_PRIORITY + 1,
        nullptr
    );
    xTaskCreate(
        triggerPeriodicUpdateTaskEntry,
        "bl_auto_update_task",
        4096,
        nullptr,
        tskIDLE_PRIORITY + 1,
        nullptr
    );
    ESP_LOGI(TAG_FRONTEND_BL, "Frontend handler initialized");
}

void FrontendHandlerBlClass::registerWriteCallbacks() {
    bluetoothManager.addDataWriteCallback(BLETopics::STREAM, [this](const uint8_t* data, const size_t len) {
        onStreamWrite(data, len);
    });
    bluetoothManager.addDataWriteCallback(BLETopics::REFRESH, [this](const uint8_t* data, const size_t len) {
        if (len != 1) {
            ESP_LOGW(TAG_FRONTEND_BL, "Ignoring refresh request of length %zu, expected 1 byte", len);
            return;
        }
        requestOutOfCycleUpdate(data[0]);
    });
    ESP_LOGI(TAG_FRONTEND_BL, "Registered write callbacks for STREAM and REFRESH");
}

void FrontendHandlerBlClass::onStreamWrite(const uint8_t* data, const size_t len) {
    // Validate the header ourselves: BasePacket's constructor only logs a parse error and
    // keeps its defaults (id = this base station), which would cache garbage under our own id.
    const auto header = nlohmann::json::from_cbor(data, data + len, true, false);
    if (header.is_discarded() || !header.is_object() || !header.contains("type") || !header.contains("id")) {
        ESP_LOGE(TAG_FRONTEND_BL, "Dropping BLE write of length %zu without a valid packet header", len);
        return;
    }
    const auto basePacket = BasePacket(data, len);
    ESP_LOGI(TAG_FRONTEND_BL, "Received BLE packet type=0x%02x for planeId=%" PRIu32 " with length %zu",
             static_cast<uint8_t>(basePacket.type), basePacket.id, len);
    auto packet = std::make_unique<uint8_t[]>(len);
    std::memcpy(packet.get(), data, len);
    Cache.savePacket(basePacket.id, basePacket.type, {std::move(packet), len});
    LoRa_Communication.sendData(data, len);
}

void FrontendHandlerBlClass::sendCachedData(const uint8_t requestedType) {
    ESP_LOGI(TAG_FRONTEND_BL, "Re-sending cached packets of type 0x%02x from all sources", requestedType);
    for (const auto& sourceId : Cache.getSources()) {
        std::vector<PacketType> types;
        if (requestedType == BLETopics::REFRESH_ALL_TYPES) {
            types = Cache.getTypes(sourceId);
        }
        else {
            types = {static_cast<PacketType>(requestedType)};
        }
        for (const auto type : types) {
            // copy, as the cached buffer may be freed by a concurrent savePacket while it is being sent
            auto [packet, len] = Cache.copyLatestPacket(sourceId, type);
            if (packet == nullptr) {
                // Answer with a header-only packet, so a client waiting for this source and
                // type learns there is nothing cached instead of waiting forever. Needs only
                // the type byte, so it works for types this firmware doesn't know too.
                ESP_LOGD(TAG_FRONTEND_BL, "No cached packet for sourceId=%" PRIu32 " and type=0x%02x, sending empty",
                         sourceId, static_cast<uint8_t>(type));
                const auto empty = BasePacket::nullPacket(sourceId, type, GPS_Reader.getGPSLatestTime()).serialize();
                sendRawData(empty.first.get(), empty.second);
                continue;
            }
            sendRawData(packet.get(), len);
        }
    }
}

void FrontendHandlerBlClass::requestOutOfCycleUpdate(const uint8_t requestedType) {
    if (refreshRequestQueue == nullptr) return; // Not initialized yet.
    // Non-blocking: this runs on the NimBLE host task (see BluetoothManager::onSVCGattHandler),
    // which must return promptly. If the queue is ever full, the request is simply dropped.
    if (xQueueSend(refreshRequestQueue, &requestedType, 0) != pdTRUE) {
        ESP_LOGW(TAG_FRONTEND_BL, "Refresh queue full, dropping request for type 0x%02x", requestedType);
        return;
    }
    ESP_LOGI(TAG_FRONTEND_BL, "Enqueued refresh request for type 0x%02x", requestedType);
}

void FrontendHandlerBlClass::sendUpdateQueueTaskEntry(void* param) {
    instanceBL->sendUpdateQueueTask();
}

void FrontendHandlerBlClass::sendUpdateQueueTask() {
    while (true) {
        uint8_t requestedType;
        if (xQueueReceive(refreshRequestQueue, &requestedType, portMAX_DELAY) == pdTRUE) {
            sendCachedData(requestedType);
        }
    }
}

void FrontendHandlerBlClass::triggerPeriodicUpdateTaskEntry(void* param) {
    instanceBL->triggerPeriodicUpdateTask();
}

void FrontendHandlerBlClass::triggerPeriodicUpdateTask() {
    while (true) {
        // Packets reach the app as soon as they arrive (planeDataUpdateCallback) or on
        // request (REFRESH), so the only periodic work left is the base station's own
        // battery via the standard BLE Battery Service, for generic BLE clients.
        const uint8_t baseBatteryPercentage = std::max(
            (uint8_t)0, std::min((uint8_t)100, Battery.getLastMeasuredVoltagePercentage()));
        bluetoothManager.notifyBatteryLevel(baseBatteryPercentage);
        vTaskDelay(pdMS_TO_TICKS(20000));
    }
}

void FrontendHandlerBlClass::planeDataUpdateCallback(uint32_t sourceId, const PacketType type,
                                                     const RawSerializedPacket data, const size_t len) {
    sendRawData(data, len);
}

void FrontendHandlerBlClass::sendRawData(const RawSerializedPacket data, const size_t len) {
    // Held for the whole fragmented notify: all packet types share the STREAM characteristic,
    // so fragments of two packets must never interleave.
    WITH_RECURSIVE_MUTEX(bluetoothMutex) {
        bluetoothManager.notify(BLETopics::STREAM, const_cast<uint8_t*>(data), len);
    }
}
