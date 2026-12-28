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