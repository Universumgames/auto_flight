//
// Created by Tom Arlt on 22.10.26.
//

#include "ScannerController.hpp"

#include <cstring>

#include "esp_log.h"
#include "freertos/task.h"

#include "scanner_i2c_manager.hpp"
#include "CNN.hpp"

using namespace CameraCommunication;

static const char* TAG_SCANNER_CONTROLLER = "ScannerController";

static ScannerControllerClass* scannerControllerClass = nullptr;

ScannerControllerClass& ScannerController = ScannerControllerClass::getInstance();

ScannerControllerClass* ScannerControllerClass::getInstancePtr() {
    if (!scannerControllerClass) {
        scannerControllerClass = new ScannerControllerClass();
    }
    return scannerControllerClass;
}

ScannerControllerClass& ScannerControllerClass::getInstance() {
    return *getInstancePtr();
}

void ScannerControllerClass::init() {
    slaveHandle = ScannerI2CManager::getSlaveBus(CAMERA_CONTROLLER_I2C_ADDR);
    if (!slaveHandle) {
        ESP_LOGE(TAG_SCANNER_CONTROLLER, "No I2C slave bus available");
        return;
    }

    scanRequestQueue = xQueueCreate(1, sizeof(ScanRequest));
    stateMutex = xSemaphoreCreateMutex();
    captureMutex = xSemaphoreCreateMutex();
    if (!scanRequestQueue || !stateMutex || !captureMutex) {
        ESP_LOGE(TAG_SCANNER_CONTROLLER, "Failed to create queues");
        return;
    }

    const bool registered = ScannerI2CManager::registerSlaveCallbacks(
        [this](const uint8_t* data, size_t length) { handleReceive(data, length); },
        [this](uint8_t command) { handleRequest(command); });
    if (!registered) {
        ESP_LOGE(TAG_SCANNER_CONTROLLER, "Failed to register slave callbacks");
        return;
    }

    // Camera and classifier must exist before the scan loop can receive a request
    camera = new Camera();
    if (camera->init() != ESP_OK) {
        ESP_LOGE(TAG_SCANNER_CONTROLLER, "Failed to initialize camera");
    }
    // Also on failure, initialized = false tells the master why scans do not work
    setCameraInfo(camera->getInfo());
    classifier = new CNN();
    if (classifier->init() != ESP_OK) {
        ESP_LOGE(TAG_SCANNER_CONTROLLER, "Failed to initialize CNN classifier");
    }
    else {
        const CNNClassifierMetadata fullMetadata = classifier->getFullMetadata();
        setClassifierMetadata(BasicCNNClassifierMetadata(fullMetadata.timestamp, fullMetadata.name,
                                                         fullMetadata.image_size, fullMetadata.image_size,
                                                         static_cast<int32_t>(fullMetadata.labels.size()),
                                                         fullMetadata.labels));
        setFullClassifierMetadata(fullMetadata);
    }

    // Larger stack for JPEG decoding and the model invocation
    xTaskCreate(scanLoopEntry, "scanner_scan", 8192, this, configMAX_PRIORITIES - 3, nullptr);
}

std::optional<ScanRequest> ScannerControllerClass::waitForScanRequest(int timeoutMs) const {
    ScanRequest request;
    const TickType_t timeout = timeoutMs < 0 ? portMAX_DELAY : pdMS_TO_TICKS(timeoutMs);
    if (xQueueReceive(scanRequestQueue, &request, timeout) != pdTRUE) {
        return std::nullopt;
    }
    return request;
}

void ScannerControllerClass::setScanResult(const std::optional<ScanResult>& result) {
    // Encoded once, every chunk the master requests is cut from it
    auto cbor = result ? encodeCbor(*result) : std::vector<uint8_t>{};
    xSemaphoreTake(stateMutex, portMAX_DELAY);
    scanResult = result;
    scanResultCbor = std::move(cbor);
    // No result (classification failed): back to WAITING so the master requests a new scan
    status = result ? ScanResultStatus::READY : ScanResultStatus::WAITING;
    xSemaphoreGive(stateMutex);
}

void ScannerControllerClass::setClassifierMetadata(const BasicCNNClassifierMetadata& metadata) {
    auto cbor = encodeCbor(metadata);
    xSemaphoreTake(stateMutex, portMAX_DELAY);
    basicMetadataCbor = std::move(cbor);
    xSemaphoreGive(stateMutex);
}

void ScannerControllerClass::setFullClassifierMetadata(const CNNClassifierMetadata& metadata) {
    auto cbor = encodeCbor(metadata);
    ESP_LOGI(TAG_SCANNER_CONTROLLER, "Full classifier metadata: %u bytes CBOR", static_cast<unsigned>(cbor.size()));
    xSemaphoreTake(stateMutex, portMAX_DELAY);
    fullMetadataCbor = std::move(cbor);
    xSemaphoreGive(stateMutex);
}

void ScannerControllerClass::setCameraInfo(const CameraInfo& info) {
    auto cbor = encodeCbor(info);
    xSemaphoreTake(stateMutex, portMAX_DELAY);
    cameraInfoCbor = std::move(cbor);
    xSemaphoreGive(stateMutex);
}

void ScannerControllerClass::handleReceive(const uint8_t* data, size_t length) {
    // A bare command byte only selects what the next read returns, that is already tracked by the I2C manager
    if (data[0] == SCAN_REQUEST) {
        if (length < 1 + sizeof(ScanRequest)) {
            ESP_LOGW(TAG_SCANNER_CONTROLLER, "Scan request too short: %u bytes", static_cast<unsigned>(length));
            return;
        }
        auto request = decodeScanRequest(data + 1, length - 1);
        if (request) {
            xQueueOverwrite(scanRequestQueue, &*request);
        }
    }
    else if (data[0] == METADATA_BASIC || data[0] == METADATA_FULL || data[0] == CAMERA_INFO ||
             data[0] == SCAN_RESULT_DATA) {
        // Selects the chunk the following read returns, see CameraCommunication::CHUNK_SIZE
        const uint32_t offset = decodeChunkOffset(data + 1, length - 1);
        xSemaphoreTake(stateMutex, portMAX_DELAY);
        chunkOffset = offset;
        xSemaphoreGive(stateMutex);
        if (offset == 0) {
            // A new transfer, drop what an aborted one left in the tx buffer before the master reads
            resetTransmitBuffer(slaveHandle);
        }
    }
}

void ScannerControllerClass::handleRequest(uint8_t command) {
    xSemaphoreTake(stateMutex, portMAX_DELAY);
    switch (command) {
    case PROBE: {
        const bool res = sendProbeResponse(slaveHandle);
        if (!res) {
            ESP_LOGW(TAG_SCANNER_CONTROLLER, "Failed to send probe response");
        }
        break;
    }
    case METADATA_BASIC: {
        auto res = sendCNNClassifierMetadata(basicMetadataCbor, chunkOffset, slaveHandle);
        if (!res) {
            ESP_LOGW(TAG_SCANNER_CONTROLLER, "Failed to send classifier metadata");
        }
        break;
    }
    case SCAN_RESULT_READY: {
        auto res = sendScanResultStatus(status, slaveHandle);
        if (!res) {
            ESP_LOGW(TAG_SCANNER_CONTROLLER, "Failed to send scan result status");
        }
        break;
    }
    case SCAN_RESULT_DATA: {
        auto res = sendScanResult(scanResultCbor, chunkOffset, slaveHandle);
        // Only after the last chunk was handed out, so the master can restart a failed transfer at offset 0
        if (res && isLastChunk(scanResultCbor.size(), chunkOffset)) {
            status = ScanResultStatus::WAITING;
        }
        if (!res) {
            ESP_LOGW(TAG_SCANNER_CONTROLLER, "Failed to send scan result");
        }
        break;
    }
    case METADATA_FULL: {
        auto res = sendFullMetadata(fullMetadataCbor, chunkOffset, slaveHandle);
        if (!res) {
            ESP_LOGW(TAG_SCANNER_CONTROLLER, "Failed to send full metadata");
        }
        break;
    }
    case CAMERA_INFO: {
        auto res = sendCameraInfo(cameraInfoCbor, chunkOffset, slaveHandle);
        if (!res) {
            ESP_LOGW(TAG_SCANNER_CONTROLLER, "Failed to send camera info");
        }
        break;
    }
    default:
        ESP_LOGW(TAG_SCANNER_CONTROLLER, "Read for unknown command 0x%02X", command);
        break;
    }
    xSemaphoreGive(stateMutex);
}

void ScannerControllerClass::scanLoopEntry(void* arg) {
    auto self = static_cast<ScannerControllerClass*>(arg);
    self->scanLoop();
}

void ScannerControllerClass::scanLoop() {
    while (true) {
        auto request = waitForScanRequest();
        if (!request) {
            vTaskDelay(pdMS_TO_TICKS(10));
            continue;
        }
        // record picture and run scan on it
        xSemaphoreTake(captureMutex, portMAX_DELAY);
        status = ScanResultStatus::WORKING;
        camera->captureFrame([this, &request](Camera::FrameData frameData) {
            processImage(&frameData, *request);
        });
        xSemaphoreGive(captureMutex);
    }
}

esp_err_t ScannerControllerClass::manualScan(bool classify, const ManualScanCallback& callback) {
    if (!camera) {
        ESP_LOGE(TAG_SCANNER_CONTROLLER, "Camera not created, init failed or was not called");
        return ESP_ERR_INVALID_STATE;
    }

    xSemaphoreTake(captureMutex, portMAX_DELAY);
    const esp_err_t err = camera->captureFrame([this, classify, &callback](Camera::FrameData frameData) {
        std::optional<ScanResult> result;
        std::vector<float> scores;
        if (classify) {
            result = classifier->classify(frameData, &scores);
            if (!result) {
                scores.clear();
            }
        }
        callback(frameData, result, scores);
    });
    xSemaphoreGive(captureMutex);
    return err;
}

std::optional<ScanResult> ScannerControllerClass::classifyFrame(const Camera::FrameData& frame,
                                                                std::vector<float>* scores) {
    if (!classifier) {
        ESP_LOGE(TAG_SCANNER_CONTROLLER, "Classifier not created, init failed or was not called");
        return std::nullopt;
    }

    xSemaphoreTake(captureMutex, portMAX_DELAY);
    auto result = classifier->classify(frame, scores);
    xSemaphoreGive(captureMutex);
    return result;
}

void ScannerControllerClass::processImage(Camera::FrameData* frameData, const ScanRequest& request) {
    auto result = classifier->classify(*frameData);
    if (result) {
        // the ground quad the camera saw when the picture was taken
        const auto corners = camera->getFrustumCorners(request);
        result->area.areaPoints.assign(corners.begin(), corners.end());
    }
    setScanResult(result);
}
