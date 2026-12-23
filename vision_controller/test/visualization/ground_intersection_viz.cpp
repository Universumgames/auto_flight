// C ABI around GroundIntersectionBoundingBox::calculateGroundCorners, built as the shared library
// vision_controller_viz (see test/CMakeLists.txt) and loaded via ctypes by
// visualize_ground_intersection.py, so the viewer always shows what the firmware code computes.

#include "GroundIntersectionBoundingBox.hpp"

extern "C" {

/**
 * @param out receives the corners as [lat, lon] pairs in image order: top-left, top-right, bottom-right, bottom-left
 * @return 0 on success
 */
int gib_calculate_ground_corners(double latitude, double longitude, double heightAboveGround, double heading,
                                 double roll, double pitch, double diagonalFovDeg, int imageWidth, int imageHeight,
                                 double mountTiltDeg, double maxGroundDistance, double* out) {
    CameraCommunication::ScanRequest request{};
    request.position.latitude = static_cast<float>(latitude);
    request.position.longitude = static_cast<float>(longitude);
    request.heightAboveGround = static_cast<float>(heightAboveGround);
    request.heading = static_cast<float>(heading);
    request.groundAngle.roll = static_cast<float>(roll);
    request.groundAngle.pitch = static_cast<float>(pitch);
    request.cameraMountTiltDeg = static_cast<float>(mountTiltDeg);

    const GroundIntersectionBoundingBox::CameraOptics optics{
        .diagonalFovDeg = static_cast<float>(diagonalFovDeg),
        .imageWidth = imageWidth,
        .imageHeight = imageHeight,
        .maxGroundDistance = static_cast<float>(maxGroundDistance),
    };

    const auto corners = GroundIntersectionBoundingBox::calculateGroundCorners(request, optics);
    for (size_t i = 0; i < corners.size(); i++) {
        out[2 * i] = corners[i].latitude;
        out[2 * i + 1] = corners[i].longitude;
    }
    return 0;
}
}
