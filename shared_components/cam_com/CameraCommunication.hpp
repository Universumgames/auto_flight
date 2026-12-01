#pragma once
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "FlightPackets.generated.hpp"
#include "GyroscopeAngles.hpp"

#ifndef NATIVE_BUILD
#include "i2c_bus.h"
#include "driver/i2c_slave.h"
#endif

#define CAMERA_CONTROLLER_I2C_ADDR 0x44

namespace CameraCommunication {
    enum ScanI2CCommand : uint8_t {
        PROBE = 0x00,
        SCAN_REQUEST = 0x01,
        SCAN_RESULT_READY = 0x02,
        SCAN_RESULT_DATA = 0x03,
        METADATA_BASIC = 0x04,
        METADATA_FULL = 0x05,
    };

    struct ScanRequest {
        Coordinate position;
        GroundAngle groundAngle{};
        float heading{};
        float heightAboveGround{};
    };

    struct ScanResult {
        uint8_t resultId = 0;
        float confidence = 0.0f;
        Coordinate area[4]; // The four corners of the scanned area, in order
    };

    /**
     * Classifier metadata (METADATA_BASIC / METADATA_FULL) is CBOR (nlohmann::json::to_cbor) and larger than the
     * slave's transmit buffer, so it is read in chunks:
     *   master writes [command][offset:u32 LE]
     *   master reads  [total:u32 LE][chunkLength:u8][chunkLength bytes of the CBOR starting at offset][zero padding]
     * repeated with offset += chunkLength until offset == total.
     * Every read is exactly METADATA_FRAME_SIZE bytes in one transaction: each read makes the slave write one response,
     * a response the master reads only partially would stay in the slave's transmit buffer and shift all later reads.
     * When the master writes offset 0 the slave clears its transmit buffer (resetMetadataTransmitBuffer), which drops
     * leftovers of an aborted transfer. That must happen before the read starts: the reset also resets the
     * peripheral's state machine and breaks a transaction in progress, so the master waits
     * METADATA_REQUEST_DELAY_MS between the write and the read.
     */
    constexpr size_t METADATA_CHUNK_SIZE = 200;
    constexpr size_t METADATA_HEADER_SIZE = sizeof(uint32_t) + sizeof(uint8_t);
    constexpr size_t METADATA_FRAME_SIZE = METADATA_HEADER_SIZE + METADATA_CHUNK_SIZE;
    constexpr uint32_t METADATA_REQUEST_DELAY_MS = 5;
    /// Upper bound the master accepts for the total metadata size, guards against garbage headers
    constexpr uint32_t METADATA_MAX_SIZE = 16 * 1024;

    /**
     * Encode classifier metadata (BasicCNNClassifierMetadata or CNNClassifierMetadata) as CBOR, to be handed to
     * sendCNNClassifierMetadata / sendFullMetadata. Encode once and keep the result, every chunk request reuses it.
     */
    template <typename Metadata>
    std::vector<uint8_t> encodeMetadata(const Metadata& metadata) {
        return nlohmann::json::to_cbor(nlohmann::json(metadata));
    }

    enum class ScanResultStatus : uint8_t {
        /// Waiting for new scan request, the master can send one via SCAN_REQUEST
        WAITING = 0x00,
        /// The scan is complete and the master can read the result via SCAN_RESULT_DATA
        READY = 0x01,
        /// The scan is in progress, the master can wait and poll for READY
        WORKING = 0x02,
        /// Error state
        ERROR = 0xFF,
    };

    // Master side

#ifndef NATIVE_BUILD
    /**
     * Read the basic classifier metadata from the slave in chunks via METADATA_BASIC (see METADATA_CHUNK_SIZE)
     * @param devHandle i2c_bus device of the slave
     * @return the metadata, std::nullopt if a transaction failed or the payload is malformed
     */
    std::optional<BasicCNNClassifierMetadata> readClassifierMetadata(i2c_bus_device_handle_t devHandle);

    /**
     * Read the full classifier metadata from the slave in chunks via METADATA_FULL (see METADATA_CHUNK_SIZE)
     * @param devHandle i2c_bus device of the slave
     * @return the metadata, std::nullopt if a transaction failed or the payload is malformed
     */
    std::optional<CNNClassifierMetadata> readFullClassifierMetadata(i2c_bus_device_handle_t devHandle);

    /**
     * Send a scan request to the slave, written as [SCAN_REQUEST][ScanRequest]
     * @param request the request to send
     * @param devHandle i2c_bus device of the slave
     * @return true on success, false otherwise
     */
    bool sendScanRequest(const ScanRequest& request, i2c_bus_device_handle_t devHandle);

    /**
     * Request the scan result from the slave by writing SCAN_RESULT_DATA and reading back a ScanResult
     * @param devHandle i2c_bus device of the slave
     * @return the result, std::nullopt if the transaction failed
     */
    std::optional<ScanResult> receiveScanResult(i2c_bus_device_handle_t devHandle);

    ScanResultStatus checkScanResultReady(i2c_bus_device_handle_t devHandle);

    bool receiveProbeResponse(i2c_bus_device_handle_t devHandle);

    // Slave side

    /**
     * Wait for the master to send a scan request. On first use this registers the slave's on_receive callback,
     * replacing any previously registered one. Received writes that are not a scan request are discarded.
     * Must not be called from ISR context.
     * @param buffer the buffer containing the received data
     * @param length the length of the data in the buffer
     * @return the request, std::nullopt on timeout or if the callback could not be registered
     */
    std::optional<ScanRequest> decodeScanRequest(const uint8_t* buffer, size_t length);

    /**
     * Write the scan result into the slave's transmit buffer, to be read by the master after it sent SCAN_RESULT_DATA.
     * Must not be called from ISR context.
     * @param result the result to send
     * @param slaveHandle slave device handle
     * @param timeoutMs time to wait for space in the transmit buffer, -1 waits forever
     * @return true if the full result was written, false otherwise
     */
    bool sendScanResult(const ScanResult& result, i2c_slave_dev_handle_t slaveHandle, int timeoutMs = 100);

    /**
     * Decode the chunk offset of a metadata request the master wrote as [command][offset:u32 LE]
     * @param buffer the received data after the command byte
     * @param length the length of the data in the buffer
     * @return the offset, 0 if the master wrote the bare command
     */
    uint32_t decodeMetadataOffset(const uint8_t* buffer, size_t length);

    /**
     * Drop everything in the slave's transmit buffer. Call it when the master starts a metadata transfer (offset 0
     * written), not from the request handler: it breaks a read that is in progress. Must not be called from ISR context.
     */
    void resetMetadataTransmitBuffer(i2c_slave_dev_handle_t slaveHandle);

    /**
     * Write one chunk of the basic classifier metadata into the slave's transmit buffer, to be read by the master
     * via readClassifierMetadata. Must not be called from ISR context.
     * @param cbor the complete metadata, encoded with encodeMetadata(BasicCNNClassifierMetadata)
     * @param offset start of the chunk within cbor, as requested by the master (see decodeMetadataOffset)
     * @param slaveHandle slave device handle
     * @param timeoutMs time to wait for space in the transmit buffer, -1 waits forever
     * @return true if the chunk was written, false otherwise
     */
    bool sendCNNClassifierMetadata(const std::vector<uint8_t>& cbor, uint32_t offset, i2c_slave_dev_handle_t slaveHandle, int timeoutMs = 100);

    bool sendScanResultStatus(ScanResultStatus status, i2c_slave_dev_handle_t slaveHandle, int timeoutMs = 100);

    bool sendProbeResponse(i2c_slave_dev_handle_t slaveHandle, int timeoutMs = 100);

    /**
     * Write one chunk of the full classifier metadata into the slave's transmit buffer, to be read by the master
     * via readFullClassifierMetadata. Must not be called from ISR context.
     * @param cbor the complete metadata, encoded with encodeMetadata(CNNClassifierMetadata)
     * @param offset start of the chunk within cbor, as requested by the master (see decodeMetadataOffset)
     * @param slaveHandle slave device handle
     * @param timeoutMs time to wait for space in the transmit buffer, -1 waits forever
     * @return true if the chunk was written, false otherwise
     */
    bool sendFullMetadata(const std::vector<uint8_t>& cbor, uint32_t offset, i2c_slave_dev_handle_t slaveHandle, int timeoutMs = 100);


#endif
}
