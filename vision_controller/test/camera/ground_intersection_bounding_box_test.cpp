// Static tests for GroundIntersectionBoundingBox::calculateGroundCorners.
//
// Expected values are derived by hand (simple trigonometry for one rotation at a time), not by
// re-running the same quaternion chain, so a sign or order mistake in the implementation shows up.
// Most tests place the plane at lat/lon 0/0: Coordinate stores floats, which only resolve ~0.5 m
// at real-world coordinates like 50°N, but are very precise close to zero.
// To look at a configuration in 3D use test/visualization/visualize_ground_intersection.py.

#include "GroundIntersectionBoundingBox.hpp"

#include <array>
#include <cmath>
#include <numbers>

#include <gtest/gtest.h>

using GroundIntersectionBoundingBox::CameraOptics;
using GroundIntersectionBoundingBox::calculateGroundCorners;

namespace {

constexpr double EARTH_RADIUS_M = 6371000.0;
constexpr double DEG = std::numbers::pi / 180.0;
// 1 cm, float math inside the implementation
constexpr double TOLERANCE_M = 0.01;

enum Corner { TOP_LEFT = 0, TOP_RIGHT = 1, BOTTOM_RIGHT = 2, BOTTOM_LEFT = 3 };

struct NorthEast {
    double north;
    double east;
};

CameraCommunication::ScanRequest makeRequest(float height, float heading = 0, float roll = 0, float pitch = 0,
                                             float latitude = 0, float longitude = 0) {
    CameraCommunication::ScanRequest request{};
    request.position.latitude = latitude;
    request.position.longitude = longitude;
    request.heightAboveGround = height;
    request.heading = heading;
    request.groundAngle.roll = roll;
    request.groundAngle.pitch = pitch;
    return request;
}

/// Copy of request with the camera mount tilted forward by tilt degrees
CameraCommunication::ScanRequest withTilt(CameraCommunication::ScanRequest request, float tilt) {
    request.cameraMountTiltDeg = tilt;
    return request;
}

CameraOptics makeOptics(float fov = 90, float maxDistance = 1000, int width = 640, int height = 480) {
    return {.diagonalFovDeg = fov, .imageWidth = width, .imageHeight = height, .maxGroundDistance = maxDistance};
}

/// Corners as metres north/east of the request position (inverse of the flat-earth offset)
std::array<NorthEast, 4> cornersInMeters(const CameraCommunication::ScanRequest& request,
                                         const CameraOptics& optics) {
    const auto corners = calculateGroundCorners(request, optics);
    const double lat0 = request.position.latitude;
    const double lon0 = request.position.longitude;
    std::array<NorthEast, 4> result{};
    for (size_t i = 0; i < corners.size(); i++) {
        result[i].north = (corners[i].latitude - lat0) * DEG * EARTH_RADIUS_M;
        result[i].east = (corners[i].longitude - lon0) * DEG * EARTH_RADIUS_M * std::cos(lat0 * DEG);
    }
    return result;
}

/// Image corner slopes (forward, right) per metre down, split of the diagonal FOV by aspect ratio
std::array<std::array<double, 2>, 4> cornerSlopes(double fovDeg, double width, double height) {
    const double tanHalfDiagonal = std::tan(fovDeg * DEG / 2);
    const double diagonal = std::hypot(width, height);
    const double h = tanHalfDiagonal * width / diagonal;
    const double v = tanHalfDiagonal * height / diagonal;
    return {{{+v, -h}, {+v, +h}, {-v, +h}, {-v, -h}}};
}

/// Reference for a level plane at heading 0: rotate the ray (f, r, 1) forward by `forwardTilt`
/// around the right axis, intersect with the ground and clamp like the implementation.
NorthEast forwardTiltedHit(double f, double r, double forwardTiltDeg, double height, double maxDistance) {
    const double t = forwardTiltDeg * DEG;
    const double x = f * std::cos(t) + std::sin(t);
    const double y = r;
    const double z = -f * std::sin(t) + std::cos(t);
    if (z > 0) {
        const NorthEast hit{x * height / z, y * height / z};
        if (std::hypot(hit.north, hit.east) <= maxDistance) {
            return hit;
        }
    }
    const double len = std::hypot(x, y);
    return {x * maxDistance / len, y * maxDistance / len};
}

/// Reference for a level plane at heading 0 rolled by `rollDeg` (right wing down +)
NorthEast rolledHit(double f, double r, double rollDeg, double height) {
    const double phi = rollDeg * DEG;
    const double x = f;
    const double y = r * std::cos(phi) - std::sin(phi);
    const double z = r * std::sin(phi) + std::cos(phi);
    return {x * height / z, y * height / z};
}

void expectNear(const NorthEast& actual, const NorthEast& expected, const char* label) {
    EXPECT_NEAR(actual.north, expected.north, TOLERANCE_M) << label << " north";
    EXPECT_NEAR(actual.east, expected.east, TOLERANCE_M) << label << " east";
}

void expectCornersNear(const std::array<NorthEast, 4>& actual, const std::array<NorthEast, 4>& expected) {
    constexpr std::array<const char*, 4> names{"top-left", "top-right", "bottom-right", "bottom-left"};
    for (size_t i = 0; i < 4; i++) {
        expectNear(actual[i], expected[i], names[i]);
    }
}

} // namespace

// ---------------------------------------------------------------------------
// Level plane, camera straight down
// ---------------------------------------------------------------------------

TEST(GroundIntersectionBoundingBox, NadirFootprintIsCenteredRectangleFromDiagonalFov) {
    // 90° diagonal FOV -> tan(45°) = 1, split 4:3 along the 5-unit diagonal -> 0.8 / 0.6 per metre
    const auto corners = cornersInMeters(makeRequest(10), makeOptics(90));
    expectCornersNear(corners, {{{+6, -8}, {+6, +8}, {-6, +8}, {-6, -8}}});
}

TEST(GroundIntersectionBoundingBox, CornerOrderIsTopLeftTopRightBottomRightBottomLeft) {
    const auto c = cornersInMeters(makeRequest(10), makeOptics(60));
    // heading 0: top of image = nose = north, right of image = right wing = east
    EXPECT_GT(c[TOP_LEFT].north, 0);
    EXPECT_LT(c[TOP_LEFT].east, 0);
    EXPECT_GT(c[TOP_RIGHT].north, 0);
    EXPECT_GT(c[TOP_RIGHT].east, 0);
    EXPECT_LT(c[BOTTOM_RIGHT].north, 0);
    EXPECT_GT(c[BOTTOM_RIGHT].east, 0);
    EXPECT_LT(c[BOTTOM_LEFT].north, 0);
    EXPECT_LT(c[BOTTOM_LEFT].east, 0);
}

TEST(GroundIntersectionBoundingBox, PortraitImageSwapsFootprintAspect) {
    const auto corners = cornersInMeters(makeRequest(10), makeOptics(90, 1000, 480, 640));
    expectCornersNear(corners, {{{+8, -6}, {+8, +6}, {-8, +6}, {-8, -6}}});
}

TEST(GroundIntersectionBoundingBox, FootprintScalesLinearlyWithHeight) {
    for (const float height : {1.0f, 5.0f, 25.0f, 120.0f}) {
        SCOPED_TRACE(height);
        const auto corners = cornersInMeters(makeRequest(height), makeOptics(90));
        const double s = height / 10.0;
        expectCornersNear(corners, {{{+6 * s, -8 * s}, {+6 * s, +8 * s}, {-6 * s, +8 * s}, {-6 * s, -8 * s}}});
    }
}

TEST(GroundIntersectionBoundingBox, ZeroHeightCollapsesToPlanePosition) {
    const auto corners = cornersInMeters(makeRequest(0), makeOptics(90));
    expectCornersNear(corners, {{{0, 0}, {0, 0}, {0, 0}, {0, 0}}});
}

// ---------------------------------------------------------------------------
// Heading
// ---------------------------------------------------------------------------

class HeadingTest : public ::testing::TestWithParam<float> {};

TEST_P(HeadingTest, NadirFootprintRotatesClockwiseWithHeading) {
    const double psi = GetParam() * DEG;
    const auto corners = cornersInMeters(makeRequest(10, GetParam()), makeOptics(90));

    // body (forward, right) -> world (north, east), heading clockwise from north
    const std::array<NorthEast, 4> body{{{+6, -8}, {+6, +8}, {-6, +8}, {-6, -8}}};
    std::array<NorthEast, 4> expected{};
    for (size_t i = 0; i < 4; i++) {
        const double f = body[i].north;
        const double r = body[i].east;
        expected[i] = {f * std::cos(psi) - r * std::sin(psi), f * std::sin(psi) + r * std::cos(psi)};
    }
    expectCornersNear(corners, expected);
}

INSTANTIATE_TEST_SUITE_P(GroundIntersectionBoundingBox, HeadingTest,
                         ::testing::Values(0.0f, 37.0f, 90.0f, 180.0f, 270.0f, -45.0f, 359.0f));

TEST(GroundIntersectionBoundingBox, HeadingEastPutsImageTopInTheEast) {
    const auto c = cornersInMeters(makeRequest(10, 90), makeOptics(90));
    // nose east, right wing south: top-left = forward + left = east + north
    expectNear(c[TOP_LEFT], {+8, +6}, "top-left");
    expectNear(c[BOTTOM_RIGHT], {-8, -6}, "bottom-right");
}

// ---------------------------------------------------------------------------
// Mount tilt and pitch
// ---------------------------------------------------------------------------

class ForwardTiltTest : public ::testing::TestWithParam<float> {};

TEST_P(ForwardTiltTest, MountTiltMovesFootprintTowardsTheNose) {
    const float tilt = GetParam();
    const float height = 10;
    const float fov = 60;
    const float maxDistance = 1000;
    const auto corners = cornersInMeters(withTilt(makeRequest(height), tilt), makeOptics(fov, maxDistance));
    const auto slopes = cornerSlopes(fov, 640, 480);

    std::array<NorthEast, 4> expected{};
    for (size_t i = 0; i < 4; i++) {
        expected[i] = forwardTiltedHit(slopes[i][0], slopes[i][1], tilt, height, maxDistance);
    }
    expectCornersNear(corners, expected);
}

TEST_P(ForwardTiltTest, PitchNoseUpEqualsMountTiltForward) {
    const float angle = GetParam();
    const auto byPitch = cornersInMeters(makeRequest(10, 0, 0, angle), makeOptics(60));
    const auto byTilt = cornersInMeters(withTilt(makeRequest(10), angle), makeOptics(60));
    expectCornersNear(byPitch, byTilt);
}

TEST_P(ForwardTiltTest, PitchNoseDownCancelsMountTilt) {
    const float angle = GetParam();
    const auto tiltedAndPitchedDown = cornersInMeters(withTilt(makeRequest(10, 0, 0, -angle), angle), makeOptics(60));
    const auto nadir = cornersInMeters(makeRequest(10), makeOptics(60));
    expectCornersNear(tiltedAndPitchedDown, nadir);
}

INSTANTIATE_TEST_SUITE_P(GroundIntersectionBoundingBox, ForwardTiltTest,
                         ::testing::Values(-20.0f, 0.0f, 10.0f, 30.0f, 45.0f));

TEST(GroundIntersectionBoundingBox, NarrowFovCenterHitsAtHeightTimesTanTilt) {
    // nearly a single ray: the footprint centre lies h * tan(tilt) ahead of the plane
    const auto c = cornersInMeters(withTilt(makeRequest(10), 30), makeOptics(0.01f));
    for (const auto& corner : c) {
        EXPECT_NEAR(corner.north, 10 * std::tan(30 * DEG), 0.01);
        EXPECT_NEAR(corner.east, 0, 0.01);
    }
}

// ---------------------------------------------------------------------------
// Roll
// ---------------------------------------------------------------------------

TEST(GroundIntersectionBoundingBox, RollRightWingDownLooksLeft) {
    const float roll = 20;
    const auto corners = cornersInMeters(makeRequest(10, 0, roll), makeOptics(60));
    const auto slopes = cornerSlopes(60, 640, 480);

    std::array<NorthEast, 4> expected{};
    for (size_t i = 0; i < 4; i++) {
        expected[i] = rolledHit(slopes[i][0], slopes[i][1], roll, 10);
    }
    expectCornersNear(corners, expected);

    // belly faces left (west at heading 0)
    EXPECT_LT(corners[TOP_LEFT].east + corners[TOP_RIGHT].east, 0);
}

TEST(GroundIntersectionBoundingBox, RollAtHeadingEastShiftsFootprintNorth) {
    // flying east, right wing down -> camera looks to the left of the plane = north
    const auto c = cornersInMeters(makeRequest(10, 90, 0), makeOptics(0.01f));
    const auto rolled = cornersInMeters(makeRequest(10, 90, 20), makeOptics(0.01f));
    EXPECT_NEAR(c[TOP_LEFT].north, 0, 0.01);
    EXPECT_NEAR(rolled[TOP_LEFT].north, 10 * std::tan(20 * DEG), 0.01);
    EXPECT_NEAR(rolled[TOP_LEFT].east, 0, 0.01);
}

// ---------------------------------------------------------------------------
// Clamping
// ---------------------------------------------------------------------------

TEST(GroundIntersectionBoundingBox, FarCornersAreClampedToMaxDistance) {
    // 60° tilt + 60° FOV: the top corners hit the ground ~57 m ahead, beyond the 15 m limit
    const float maxDistance = 15;
    const auto corners = cornersInMeters(withTilt(makeRequest(10), 60), makeOptics(60, maxDistance));
    const auto slopes = cornerSlopes(60, 640, 480);

    for (const Corner i : {TOP_LEFT, TOP_RIGHT}) {
        EXPECT_NEAR(std::hypot(corners[i].north, corners[i].east), maxDistance, TOLERANCE_M);
        expectNear(corners[i], forwardTiltedHit(slopes[i][0], slopes[i][1], 60, 10, maxDistance), "clamped");
    }
    for (const Corner i : {BOTTOM_RIGHT, BOTTOM_LEFT}) {
        EXPECT_LT(std::hypot(corners[i].north, corners[i].east), maxDistance);
        expectNear(corners[i], forwardTiltedHit(slopes[i][0], slopes[i][1], 60, 10, maxDistance), "unclamped");
    }
}

TEST(GroundIntersectionBoundingBox, RaysAboveHorizonAreClampedInTheirHorizontalDirection) {
    // 80° tilt + 90° FOV: the top edge looks ~30° above the horizon
    const float maxDistance = 20;
    const auto corners = cornersInMeters(withTilt(makeRequest(10), 80), makeOptics(90, maxDistance));
    const auto slopes = cornerSlopes(90, 640, 480);

    for (const Corner i : {TOP_LEFT, TOP_RIGHT}) {
        EXPECT_NEAR(std::hypot(corners[i].north, corners[i].east), maxDistance, TOLERANCE_M);
        EXPECT_GT(corners[i].north, 0) << "clamped ray still points forward";
        expectNear(corners[i], forwardTiltedHit(slopes[i][0], slopes[i][1], 80, 10, maxDistance), "above horizon");
    }
}

TEST(GroundIntersectionBoundingBox, CameraLookingStraightUpIsClampedNotNan) {
    const auto corners = cornersInMeters(withTilt(makeRequest(10), 180), makeOptics(60, 20));
    for (const auto& corner : corners) {
        EXPECT_FALSE(std::isnan(corner.north));
        EXPECT_FALSE(std::isnan(corner.east));
        EXPECT_LE(std::hypot(corner.north, corner.east), 20 + TOLERANCE_M);
    }
}

// ---------------------------------------------------------------------------
// Lat/lon conversion
// ---------------------------------------------------------------------------

TEST(GroundIntersectionBoundingBox, OffsetsAreConvertedToLatLonAtEquator) {
    // nadir, h = 500 -> top-left is 300 m north, 400 m west
    const auto corners = calculateGroundCorners(makeRequest(500), makeOptics(90));
    const double metersPerDegree = EARTH_RADIUS_M * DEG; // ~111195 m
    EXPECT_NEAR(corners[TOP_LEFT].latitude, 300 / metersPerDegree, 1e-7);
    EXPECT_NEAR(corners[TOP_LEFT].longitude, -400 / metersPerDegree, 1e-7);
}

TEST(GroundIntersectionBoundingBox, LongitudeDegreesGrowWithLatitude) {
    // at 60° a degree of longitude is half as long, so the same 400 m need twice the degrees
    const auto equator = calculateGroundCorners(makeRequest(500, 0, 0, 0, 0, 10), makeOptics(90));
    const auto north = calculateGroundCorners(makeRequest(500, 0, 0, 0, 60, 10), makeOptics(90));

    const double equatorDeltaLon = equator[TOP_LEFT].longitude - 10.0;
    const double northDeltaLon = north[TOP_LEFT].longitude - 10.0;
    EXPECT_NEAR(northDeltaLon / equatorDeltaLon, 2.0, 0.01);

    // latitude delta does not depend on the latitude (float resolution at 60° is ~4e-6°)
    EXPECT_NEAR(north[TOP_LEFT].latitude - 60.0, equator[TOP_LEFT].latitude, 1e-5);
}

TEST(GroundIntersectionBoundingBox, RealWorldPositionKeepsSubMeterAccuracy) {
    const auto request = withTilt(makeRequest(50, 30, 5, -3, 50.1f, 8.6f), 30);
    const auto optics = makeOptics(90, 200);
    const auto atOrigin = cornersInMeters(withTilt(makeRequest(50, 30, 5, -3), 30), optics);
    const auto atRealPosition = cornersInMeters(request, optics);
    // the geometry must not depend on where the plane is, apart from float rounding of lat/lon
    for (size_t i = 0; i < 4; i++) {
        EXPECT_NEAR(atRealPosition[i].north, atOrigin[i].north, 1.0);
        EXPECT_NEAR(atRealPosition[i].east, atOrigin[i].east, 1.0);
    }
}
