#include "FlightController.hpp"

#include "Barometer.hpp"
#include "FlightStorage.hpp"
#include "GPS_Reader.hpp"
#include "Gyroscope.hpp"
#include "i2c_manager.hpp"
#include "mpu6050.h"
#include "Flight_Communication.hpp"
#include "LoRa_Communication.hpp"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include <variant>

#include "Battery.hpp"
#include "geo_helper.hpp"
#include "route_planner.hpp"
#include "MotorComMaster.hpp"
#include "Magnetometer.hpp"
#include "OledDisplay.hpp"
#include "types.hpp"
#include "CameraComMaster.hpp"
#include "ServoConfig.hpp"

static FlightControllerClass* flight_controller = nullptr;

FlightControllerClass& FlightController = FlightControllerClass::getInstance();

const char* FlightControllerClass::TAG_FLIGHT_CONTROLLER = "FlightController";

FlightControllerClass* FlightControllerClass::getInstancePtr() {
    if (flight_controller == nullptr) {
        flight_controller = new FlightControllerClass();
    }
    return flight_controller;
}

FlightControllerClass& FlightControllerClass::getInstance() {
    return *getInstancePtr();
}

FlightControllerClass::FlightControllerClass() = default;

void FlightControllerClass::init() {
    I2CManager::getBus(); // initialize I2C bus

    FlightStorage.init();
    FlightStorage.updateFlightState(FlightState::PLANNING);

    LoRa_Communication.begin();

    GPS_Reader.begin();
    MotorComMaster.init();
    CameraComMaster.init();
    if (auto metadata = CameraComMaster.getCNNClassifierMetadata()) {
        FlightStorage.updateCNNClassifierMetadata(*metadata);
    }
    else {
        ESP_LOGW(TAG_FLIGHT_CONTROLLER, "Could not read the classifier metadata from the camera controller");
    }
    if (auto cameraInfo = CameraComMaster.getCameraInfo()) {
        // The mount tilt is configured here, the camera controller only receives it with each scan request
        cameraInfo->mountTiltDeg = static_cast<float>(CONFIG_CAMERA_MOUNT_TILT);
        FlightStorage.updateCameraInfo(*cameraInfo);
    }
    else {
        ESP_LOGW(TAG_FLIGHT_CONTROLLER, "Could not read the camera info from the camera controller");
    }
    Magnetometer.begin();
    Gyroscope.begin();
    Barometer.begin();
    Battery.begin();
    OledDisplay.begin();
    ServoConfig.init();

    Flight_Communication::begin();

    xTaskCreate(flightTaskEntry, "FlightControllerFlightTask", 4096, this, tskIDLE_PRIORITY + 1, nullptr);
    xTaskCreate(sendUpdateTaskEntry, "FlightControllerSendUpdateTask", 4096, this, 10, nullptr);

    LoRa_Communication.registerReceivePacketCallback([this](const LoRaPacket packet) {
        communicationCallback(packet);
    });

    FlightStorage.registerDataChangeCallback([](uint32_t) {
        ESP_LOGI(TAG_FLIGHT_CONTROLLER, "Planned route changed, sending update with size %d",
                 FlightStorage.getPlannedRoute().getRoute().size());
        Flight_Communication::sendPlannedRoute();
        ESP_LOGI(TAG_FLIGHT_CONTROLLER, "Planned route sent");
    }, FlightStorageClass::DataUpdateType::ROUTE);

    FlightStorage.registerDataChangeCallback([this](uint32_t) {
        ESP_LOGI(TAG_FLIGHT_CONTROLLER, "Planned area changed, recalculating route");
        // Recalculate the route based on the new planned area
        this->recalculateRoute(FlightStorage.getPlannedArea());
    }, FlightStorageClass::DataUpdateType::AREA);

    vTaskDelay(pdMS_TO_TICKS(200));
}

void FlightControllerClass::flightTaskEntry(void* param) {
    auto* instance = static_cast<FlightControllerClass*>(param);
    instance->flightTask();
}

std::optional<Waypoint> FlightControllerClass::getNextWaypoint() const {
    auto plannedRoute = FlightStorage.getPlannedRoute();
    if (nextWaypointIndex < plannedRoute.getRoute().size()) {
        return plannedRoute.getRoute()[nextWaypointIndex];
    }
    return std::nullopt;
}

WaypointType FlightControllerClass::getCurrentPathType() const {
    if (FlightStorage.getPlannedRoute().getRoute().empty()) {
        return WaypointType::NONE;
    }
    auto lastWaypoint = nextWaypointIndex > 0
                            ? std::optional(FlightStorage.getPlannedRoute().getRoute()[nextWaypointIndex - 1])
                            : std::nullopt;
    if (!lastWaypoint.has_value()) {
        return WaypointType::NONE;
    }
    auto nextWaypoint = getNextWaypoint();
    return nextWaypoint.transform([](const Waypoint& w) { return w.type; }).value_or(WaypointType::NONE);
}

void FlightControllerClass::recalculateRoute(const PlannedAreaPacket& newPlannedArea) {
    if (newPlannedArea.getShape().empty()) {
        ESP_LOGE(TAG_FLIGHT_CONTROLLER, "Cannot recalculate route: planned area is empty");
        return;
    }
    auto plannedRoute = RoutePlanner.planRoute(newPlannedArea.getShape(),
                                               newPlannedArea.getNoFlyZones(),
                                               newPlannedArea.getSettings(),
                                               FlightStorage.getCameraInfo());
    FlightStorage.updatePlannedRoute(plannedRoute);
    nextWaypointIndex = 0;
    FlightStorage.updateFlightState(FlightState::PLANNED);
}


void FlightControllerClass::checkAndAdvanceWaypoint(Coordinate currentPosition) {
    if (Coordinate::isInvalid(currentPosition)) return;

    if (FlightStorage.getFlightState() != FlightState::FLYING && FlightStorage.getFlightState() !=
        FlightState::RETURNING) {
        return; // don't advance waypoints if not flying
    }

    auto plannedRoute = FlightStorage.getPlannedRoute();
    if (nextWaypointIndex >= plannedRoute.getRoute().size()) {
        FlightStorage.updateFlightState(FlightState::RETURNING);
        return;
    }

    const Coordinate waypoint = plannedRoute.getRoute()[nextWaypointIndex].coordinate;
    if (distanceInMeters(currentPosition, waypoint) <= CONFIG_WAYPOINT_REACHED_RADIUS_M) {
        nextWaypointIndex++;
        ESP_LOGI(TAG_FLIGHT_CONTROLLER, "Waypoint %d reached, advancing to %d/%d",
                 nextWaypointIndex - 1, nextWaypointIndex, plannedRoute.getRoute().size());
    }
}

void FlightControllerClass::setServosForCalibrationMode() {
    if (lastCalibrationPacket.has_value()) {
        const auto& calibrations = lastCalibrationPacket->calibrations;
        for (size_t i = 0; i < calibrations.size(); i++) {
            MotorComMaster.setCommand(calibrations[i].type, lastCalibrationPacket->testValues[i]);
        }
        MotorComMaster.sendFullControlPacket();
    }
}

std::optional<ScanResult> FlightControllerClass::checkArea(float height, Coordinate currentPosition) {
    auto status = CameraComMaster.getScanResultStatus();
    switch (status) {
    case CameraCommunication::ScanResultStatus::WORKING: {
        ESP_LOGD(TAG_FLIGHT_CONTROLLER, "Camera is still processing the scan");
        return std::nullopt;
    }
    case CameraCommunication::ScanResultStatus::ERROR: {
        ESP_LOGE(TAG_FLIGHT_CONTROLLER, "Camera scan failed");
        return std::nullopt;
    }
    case CameraCommunication::ScanResultStatus::WAITING: {
        ESP_LOGD(TAG_FLIGHT_CONTROLLER, "Camera is waiting, sending scan request");
        const auto groundAngle = Gyroscope.getGroundAngle();
        CameraCommunication::ScanRequest request{
            .position = currentPosition,
            .groundAngle = groundAngle,
            .heading = Magnetometer.getHeading(groundAngle),
            .heightAboveGround = height,
            .cameraMountTiltDeg = static_cast<float>(CONFIG_CAMERA_MOUNT_TILT)
        };
        CameraComMaster.requestScan(request);
        return std::nullopt;
    }
    case CameraCommunication::ScanResultStatus::READY: {
        ESP_LOGD(TAG_FLIGHT_CONTROLLER, "Camera scan result is ready");
        auto result = CameraComMaster.getScanResult();
        if (result.has_value()) {
            const auto& labels = FlightStorage.getCNNClassifierMetadata().labels;
            const int top = result->topClass();
            const std::string label = top >= 0 && static_cast<size_t>(top) < labels.size() ? labels[top] : "Unknown";
            const float confidence = top >= 0 ? result->classProbabilities[top] : 0.0f;
            ESP_LOGI(TAG_FLIGHT_CONTROLLER, "Received scan result from camera: id=%d label=%s confidence=%.2f",
                     top, label.c_str(), confidence);
            return result;
        }
        ESP_LOGE(TAG_FLIGHT_CONTROLLER, "Failed to create CoveredQuadrilateral from camera scan result");
        return std::nullopt;
    }
    }
    ESP_LOGE(TAG_FLIGHT_CONTROLLER, "Unknown camera scan result status: %d", static_cast<int>(status));
    return std::nullopt;
}
