#include "GroundIntersectionBoundingBox.hpp"

#include <cmath>
#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>

namespace GroundIntersectionBoundingBox {
    namespace {
        constexpr float EARTH_RADIUS_M = 6371000.0f;
        // rays this close to (or above) the horizon never reach the ground in a meaningful distance
        constexpr float MIN_DOWNWARD_COMPONENT = 1e-6f;

        // axes of the North-East-Down world frame, in the body frame the same axes mean Forward-Right-Down
        constexpr glm::vec3 FORWARD_AXIS{1.0f, 0.0f, 0.0f};
        constexpr glm::vec3 RIGHT_AXIS{0.0f, 1.0f, 0.0f};
        constexpr glm::vec3 DOWN_AXIS{0.0f, 0.0f, 1.0f};

        /**
         * Build the ray through one image corner and turn it into a world direction (x = north, y = east, z = down).
         * All rotations follow the right-hand rule, which matches the aviation conventions:
         * roll around forward (right wing down +), pitch / mount tilt around right (nose up +),
         * heading around down (clockwise from north seen from above +).
         * Mount tilt uses the pitch rotation because it moves a straight-down ray towards the front.
         * @param forwardSlope how far the corner lies towards the nose per meter down (+ = top of image)
         * @param rightSlope how far the corner lies towards the right wing per meter down (+ = right of image)
         * @param request the camera scan request, which contains the plane's orientation, position and the
         *                camera mount tilt
         * @param optics the camera optics
         * @return a unit vector pointing from the camera to the corner in world coordinates
         */
        glm::vec3 cornerRayInWorld(float forwardSlope, float rightSlope,
                                   const CameraCommunication::ScanRequest& request, const CameraOptics& optics) {
            // ray of a camera looking straight down, in the plane's body frame
            const glm::vec3 ray{forwardSlope, rightSlope, 1.0f};

            // the order matters: first how the camera sits in the plane, then how the plane sits in the world
            // (quaternions apply right to left)
            const glm::quat rotation = glm::angleAxis(glm::radians(request.heading), DOWN_AXIS) *
                                       glm::angleAxis(glm::radians(request.groundAngle.pitch), RIGHT_AXIS) *
                                       glm::angleAxis(glm::radians(request.groundAngle.roll), FORWARD_AXIS) *
                                       glm::angleAxis(glm::radians(request.cameraMountTiltDeg), RIGHT_AXIS);
            return rotation * ray;
        }

        /// Follow the ray from the camera down to the ground plane, which lies `height` meters below the camera.
        /// Returns the hit point in meters (x = north, y = east) relative to the point directly below the plane.
        glm::vec2 intersectGround(const glm::vec3& ray, const float height, const float maxDistance) {
            const glm::vec2 horizontal{ray.x, ray.y};

            if (ray.z > MIN_DOWNWARD_COMPONENT) {
                // scale the ray so its down component equals the height -> that point lies on the ground
                const glm::vec2 hit = horizontal * (height / ray.z);
                if (glm::length(hit) <= maxDistance) {
                    return hit;
                }
            }

            // ray hits the ground too far away or not at all: clamp it to maxDistance in its horizontal direction
            const float horizontalLength = glm::length(horizontal);
            if (horizontalLength < MIN_DOWNWARD_COMPONENT) {
                return {0.0f, 0.0f};
            }
            return horizontal * (maxDistance / horizontalLength);
        }

        /// Move a lat/lon coordinate by a few meters (flat-earth approximation, fine for short distances)
        Coordinate offsetCoordinate(const Coordinate& origin, const glm::vec2& offset) {
            // one radian of latitude is EARTH_RADIUS_M meters, longitude circles shrink with cos(latitude)
            const float deltaLatRad = offset.x / EARTH_RADIUS_M;
            const float deltaLonRad = offset.y / (EARTH_RADIUS_M * std::cos(glm::radians(origin.latitude)));

            Coordinate result = origin;
            result.latitude += glm::degrees(deltaLatRad);
            result.longitude += glm::degrees(deltaLonRad);
            return result;
        }
    }

    std::array<Coordinate, 4> calculateGroundCorners(const CameraCommunication::ScanRequest& request,
                                                     const CameraOptics& optics) {
        // split the diagonal FOV into horizontal and vertical parts using the image aspect ratio
        const auto width = static_cast<float>(optics.imageWidth);
        const auto height = static_cast<float>(optics.imageHeight);
        const float diagonal = std::hypot(width, height);
        const float tanHalfDiagonal = std::tan(glm::radians(optics.diagonalFovDeg) / 2.0f);
        const float tanHalfHorizontal = tanHalfDiagonal * width / diagonal;
        const float tanHalfVertical = tanHalfDiagonal * height / diagonal;

        // image corners as (forward, right) slopes, in order: top-left, top-right, bottom-right, bottom-left
        const std::array<std::array<float, 2>, 4> cornerSlopes{{
            {+tanHalfVertical, -tanHalfHorizontal},
            {+tanHalfVertical, +tanHalfHorizontal},
            {-tanHalfVertical, +tanHalfHorizontal},
            {-tanHalfVertical, -tanHalfHorizontal},
        }};

        std::array<Coordinate, 4> corners{};
        for (size_t i = 0; i < corners.size(); i++) {
            const glm::vec3 ray = cornerRayInWorld(cornerSlopes[i][0], cornerSlopes[i][1], request, optics);
            const glm::vec2 offset = intersectGround(ray, request.heightAboveGround, optics.maxGroundDistance);
            corners[i] = offsetCoordinate(request.position, offset);
        }
        return corners;
    }
}
