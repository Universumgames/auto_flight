#include "CameraComMaster.hpp"

#ifdef NATIVE_BUILD
#include "CameraCommunication.hpp"

void CameraComMasterClass::init() {
}

bool CameraComMasterClass::isSlaveConnected() const {
    return false;
}

CameraCommunication::ScanResultStatus CameraComMasterClass::getScanResultStatus() const {
    return CameraCommunication::ScanResultStatus::ERROR;
}

std::optional<CameraCommunication::ScanResult> CameraComMasterClass::getScanResult() const {
    return std::nullopt;
}

void CameraComMasterClass::requestScan(const CameraCommunication::ScanRequest& request) {

}

std::optional<CNNClassifierMetadata> CameraComMasterClass::getCNNClassifierMetadata() const {
    return std::nullopt;
}

std::optional<BasicCNNClassifierMetadata> CameraComMasterClass::getBasicClassifierMetadata() const {
    return std::nullopt;
}

std::optional<CameraInfo> CameraComMasterClass::getCameraInfo() const {
    return std::nullopt;
}
#endif
