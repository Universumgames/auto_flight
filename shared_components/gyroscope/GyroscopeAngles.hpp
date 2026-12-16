#pragma once

// Plain attitude types, kept free of any driver dependency so they can be used
// by other components (e.g. cam_com) and in native builds.

// roll/pitch in degrees, with the boot-time level-calibration bias
// already removed - 0 means "level as calibrated", not "raw IMU zero".
// roll: right wing down is positive, pitch: nose up is positive.
struct GroundAngle {
    float roll, pitch;
};

struct PlaneAngle : GroundAngle {
    float yaw;
};
