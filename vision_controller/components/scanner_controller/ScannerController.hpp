#pragma once

#include <optional>

#include "Camera.hpp"
#include "driver/i2c_slave.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"

#include "CameraCommunication.hpp"
#include "CNN.hpp"

class ScannerControllerClass {
private:
    ScannerControllerClass() = default;

public:
    ~ScannerControllerClass() = delete;

public:
    static ScannerControllerClass* getInstancePtr();
    static ScannerControllerClass& getInstance();

public:
    /**
     * Initialize the I2C slave bus answering to CAMERA_CONTROLLER_I2C_ADDR and start the task answering the master.
     * Must be called before any other method is used.
     */
    void init();

    /**
     * Wait for the master to send a scan request. Only the latest unhandled request is kept.
     * Must not be called from ISR context.
     * @param timeoutMs time to wait for a request, -1 waits forever
     * @return the request, std::nullopt on timeout
     */
    [[nodiscard]] std::optional<CameraCommunication::ScanRequest> waitForScanRequest(int timeoutMs = -1) const;

    /**
     * Publish a scan result. The master sees it as ready until it read it via SCAN_RESULT_DATA.
     * @param result the result to hand to the master
     */
    void setScanResult(const std::optional<CameraCommunication::ScanResult>& result);

    /**
     * Set the basic classifier metadata the master reads via METADATA_BASIC
     * @param metadata the metadata to hand to the master
     */
    void setClassifierMetadata(const BasicCNNClassifierMetadata& metadata);

    /**
     * Set the full classifier metadata the master reads via METADATA_FULL
     * @param metadata the metadata to hand to the master
     */
    void setFullClassifierMetadata(const CNNClassifierMetadata& metadata);

    /**
     * Set the camera info the master reads via CAMERA_INFO
     * @param info the camera info to hand to the master
     */
    void setCameraInfo(const CameraInfo& info);

    using ManualScanCallback = std::function<void(const Camera::FrameData& frame,
                                                  const std::optional<CameraCommunication::ScanResult>& result,
                                                  const std::vector<float>& scores)>;

    /**
     * Capture a frame outside of a scan request (e.g. from the CLI) and optionally classify it.
     * Serialized with the scan loop, which waits while the callback runs. The result is not published to the master.
     * @param classify run the classifier on the frame before calling the callback
     * @param callback gets the frame (only valid during the call), the classification and the scores of all labels,
     *                 result is std::nullopt and scores empty if not requested or the classification failed
     * @return ESP_OK if a frame was captured, ESP_ERR_INVALID_STATE if init did not create the camera or capture failed
     */
    esp_err_t manualScan(bool classify, const ManualScanCallback& callback);

    /**
     * Classify a frame that did not come from the camera (e.g. pasted into the CLI). Serialized with the scan loop.
     * The result is not published to the master.
     * @param frame JPEG or raw frame, see CNN::classify
     * @param scores if not null, set to the score of every label on success
     * @return the classification, std::nullopt if init did not create the classifier or the classification failed
     */
    std::optional<CameraCommunication::ScanResult> classifyFrame(const Camera::FrameData& frame,
                                                                 std::vector<float>* scores = nullptr);

private:
    i2c_slave_dev_handle_t slaveHandle = nullptr;

    QueueHandle_t scanRequestQueue = nullptr;
    SemaphoreHandle_t stateMutex = nullptr;
    // Guards camera and classifier, both are used by the scan loop and manualScan
    SemaphoreHandle_t captureMutex = nullptr;

    // Guarded by stateMutex
    CameraCommunication::ScanResultStatus status = CameraCommunication::ScanResultStatus::WAITING;
    std::optional<CameraCommunication::ScanResult> scanResult;
    // CBOR encoded once (CameraCommunication::encodeCbor), the master reads them in chunks
    std::vector<uint8_t> basicMetadataCbor;
    std::vector<uint8_t> fullMetadataCbor;
    std::vector<uint8_t> cameraInfoCbor;
    std::vector<uint8_t> scanResultCbor;
    // Chunk offset of the last METADATA_BASIC / METADATA_FULL / CAMERA_INFO / SCAN_RESULT_DATA write, used by the
    // following read
    uint32_t chunkOffset = 0;

    Camera* camera = nullptr;
    CNN* classifier = nullptr;

    void handleReceive(const uint8_t* data, size_t length);
    void handleRequest(uint8_t command);

    static void scanLoopEntry(void* arg);
    void scanLoop();

    void processImage(Camera::FrameData* frameData, const CameraCommunication::ScanRequest& request);
};

extern ScannerControllerClass& ScannerController;
