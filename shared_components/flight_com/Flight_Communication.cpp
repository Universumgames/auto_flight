#include "Flight_Communication.hpp"

#include "Barometer.hpp"
#include "FlightStorage.hpp"
#include "GPS_Reader.hpp"
#include "LoRa_Communication.hpp"
#ifdef FLIGHT_DEVICE_TYPE_PLANE
#include "MotorComMaster.hpp"
#include "Gyroscope.hpp"
#include "Magnetometer.hpp"
#endif
#include <cmath>

void Flight_Communication::begin() {}

bool Flight_Communication::sendPacket(const BasePacket& packet) {
    auto [data, length] = packet.serialize();
#ifdef FLIGHT_DEVICE_TYPE_BASE_STATION
    return LoRa_Communication.sendData(data.get(), length,
                                       packet.id == DeviceId::BASE_STATION
                                           ? LoRa_CommunicationClass::PacketSendType::BROADCAST
                                           : LoRa_CommunicationClass::PacketSendType::PEER_TO_PEER);
#else
    return LoRa_Communication.sendData(data.get(), length);
#endif
}

void Flight_Communication::sendPosition() {
    const Coordinate position = GPS_Reader.getCurrentPosition().value_or(Coordinate::invalid());
    const PositionUpdate packet = {
        GPS_Reader.getGPSLatestTime(),
        position
    };
    sendPacket(packet);
}

void Flight_Communication::sendSensorUpdate() {
    float pressure = Barometer.getPressure();
#ifdef FLIGHT_DEVICE_TYPE_PLANE
    int heading = static_cast<int>(std::lround(Magnetometer.getHeading(Gyroscope.getGroundAngle())));
    float altitude = BarometerClass::calculateAltitude(FlightStorage.getBasePressure(), pressure);
    int batteryPercent = FlightStorage.getPlaneBatteryPercentage();
#else
    float altitude = Barometer.getEstimatedAltitude();
    int heading = 0;
    int batteryPercent = -1;
#endif
    const SensorUpdate packet = {
        GPS_Reader.getGPSLatestTime(),
        pressure,
        altitude,
        heading,
        batteryPercent
    };

    sendPacket(packet);
}

#ifdef FLIGHT_DEVICE_TYPE_BASE_STATION
void Flight_Communication::requestRouteHistory(uint32_t sourceId) {
    BasePacket packet = {
        GPS_Reader.getGPSLatestTime(),
        PacketType::ROUTE_HISTORY_REQUEST
    };
    packet.id = sourceId;

    sendPacket(packet);
}

void Flight_Communication::sendPlannedArea(const uint32_t destId, const PlannedAreaPacket& plannedArea) {
    PlannedAreaPacket packet = plannedArea;
    packet.updateTimestamp(GPS_Reader.getGPSLatestTime());
    packet.id = destId;
    sendPacket(packet);
}
#endif

#ifdef FLIGHT_DEVICE_TYPE_PLANE
void Flight_Communication::sendRouteHistory() {
    FlightHistoryPacket packet = FlightStorage.getFlightRoute();
    packet.updateTimestamp(GPS_Reader.getGPSLatestTime());
    sendPacket(packet);
}

void Flight_Communication::sendPlannedRoute() {
    PlannedRoutePacket packet = FlightStorage.getPlannedRoute();
    packet.updateTimestamp(GPS_Reader.getGPSLatestTime());
    bool ret = sendPacket(packet);
    if (!ret) {
        sendPacket(packet);
    }
}

void Flight_Communication::sendComponentStatus() {
    ComponentStatus status = {
    };
    status.timestamp = GPS_Reader.getGPSLatestTime();
    status.gps = FlightStorage.getPlaneGPSConnectionState();
    status.barometer = FlightStorage.getPlaneBarometerConnectionState();
    status.motorControl = FlightStorage.getPlaneMotorControlConnectionState();
    status.camera = FlightStorage.getPlaneCameraControlConnectionState();
    status.magnetometer = FlightStorage.getPlaneMagnetometerConnectionState();
    status.accelerometer = FlightStorage.getPlaneAccelerometerConnectionState();
    status.battery = FlightStorage.getPlaneBatteryConnectionState();
    status.manualOverride = FlightStorage.getPlaneManualOverride();
    status.flightState = FlightStorage.getFlightState();

    sendPacket(status);
}

void Flight_Communication::sendFlightData(FlightState state, size_t nextWaypointIndex, Coordinate nextWaypoint,
                                          float targetAltitude, const ScanResult& lastCheckedArea) {
    const FlightPacket packet = {
        GPS_Reader.getGPSLatestTime(),
        state,
        nextWaypointIndex,
        nextWaypoint,
        targetAltitude,
        lastCheckedArea
    };
    sendPacket(packet);
}

void Flight_Communication::sendCNNClassifierMetadata() {
    auto metadata = FlightStorage.getCNNClassifierMetadata();
    metadata.updateTimestamp(GPS_Reader.getGPSLatestTime());
    metadata.id = DeviceId::get32();
    sendPacket(metadata);
}

void Flight_Communication::sendCameraInfo() {
    auto info = FlightStorage.getCameraInfo();
    info.updateTimestamp(GPS_Reader.getGPSLatestTime());
    info.id = DeviceId::get32();
    sendPacket(info);
}

void Flight_Communication::sendServoCalibration(const ServoCalibrationPacket& calibrationPacket) {
    ServoCalibrationPacket packet = calibrationPacket;
    packet.updateTimestamp(GPS_Reader.getGPSLatestTime());
    packet.id = DeviceId::get32();
    sendPacket(packet);
}

void Flight_Communication::sendAvailableRouteAlgorithms(const AvailableRouteAlgorithmsPacket& algorithmsPacket) {
    AvailableRouteAlgorithmsPacket packet = algorithmsPacket;
    packet.updateTimestamp(GPS_Reader.getGPSLatestTime());
    packet.id = DeviceId::get32();
    sendPacket(packet);
}
#endif
