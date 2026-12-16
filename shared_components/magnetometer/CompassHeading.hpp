#pragma once
#include <cmath>

#include "GyroscopeAngles.hpp"

// Compass heading in degrees [0, 360), clockwise from magnetic north, from the magnetic field in airframe axes
// (x nose, y left, z up; any unit). The Earth's field points steeply downwards (about 65 deg in central Europe), so
// the field is first rotated back to level with the current roll and pitch; without this a small tilt already
// changes the heading by a multiple of the tilt angle.
// Undefined for a nose pointing straight up or down.
inline float compassHeading(const float x, const float y, const float z, const GroundAngle& angle) {
    constexpr float DEG_TO_RADIANS = 3.14159265358979323846f / 180.0f;
    const float roll = angle.roll * DEG_TO_RADIANS;
    const float pitch = angle.pitch * DEG_TO_RADIANS;

    const float left = y * std::cos(roll) - z * std::sin(roll);
    const float upWithoutRoll = y * std::sin(roll) + z * std::cos(roll);
    const float forward = x * std::cos(pitch) - upWithoutRoll * std::sin(pitch);

    // Facing east, north is to the left
    const float heading = std::atan2(left, forward) / DEG_TO_RADIANS;
    return heading < 0.0f ? heading + 360.0f : heading;
}
