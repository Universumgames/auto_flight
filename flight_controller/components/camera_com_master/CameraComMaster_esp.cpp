#include "CameraComMaster.hpp"

#ifndef NATIVE_BUILD
#include "CameraCommunication.hpp"
#include "i2c_bus.h"
#include "i2c_manager.hpp"

void CameraComMasterClass::init() {
    devHandle = i2c_bus_device_create(I2CManager::getBus(), CAMERA_CONTROLLER_I2C_ADDR, i2c_bus_get_current_clk_speed(I2CManager::getBus()));
}

bool CameraComMasterClass::isSlaveConnected() {
    if (!devHandle) {
        return false;
    }
    bool result = CameraCommunication::receiveProbeResponse(devHandle);
    return result;
}

bool CameraComMasterClass::isResultReady() {
    return CameraCommunication::checkScanResultReady(devHandle);
}

std::optional<CameraCommunication::ScanResult> CameraComMasterClass::getScanResult() {
    if (!isResultReady()) {
        return std::nullopt;
    }
    return CameraCommunication::receiveScanResult(devHandle);
}

void CameraComMasterClass::requestScan(const CameraCommunication::ScanRequest& request) {
    if (!isSlaveConnected()) {
        ESP_LOGE("CameraComMaster", "Cannot request scan: Camera slave not connected");
        return;
    }
    CameraCommunication::sendScanRequest(request, devHandle);
}
#endif