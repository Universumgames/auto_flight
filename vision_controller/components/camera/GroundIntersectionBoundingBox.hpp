#pragma once
#include <array>

#include "CameraCommunication.hpp"

/**
 * Projects the four corners of the camera image onto flat ground, giving the quad the camera currently sees.
 *
 * Idea: every image corner corresponds to a ray leaving the camera. We rotate that ray from the plane's frame into
 * the world frame (using mount tilt, roll, pitch and heading) and check where it hits the ground plane that lies
 * heightAboveGround below the camera. The hit points (in meters north/east of the plane) are then converted to lat/lon.
 *
 * Conventions (aviation style):
 * - world frame is North-East-Down (NED), body frame is Forward-Right-Down
 * - heading: degrees clockwise from north
 * - pitch: degrees, nose up is positive
 * - roll: degrees, right wing down is positive
 * - mount tilt: degrees the camera is tilted forward from looking straight down (0 = straight down),
 *   sent by the flight controller in ScanRequest::cameraMountTiltDeg
 *
 * Assumes flat ground and small distances (flat-earth approximation for the lat/lon conversion).
 * See README.md in this component for the math step by step and sources.
 */
namespace GroundIntersectionBoundingBox {
    struct CameraOptics {
        float diagonalFovDeg;    // field of view across the image diagonal
        int imageWidth;          // pixels, used to split the diagonal FOV into horizontal/vertical
        int imageHeight;         // pixels
        float maxGroundDistance; // meters, rays hitting the ground farther away (or never) are clamped to this
    };

    /**
     * Calculate the ground coordinates of the four image corners.
     * @param request plane position, height above ground, heading and roll/pitch at capture time, camera mount tilt
     * @param optics camera lens parameters and clamping distance
     * @return corners in image order: top-left, top-right, bottom-right, bottom-left (top of image = towards the nose)
     */
    std::array<Coordinate, 4> calculateGroundCorners(const CameraCommunication::ScanRequest& request,
                                                     const CameraOptics& optics);
};
