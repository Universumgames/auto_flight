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
        CAMERA_INFO = 0x06,
    };

    struct ScanRequest {
        Coordinate position;
        GroundAngle groundAngle{};
        float heading{};
        float heightAboveGround{};
        /// Degrees the camera is tilted forward from looking straight down (0 = straight down)
        float cameraMountTiltDeg{};
    };

    /// Defined in packets.jtd.json (flight_com), sent as CBOR via the chunked transfer below
    using ScanResult = ::ScanResult;

    /**
     * Classifier metadata (METADATA_BASIC / METADATA_FULL), camera info (CAMERA_INFO) and scan results (SCAN_RESULT_DATA) are CBOR
     * (nlohmann::json::to_cbor of the types generated from packets.jtd.json) and can be larger than the slave's
     * transmit buffer, so they are read in chunks:
     *   master writes [command][offset:u32 LE]
     *   master reads  [total:u32 LE][chunkLength:u8][chunkLength bytes of the CBOR starting at offset][zero padding]
     * repeated with offset += chunkLength until offset == total.
     * Every read is exactly CHUNK_FRAME_SIZE bytes in one transaction: each read makes the slave write one response,
     * a response the master reads only partially would stay in the slave's transmit buffer and shift all later reads.
     * When the master writes offset 0 the slave clears its transmit buffer (resetTransmitBuffer), which drops
     * leftovers of an aborted transfer. That must happen before the read starts: the reset also resets the
     * peripheral's state machine and breaks a transaction in progress, so the master waits
     * CHUNK_REQUEST_DELAY_MS between the write and the read.
     */
    constexpr size_t CHUNK_SIZE = 200;
    constexpr size_t CHUNK_HEADER_SIZE = sizeof(uint32_t) + sizeof(uint8_t);
    constexpr size_t CHUNK_FRAME_SIZE = CHUNK_HEADER_SIZE + CHUNK_SIZE;
    constexpr uint32_t CHUNK_REQUEST_DELAY_MS = 5;
    /// Upper bound the master accepts for the total CBOR size, guards against garbage headers
    constexpr uint32_t CBOR_MAX_SIZE = 16 * 1024;

    /**
     * Encode a type generated from packets.jtd.json (classifier metadata, CameraInfo, ScanResult) as CBOR, to be handed to the
     * chunked send functions. Encode once and keep the result, every chunk request reuses it.
     */
    template <typename T>
    std::vector<uint8_t> encodeCbor(const T& value) {
        return nlohmann::json::to_cbor(nlohmann::json(value));
    }

    /// Whether the chunk the slave sends for offset is the last one of a total bytes long CBOR
    constexpr bool isLastChunk(size_t total, uint32_t offset) {
        return offset >= total || total - offset <= CHUNK_SIZE;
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
     * Read the basic classifier metadata from the slave in chunks via METADATA_BASIC (see CHUNK_SIZE)
     * @param devHandle i2c_bus device of the slave
     * @return the metadata, std::nullopt if a transaction failed or the payload is malformed
     */
    std::optional<BasicCNNClassifierMetadata> readClassifierMetadata(i2c_bus_device_handle_t devHandle);

    /**
     * Read the full classifier metadata from the slave in chunks via METADATA_FULL (see CHUNK_SIZE)
     * @param devHandle i2c_bus device of the slave
     * @return the metadata, std::nullopt if a transaction failed or the payload is malformed
     */
    std::optional<CNNClassifierMetadata> readFullClassifierMetadata(i2c_bus_device_handle_t devHandle);

    /**
     * Read the camera info from the slave in chunks via CAMERA_INFO (see CHUNK_SIZE)
     * @param devHandle i2c_bus device of the slave
     * @return the camera info, std::nullopt if a transaction failed or the payload is malformed
     */
    std::optional<CameraInfo> readCameraInfo(i2c_bus_device_handle_t devHandle);

    /**
     * Send a scan request to the slave, written as [SCAN_REQUEST][ScanRequest]
     * @param request the request to send
     * @param devHandle i2c_bus device of the slave
     * @return true on success, false otherwise
     */
    bool sendScanRequest(const ScanRequest& request, i2c_bus_device_handle_t devHandle);

    /**
     * Read the scan result from the slave in chunks via SCAN_RESULT_DATA (see CHUNK_SIZE). Checks that the slave
     * reports READY first.
     * @param devHandle i2c_bus device of the slave
     * @return the result, std::nullopt if no result is ready, a transaction failed or the CBOR is malformed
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
     * Write one chunk of the scan result into the slave's transmit buffer, to be read by the master via
     * receiveScanResult. Must not be called from ISR context.
     * @param cbor the complete result, encoded with encodeCbor(ScanResult)
     * @param offset start of the chunk within cbor, as requested by the master (see decodeChunkOffset)
     * @param slaveHandle slave device handle
     * @param timeoutMs time to wait for space in the transmit buffer, -1 waits forever
     * @return true if the chunk was written, false otherwise
     */
    bool sendScanResult(const std::vector<uint8_t>& cbor, uint32_t offset, i2c_slave_dev_handle_t slaveHandle, int timeoutMs = 100);

    /**
     * Decode the chunk offset of a chunked request (metadata, scan result) the master wrote as [command][offset:u32 LE]
     * @param buffer the received data after the command byte
     * @param length the length of the data in the buffer
     * @return the offset, 0 if the master wrote the bare command
     */
    uint32_t decodeChunkOffset(const uint8_t* buffer, size_t length);

    /**
     * Drop everything in the slave's transmit buffer. Call it when the master starts a chunked transfer (offset 0
     * written), not from the request handler: it breaks a read that is in progress. Must not be called from ISR context.
     */
    void resetTransmitBuffer(i2c_slave_dev_handle_t slaveHandle);

    /**
     * Write one chunk of the basic classifier metadata into the slave's transmit buffer, to be read by the master
     * via readClassifierMetadata. Must not be called from ISR context.
     * @param cbor the complete metadata, encoded with encodeCbor(BasicCNNClassifierMetadata)
     * @param offset start of the chunk within cbor, as requested by the master (see decodeChunkOffset)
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
     * @param cbor the complete metadata, encoded with encodeCbor(CNNClassifierMetadata)
     * @param offset start of the chunk within cbor, as requested by the master (see decodeChunkOffset)
     * @param slaveHandle slave device handle
     * @param timeoutMs time to wait for space in the transmit buffer, -1 waits forever
     * @return true if the chunk was written, false otherwise
     */
    bool sendFullMetadata(const std::vector<uint8_t>& cbor, uint32_t offset, i2c_slave_dev_handle_t slaveHandle, int timeoutMs = 100);

    /**
     * Write one chunk of the camera info into the slave's transmit buffer, to be read by the master via
     * readCameraInfo. Must not be called from ISR context.
     * @param cbor the complete camera info, encoded with encodeCbor(CameraInfo)
     * @param offset start of the chunk within cbor, as requested by the master (see decodeChunkOffset)
     * @param slaveHandle slave device handle
     * @param timeoutMs time to wait for space in the transmit buffer, -1 waits forever
     * @return true if the chunk was written, false otherwise
     */
    bool sendCameraInfo(const std::vector<uint8_t>& cbor, uint32_t offset, i2c_slave_dev_handle_t slaveHandle, int timeoutMs = 100);


#endif
}
