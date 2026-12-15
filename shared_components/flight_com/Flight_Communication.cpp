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
    return LoRa_Communication.sendData(data.get(), length);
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

void Flight_Communication::sendPlannedArea(const uint32_t destId, const AreaData& areaData) {
    PlannedAreaPacket packet = {
         GPS_Reader.getGPSLatestTime(),
        areaData.areaPoints,
        areaData.settings
    };
    packet.id = destId;
    sendPacket(packet);
}
#endif

#ifdef FLIGHT_DEVICE_TYPE_PLANE
void Flight_Communication::sendRouteHistory() {
    const FlightRoute flightRoute = FlightStorage.getFlightRoute();
    const FlightHistoryPacket packet = {
        GPS_Reader.getGPSLatestTime(),
        flightRoute
    };
    sendPacket(packet);
}

void Flight_Communication::sendPlannedRoute() {
    const auto plannedRoute = FlightStorage.getPlannedRoute();
    const RouteType routeTypeToSend = plannedRoute.getRoutePoints().size() > 50 ? RouteType::SUMMARIZED : RouteType::ENTIRE;
    const RouteMetaData meta_data = {
        .settings = plannedRoute.getSettings(),
        .hash = plannedRoute.getHash(),
        .routeType = RouteType::ENTIRE,
        .entireSize = plannedRoute.getRoutePoints().size(),
        .length = plannedRoute.getRouteLength(),
        .estimatedTime = 0 // TODO: calculate estimated time to complete route
    };
    const PlannedRoutePacket packet = {
        GPS_Reader.getGPSLatestTime(),
        plannedRoute.getRoutePoints(),
        plannedRoute.getSettings(),
        meta_data
    };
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

void Flight_Communication::sendFlightData(FlightState state, size_t nextWaypointIndex, Coordinate nextWaypoint, float targetAltitude, const ScanResult& lastCheckedArea) {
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
    metadata.timestamp = GPS_Reader.getGPSLatestTime();
    metadata.id = DeviceId::get32();
    sendPacket(metadata);
}
#endif
