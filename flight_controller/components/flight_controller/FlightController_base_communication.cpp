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

void FlightControllerClass::sendUpdateTaskEntry(void* param) {
    auto* instance = static_cast<FlightControllerClass*>(param);
    instance->sendUpdateTask();
}

[[noreturn]] void FlightControllerClass::sendUpdateTask() const {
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
        case PacketType::CAMERA_INFO:
            Flight_Communication::sendCameraInfo();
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
        case PacketType::AVAILABLE_ROUTE_ALGORITHMS:
            Flight_Communication::sendAvailableRouteAlgorithms(RoutePlanner.getSupportedAlgorithms());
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
            if (ServoConfig.save()) {
                ESP_LOGI(TAG_FLIGHT_CONTROLLER, "Saved servo calibrations to storage");
                // The frontend waits for this confirmation and resends the save until it arrives,
                // so a save lost on the LoRa link is noticed. Without it nothing is confirmed.
                Flight_Communication::sendServoCalibration(ServoCalibrationPacket(
                    GPS_Reader.getGPSLatestTime(), ServoConfig.getCalibrations(), false, {}, false, true));
            }
            else {
                ESP_LOGE(TAG_FLIGHT_CONTROLLER, "Failed to save servo calibrations to storage");
            }
        }
        break;
    }
    case PacketType::ROUTE_HISTORY: {
        ESP_LOGW(TAG_FLIGHT_CONTROLLER, "Received route history packet, discarding");
        break;
    }
    case PacketType::COMPONENT_STATUS: {
        ESP_LOGW(TAG_FLIGHT_CONTROLLER, "Received component status packet, discarding");
        break;
    }
    case PacketType::CNN_CLASSIFIER_METADATA: {
        ESP_LOGW(TAG_FLIGHT_CONTROLLER, "Received CNN classifier metadata packet, discarding");
        break;
    }
    case PacketType::CNN_CLASSIFIER_METADATA_BASIC: {
        ESP_LOGW(TAG_FLIGHT_CONTROLLER, "Received CNN classifier metadata basic packet, discarding");
        break;
    }
    case PacketType::CAMERA_INFO: {
        ESP_LOGW(TAG_FLIGHT_CONTROLLER, "Received camera info packet, discarding");
        break;
    }
    case PacketType::PLANNED_ROUTE: {
        ESP_LOGW(TAG_FLIGHT_CONTROLLER, "Received planned route packet, discarding");
        break;
    }
    case PacketType::FLIGHT_DATA: {
        ESP_LOGW(TAG_FLIGHT_CONTROLLER, "Received flight data packet, discarding");
        break;
    }
    case PacketType::ROUTE_HISTORY_REQUEST: {
        ESP_LOGW(TAG_FLIGHT_CONTROLLER, "Received route history request packet, not implemented");
        break;
    }
    case PacketType::AVAILABLE_ROUTE_ALGORITHMS: {
        ESP_LOGW(TAG_FLIGHT_CONTROLLER, "Received available route algorithms packet, discarding");
        break;
    }
    default:
        ESP_LOGW(TAG_FLIGHT_CONTROLLER, "Unhandled packet type: 0x%xd", basePacket->type);
        break;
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