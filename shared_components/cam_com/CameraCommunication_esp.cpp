#include "CameraCommunication.hpp"

#include <algorithm>
#include <cstring>

#ifndef NATIVE_BUILD
#include "esp_attr.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"

namespace CameraCommunication{

    bool sendScanRequest(const ScanRequest& request, i2c_bus_device_handle_t devHandle) {
        esp_err_t err = i2c_bus_write_bytes(devHandle, SCAN_REQUEST, sizeof(ScanRequest), reinterpret_cast<const uint8_t*>(&request));
        return err == ESP_OK;
    }

    std::optional<ScanResult> receiveScanResult(i2c_bus_device_handle_t devHandle) {
        uint8_t ready;
        esp_err_t err = i2c_bus_read_byte(devHandle, SCAN_RESULT_READY, &ready);
        if (err != ESP_OK || !ready) {
            return std::nullopt;
        }
        ScanResult result;
        err = i2c_bus_read_bytes(devHandle, SCAN_RESULT_DATA, sizeof(ScanResult), reinterpret_cast<uint8_t*>(&result));
        if (err != ESP_OK) {
            return std::nullopt;
        }
        return result;
    }

    std::optional<ScanRequest> decodeScanRequest(const uint8_t* buffer, const size_t length) {
        if (length < sizeof(ScanRequest)) {
            return std::nullopt;
        }
        ScanRequest request;
        memcpy(&request, buffer, sizeof(ScanRequest));
        return request;
    }

    bool sendScanResult(const ScanResult& result, i2c_slave_dev_handle_t slaveHandle, int timeoutMs) {
        uint32_t written = 0;
        esp_err_t err = i2c_slave_write(slaveHandle, reinterpret_cast<const uint8_t*>(&result), sizeof(ScanResult), &written, timeoutMs);
        return err == ESP_OK && written == sizeof(ScanResult);
    }

    namespace {
        constexpr const char* TAG = "CameraCommunication";

        void putU32(uint8_t* out, uint32_t value) {
            for (int i = 0; i < 4; ++i) {
                out[i] = static_cast<uint8_t>(value >> (8 * i));
            }
        }

        uint32_t getU32(const uint8_t* in) {
            uint32_t value = 0;
            for (int i = 0; i < 4; ++i) {
                value |= static_cast<uint32_t>(in[i]) << (8 * i);
            }
            return value;
        }

        /// Master side of the chunked metadata transfer, returns the complete CBOR
        std::optional<std::vector<uint8_t>> readMetadataCbor(i2c_bus_device_handle_t devHandle, ScanI2CCommand command) {
            std::vector<uint8_t> cbor;
            uint32_t total = 0;
            do {
                uint8_t offset[sizeof(uint32_t)];
                putU32(offset, cbor.size());
                esp_err_t err = i2c_bus_write_bytes(devHandle, command, sizeof(offset), offset);
                if (err != ESP_OK) {
                    ESP_LOGE(TAG, "Metadata 0x%02X: requesting offset %u failed: %s", command,
                             static_cast<unsigned>(cbor.size()), esp_err_to_name(err));
                    return std::nullopt;
                }
                // Gives the slave time to handle the write (it clears its tx buffer at offset 0, see
                // resetMetadataTransmitBuffer) before the read starts
                vTaskDelay(pdMS_TO_TICKS(METADATA_REQUEST_DELAY_MS));

                // One read of the whole frame (see METADATA_FRAME_SIZE). NULL_I2C_MEM_ADDR skips the register write,
                // so this is a plain read of the slave's tx buffer
                uint8_t frame[METADATA_FRAME_SIZE];
                err = i2c_bus_read_bytes(devHandle, NULL_I2C_MEM_ADDR, sizeof(frame), frame);
                if (err != ESP_OK) {
                    ESP_LOGE(TAG, "Metadata 0x%02X: reading chunk failed: %s", command, esp_err_to_name(err));
                    return std::nullopt;
                }
                total = getU32(frame);
                const uint8_t chunkLength = frame[sizeof(uint32_t)];
                if (total == 0 || total > METADATA_MAX_SIZE || chunkLength == 0 || chunkLength > METADATA_CHUNK_SIZE ||
                    cbor.size() + chunkLength > total) {
                    ESP_LOGE(TAG, "Metadata 0x%02X: invalid chunk header (total %u, chunk %u at offset %u)", command,
                             static_cast<unsigned>(total), chunkLength, static_cast<unsigned>(cbor.size()));
                    return std::nullopt;
                }

                if (cbor.empty()) {
                    cbor.reserve(total);
                }
                cbor.insert(cbor.end(), frame + METADATA_HEADER_SIZE, frame + METADATA_HEADER_SIZE + chunkLength);
            } while (cbor.size() < total);
            return cbor;
        }

        template <typename Metadata>
        std::optional<Metadata> readMetadata(i2c_bus_device_handle_t devHandle, ScanI2CCommand command) {
            auto cbor = readMetadataCbor(devHandle, command);
            if (!cbor) {
                return std::nullopt;
            }
            // decoded in place, so the (large) struct is not copied on the stack again
            std::optional<Metadata> metadata(std::in_place);
            try {
                nlohmann::json::from_cbor(cbor->begin(), cbor->end()).get_to(*metadata);
            } catch (const nlohmann::json::exception& e) {
                ESP_LOGE(TAG, "Malformed classifier metadata (0x%02X): %s", command, e.what());
                return std::nullopt;
            }
            return metadata;
        }

        /// Slave side of the chunked metadata transfer: [total:u32 LE][chunkLength:u8][chunk][zero padding]
        bool sendMetadataChunk(const std::vector<uint8_t>& cbor, uint32_t offset, i2c_slave_dev_handle_t slaveHandle,
                               int timeoutMs) {
            if (cbor.empty() || cbor.size() > METADATA_MAX_SIZE) {
                ESP_LOGE(TAG, "Cannot send metadata of %u bytes", static_cast<unsigned>(cbor.size()));
                return false;
            }
            if (offset >= cbor.size()) {
                ESP_LOGW(TAG, "Metadata offset %u out of range (%u bytes), sending from the start",
                         static_cast<unsigned>(offset), static_cast<unsigned>(cbor.size()));
                offset = 0;
            }
            const size_t chunkLength = std::min<size_t>(METADATA_CHUNK_SIZE, cbor.size() - offset);

            // Always the full frame, the master reads exactly METADATA_FRAME_SIZE bytes
            uint8_t data[METADATA_FRAME_SIZE] = {};
            putU32(data, cbor.size());
            data[sizeof(uint32_t)] = static_cast<uint8_t>(chunkLength);
            memcpy(data + METADATA_HEADER_SIZE, cbor.data() + offset, chunkLength);

            const uint32_t length = METADATA_FRAME_SIZE;
            uint32_t written = 0;
            esp_err_t err = i2c_slave_write(slaveHandle, data, length, &written, timeoutMs);
            return err == ESP_OK && written == length;
        }
    }

    std::optional<BasicCNNClassifierMetadata> readClassifierMetadata(i2c_bus_device_handle_t devHandle) {
        return readMetadata<BasicCNNClassifierMetadata>(devHandle, METADATA_BASIC);
    }

    std::optional<CNNClassifierMetadata> readFullClassifierMetadata(i2c_bus_device_handle_t devHandle) {
        return readMetadata<CNNClassifierMetadata>(devHandle, METADATA_FULL);
    }

    void resetMetadataTransmitBuffer(i2c_slave_dev_handle_t slaveHandle) {
#if !CONFIG_IDF_TARGET_ESP32
        const esp_err_t err = i2c_slave_reset_tx_fifo(slaveHandle);
        if (err != ESP_OK) {
            ESP_LOGW(TAG, "Resetting the slave tx buffer failed: %s", esp_err_to_name(err));
        }
#endif
    }

    uint32_t decodeMetadataOffset(const uint8_t* buffer, size_t length) {
        return length >= sizeof(uint32_t) ? getU32(buffer) : 0;
    }

    bool sendCNNClassifierMetadata(const std::vector<uint8_t>& cbor, uint32_t offset, i2c_slave_dev_handle_t slaveHandle,
                                   int timeoutMs) {
        return sendMetadataChunk(cbor, offset, slaveHandle, timeoutMs);
    }

    bool sendFullMetadata(const std::vector<uint8_t>& cbor, uint32_t offset, i2c_slave_dev_handle_t slaveHandle,
                          int timeoutMs) {
        return sendMetadataChunk(cbor, offset, slaveHandle, timeoutMs);
    }

    bool receiveProbeResponse(i2c_bus_device_handle_t devHandle) {
        uint8_t response;
        esp_err_t err = i2c_bus_read_byte(devHandle, PROBE, &response);
        return err == ESP_OK && response != 0;
    }

    bool sendProbeResponse(i2c_slave_dev_handle_t slaveHandle, int timeoutMs) {
        uint8_t response = 0x01; // Arbitrary non-zero value to indicate presence
        uint32_t written = 0;
        esp_err_t err = i2c_slave_write(slaveHandle, &response, sizeof(response), &written, timeoutMs);
        return err == ESP_OK && written == sizeof(response);
    }

    ScanResultStatus checkScanResultReady(i2c_bus_device_handle_t devHandle) {
        ScanResultStatus status;
        esp_err_t err = i2c_bus_read_byte(devHandle, SCAN_RESULT_READY, reinterpret_cast<uint8_t*>(&status));
        if (err != ESP_OK) {
            return ScanResultStatus::ERROR;
        }
        return status;
    }

    bool sendScanResultStatus(ScanResultStatus status, i2c_slave_dev_handle_t slaveHandle, int timeoutMs) {
        uint32_t written = 0;
        esp_err_t err = i2c_slave_write(slaveHandle, reinterpret_cast<uint8_t*>(&status), sizeof(status), &written, timeoutMs);
        return err == ESP_OK && written == sizeof(status);
    }
}
#endif