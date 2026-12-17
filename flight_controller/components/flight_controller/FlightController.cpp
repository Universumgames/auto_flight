//
// Created by Tom Arlt on 08.05.26.
//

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

[[noreturn]] void FlightControllerClass::flightTask() {
    while (true) {
        auto currentTime = GPS_Reader.getGPSLatestTime();
        auto batteryPercentage = Battery.getVoltagePercentage();
        ESP_LOGD(TAG_FLIGHT_CONTROLLER, "Battery percentage: %d%%", batteryPercentage);
        FlightStorage.updatePlaneBatteryPercentage(batteryPercentage, currentTime);
        //auto planeAngle = Gyroscope.getAngle();
        auto position = FlightStorage.updatePlanePosition(
            GPS_Reader.getCurrentPosition().value_or(Coordinate::invalid()), currentTime);
        auto pressure = FlightStorage.updatePlanePressure(Barometer.getPressure(), currentTime);
        vTaskDelay(1);
        auto groundPressure = FlightStorage.getBasePressure();
        auto currentAltitude = altitudeAverage.push(BarometerClass::calculateAltitude(groundPressure, pressure));
        auto planeAngle = Gyroscope.getGroundAngle();
        // before smoothing, so that the attitude belongs to the same moment as the magnetometer reading
        auto compassHeading = headingAverage.push(Magnetometer.getHeading(planeAngle));
        planeAngle.roll = rollAverage.push(planeAngle.roll);
        planeAngle.pitch = pitchAverage.push(planeAngle.pitch);

        //ESP_LOGI("GNDANG", "roll: %f, pitch: %f, yaw deg: %f", planeAngle.roll, planeAngle.pitch, planeAngle.yaw);
        //ESP_LOGI("MAGN", "x: %.1f mG, y: %.1f mG, z: %.1f mG, heading: %.1f deg, ready: %d, overflow: %d", magnetHeading.x, magnetHeading.y, magnetHeading.z, compassHeading, Magnetometer.isAvailable(), Magnetometer.isOverflow());

        ESP_LOGD("ATTITUDE", "roll: %.2f deg, pitch: %.2f deg, heading: %.2f deg", planeAngle.roll, planeAngle.pitch,
                 compassHeading);

        updateConnectionStates();

        // advance waypoint index if close enough, then steer
        checkAndAdvanceWaypoint(position);

        if (lastCalibrationPacket.has_value() && lastCalibrationPacket->enterCalibrationMode) {
            setServosForCalibrationMode();
            continue;
        }
        if (getNextWaypoint().has_value())
            steerToWaypoint(getNextWaypoint()->coordinate, currentAltitude, planeAngle, compassHeading);
        if (getCurrentPathType() == WaypointType::SCAN) {
            auto checkedArea = checkArea(currentAltitude, position);
            lastCheckedArea = checkedArea.value_or(lastCheckedArea);
        }
        vTaskDelay(pdMS_TO_TICKS(50));
    }
}

void FlightControllerClass::updateConnectionStates() {
    FlightStorage.updatePlaneGPSConnectionState(GPS_Reader.hasValidPosition()
                                                    ? ConnectionState::CONNECTED
                                                    : ConnectionState::CONNECTING);
    FlightStorage.updatePlaneMotorControlConnectionState(MotorComMaster.isSlaveConnected()
                                                             ? ConnectionState::CONNECTED
                                                             : ConnectionState::CONNECTING);
    FlightStorage.updatePlaneManualOverride(MotorComMaster.isManualOverride());
    FlightStorage.updatePlaneMagnetometerConnectionState(Magnetometer.isAvailable()
                                                             ? ConnectionState::CONNECTED
                                                             : ConnectionState::CONNECTING);
    FlightStorage.updatePlaneAccelerometerConnectionState(Gyroscope.initialized()
                                                              ? ConnectionState::CONNECTED
                                                              : ConnectionState::CONNECTING);
    FlightStorage.updatePlaneBarometerConnectionState(Barometer.available()
                                                          ? ConnectionState::CONNECTED
                                                          : ConnectionState::CONNECTING);
    FlightStorage.updatePlaneBatteryConnectionState(Battery.isAvailable()
                                                        ? ConnectionState::CONNECTED
                                                        : ConnectionState::CONNECTING);
    FlightStorage.updatePlaneCameraControlConnectionState(CameraComMaster.isSlaveConnected()
                                                              ? ConnectionState::CONNECTED
                                                              : ConnectionState::CONNECTING);
}

void FlightControllerClass::sendUpdateTaskEntry(void* param) {
    auto* instance = static_cast<FlightControllerClass*>(param);
    instance->sendUpdateTask();
}

[[noreturn]] void FlightControllerClass::sendUpdateTask() {
    while (true) {
        ESP_LOGI(TAG_FLIGHT_CONTROLLER, "Sending updates: position, sensor, component status");
        Flight_Communication::sendPosition();
        Flight_Communication::sendSensorUpdate();
        Flight_Communication::sendComponentStatus();
        Flight_Communication::sendFlightData(FlightStorage.getFlightState(), nextWaypointIndex,
                                             getNextWaypoint().transform([](const Waypoint& wp) {
                                                 return wp.coordinate;
                                             }).value_or(Coordinate::invalid()),
                                             targetAltitude, lastCheckedArea);
        vTaskDelay(pdMS_TO_TICKS(CONFIG_SEND_UPDATE_INTERVAL_MS));
    }
}

void FlightControllerClass::communicationCallback(LoRaPacket packet) {
    auto decodedPacket = Flight_Communication::decodePacket(packet);
    /// invalid packet, ignore
    if (!decodedPacket) {
        ESP_LOGW(TAG_FLIGHT_CONTROLLER, "Received invalid packet");
        return;
    }
    auto basePacket = decodedPacket.get();

    ESP_LOGD(TAG_FLIGHT_CONTROLLER, "Received packet of type 0x%02x at time %ld", basePacket->type,
             basePacket->timestamp);

    /// ignore packets from other planes
    if (basePacket->id != 0 && basePacket->id != DeviceId::get32()) {
        ESP_LOGW(TAG_FLIGHT_CONTROLLER, "Received packet with unexpected source/destination ID: %u, expected: %u",
                 basePacket->id, DeviceId::get32());
        return;
    }

    switch (basePacket->type) {
    case PacketType::SENSOR_UPDATE: {
        auto sensorUpdate = reinterpret_cast<SensorUpdate*>(decodedPacket.get());
        ESP_LOGI(TAG_FLIGHT_CONTROLLER, "Received sensor update: pressure=%.2f", sensorUpdate->pressure);
        FlightStorage.updateBasePressure(sensorUpdate->pressure, sensorUpdate->timestamp);
        break;
    }
    case PacketType::POSITION: {
        auto positionUpdate = reinterpret_cast<PositionUpdate*>(decodedPacket.get());
        ESP_LOGI(TAG_FLIGHT_CONTROLLER, "Received position update: %s", positionUpdate->position.toString().c_str());
        FlightStorage.updateBasePosition(positionUpdate->position, positionUpdate->timestamp);
        break;
    }
    case PacketType::PLANNED_AREA: {
        auto plannedArea = reinterpret_cast<PlannedAreaPacket*>(decodedPacket.get());
        ESP_LOGI(TAG_FLIGHT_CONTROLLER, "Received planned area with %d points", plannedArea->getShape().size());
        if (*plannedArea == FlightStorage.getPlannedArea()) {
            // shape, no-fly zones and settings
            ESP_LOGI(TAG_FLIGHT_CONTROLLER, "Received planned area is the same as current");
            break;
        }
        FlightStorage.updatePlannedArea(*plannedArea);
        break;
    }
    case PacketType::PLANNED_ROUTE_CONFIRMATION: {
        auto confirmation = reinterpret_cast<PlannedRouteConfirmationPacket*>(decodedPacket.get());
        ESP_LOGI(TAG_FLIGHT_CONTROLLER, "Received planned route confirmation with %d hash", confirmation->hash);
        auto routeHash = FlightStorage.getPlannedRoute().getMetadata().hash;
        if (routeHash != confirmation->hash) {
            ESP_LOGW(TAG_FLIGHT_CONTROLLER, "Planned route hash mismatch: expected %d, got %d", routeHash,
                     confirmation->hash);
            return;
        }
        ESP_LOGI(TAG_FLIGHT_CONTROLLER, "Planned route confirmed, starting flight");
        FlightStorage.updateFlightState(FlightState::FLYING);
        break;
    }
    case PacketType::DATA_REQUEST: {
        auto request = reinterpret_cast<DataRequest*>(decodedPacket.get());
        ESP_LOGI(TAG_FLIGHT_CONTROLLER, "Received data request for type 0x%02x", request->requestedType);
        switch (request->requestedType) {
        case PacketType::SENSOR_UPDATE:
            Flight_Communication::sendSensorUpdate();
            break;
        case PacketType::POSITION:
            Flight_Communication::sendPosition();
            break;
        case PacketType::COMPONENT_STATUS:
            Flight_Communication::sendComponentStatus();
            break;
        case PacketType::PLANNED_ROUTE:
            Flight_Communication::sendPlannedRoute();
            break;
        case PacketType::ROUTE_HISTORY:
            Flight_Communication::sendRouteHistory();
            break;
        case PacketType::CNN_CLASSIFIER_METADATA:
            Flight_Communication::sendCNNClassifierMetadata();
            break;
        case PacketType::FLIGHT_DATA:
            Flight_Communication::sendFlightData(FlightStorage.getFlightState(), nextWaypointIndex,
                                                 getNextWaypoint()->coordinate,
                                                 targetAltitude, lastCheckedArea);
            break;
        case PacketType::SERVO_CALIBRATION:
            Flight_Communication::sendServoCalibration(lastCalibrationPacket.value_or(
                ServoCalibrationPacket(GPS_Reader.getGPSLatestTime(), ServoConfig.getCalibrations(), false, {})));
            break;
        default:
            ESP_LOGW(TAG_FLIGHT_CONTROLLER, "Unhandled requested type: 0x%02x", request->requestedType);
            break;
        }
        break;
    }
    case PacketType::SERVO_CALIBRATION: {
        auto calibrationPacket = reinterpret_cast<ServoCalibrationPacket*>(decodedPacket.get());
        ESP_LOGI(TAG_FLIGHT_CONTROLLER,
                 "Received servo calibration packet with %d calibrations, enterCalibrationMode=%d",
                 calibrationPacket->calibrations.size(), calibrationPacket->enterCalibrationMode);
        if (FlightStorage.getFlightState() == FlightState::FLYING)
            return;
        lastCalibrationPacket = *calibrationPacket;
        for (const auto& calibration : calibrationPacket->calibrations) {
            if (!ServoConfig.setCalibration(calibration)) {
                ESP_LOGW(TAG_FLIGHT_CONTROLLER, "Failed to set servo calibration for type %d",
                         static_cast<int>(calibration.type));
            }
            else {
                ESP_LOGI(TAG_FLIGHT_CONTROLLER,
                         "Set servo calibration for type %d: min=%d, neutral=%d, max=%d, reverse=%d",
                         static_cast<int>(calibration.type), calibration.min, calibration.neutral, calibration.max,
                         calibration.reverse);
            }
        }
        if (!calibrationPacket->enterCalibrationMode && calibrationPacket->saveOnExit) {
            ServoConfig.save();
            ESP_LOGI(TAG_FLIGHT_CONTROLLER, "Saved servo calibrations to storage");
        }
        break;
    }
    default:
        ESP_LOGW(TAG_FLIGHT_CONTROLLER, "Unhandled packet type: 0x%xd", basePacket->type);
        break;
    }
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
                                               newPlannedArea.getSettings());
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

void FlightControllerClass::steerToWaypoint(Coordinate waypoint, float height, GyroscopeClass::GroundAngle angle,
                                            float compassHeading) {
    ESP_LOGD(TAG_FLIGHT_CONTROLLER, "Steering to waypoint: %s", waypoint.toString().c_str());
    // --- Rudder: steer toward waypoint ---
    int8_t rudder = 50;
    if (FlightStorage.getFlightState() == FlightState::FLYING && !Coordinate::isInvalid(waypoint)) {
        auto currentPosition = GPS_Reader.getCurrentPosition().value_or(Coordinate::invalid());
        if (!Coordinate::isInvalid(currentPosition)) {
            const float bearing = SteeringLaw::computeBearing(currentPosition, waypoint);
            const float headingErrorDeg = SteeringLaw::headingError(bearing, compassHeading);
            rudder = SteeringLaw::computeRudder(headingErrorDeg, CONFIG_RUDDER_SERVO_MIN, CONFIG_RUDDER_SERVO_MAX);
            ESP_LOGD(TAG_FLIGHT_CONTROLLER, "Rudder: bearing=%.1f heading=%.1f error=%.1f rudder=%d",
                     bearing, compassHeading, headingErrorDeg, rudder);
        }
    }

    // --- Altitude hold: PI on altitude error drives thrust and sets target pitch ---
    const float altitudeError = targetAltitude - static_cast<float>(height);
    const auto [thrust, targetPitch] = altitudeHold.update(altitudeError);

    ESP_LOGD(TAG_FLIGHT_CONTROLLER, "AltHold: alt=%d target=%.0f err=%.1f targetPitch=%.1f thrust=%d",
             height, targetAltitude, altitudeError, targetPitch, thrust);

    // --- Aileron/Pitch: keep wings level and drive toward targetPitch ---
    const float pitchError = targetPitch - angle.pitch;
    const auto [aileron, pitch] = attitude.update(angle.roll, pitchError);
    ESP_LOGD(TAG_FLIGHT_CONTROLLER, "Aileron: roll=%.1f out=%d", angle.roll, aileron);
    ESP_LOGD(TAG_FLIGHT_CONTROLLER, "Pitch: pitch=%.1f target=%.1f err=%.1f out=%d",
             angle.pitch, targetPitch, pitchError, pitch);

    const auto servoOut = ServoConfig.apply({
        .thrust = thrust,
        .pitch = pitch,
        .rudder = rudder,
        .aileronDiff = aileron
    });
    MotorComMaster.sendFullControlPacket(servoOut.aileronDiff, servoOut.pitch, servoOut.thrust, servoOut.rudder);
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
            .heightAboveGround = height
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
