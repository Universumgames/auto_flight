#pragma once
// Shared helpers for the route_planner tests (header only, not picked up by the test glob)

#include <cmath>
#include <ostream>
#include <utility>
#include <vector>

#include <gtest/gtest.h>

#include "geo_helper.hpp"
#include "types.hpp"

// readable gtest failure messages, found via ADL
inline void PrintTo(const Waypoint& waypoint, std::ostream* os) {
    *os << nlohmann::json(waypoint).dump();
}

namespace route_planner_test {

using Line = std::pair<Coordinate, Coordinate>;

// Float coordinates around lat 50 have a resolution of roughly 4e-6 degrees (~0.4 m)
inline constexpr float kDegreeTolerance = 1e-5f;

// Camera footprint the planner assumes, see BoustrophedonRoutePlanner::generateSimpleSweepLines
inline constexpr float kFootprintMeters = 40.0f;

inline const Coordinate kOrigin{.longitude = 8.0f, .latitude = 50.0f};

inline float metersToLongitudeDegree(float meters, float atLatitude) {
    return meters / (111320.0f * std::cos(atLatitude * static_cast<float>(M_PI) / 180.0f));
}

/** Coordinate offset from kOrigin by the given amount of meters to the east / north. */
inline Coordinate offsetMeters(float east, float north, const Coordinate& origin = kOrigin) {
    return {
        .longitude = origin.longitude + metersToLongitudeDegree(east, origin.latitude),
        .latitude = origin.latitude + metersToLatitudeDegree(north)
    };
}

/** Axis aligned rectangle with its south-west corner at kOrigin, counter clockwise. */
inline std::vector<Coordinate> rectangle(float widthMeters, float heightMeters) {
    return {
        offsetMeters(0, 0),
        offsetMeters(widthMeters, 0),
        offsetMeters(widthMeters, heightMeters),
        offsetMeters(0, heightMeters),
    };
}

/** Triangle with a flat bottom edge and the tip at the top center. */
inline std::vector<Coordinate> triangle(float widthMeters, float heightMeters) {
    return {
        offsetMeters(0, 0),
        offsetMeters(widthMeters, 0),
        offsetMeters(widthMeters / 2, heightMeters),
    };
}

/** Expected distance between two sweep lines in latitude degrees for the given overlap. */
inline float expectedSwathDegrees(int overlapPercentage) {
    return metersToLatitudeDegree(kFootprintMeters) * (1.0f - static_cast<float>(overlapPercentage) / 100.0f);
}

inline RouteSettings settingsWith(RouteCornerOption corner, int overlap = 20,
                                  RouteAlgorithm algorithm = RouteAlgorithm::BOUSTROPHEDON) {
    RouteSettings settings;
    settings.routeAlgorithm = algorithm;
    settings.overlapPercentage = overlap;
    settings.cornerOption = corner;
    return settings;
}

/** Same as settingsWith, but the lines keep their original end points. */
inline RouteSettings settingsWithoutInset(RouteCornerOption corner) {
    auto settings = settingsWith(corner);
    settings.insetRouteForCorners = false;
    return settings;
}

/**
 * Number of waypoints a corner adds, including both points of the line it leads to.
 * Routes are closed: one more corner leads from the last line back onto the first one.
 */
inline size_t waypointsPerCorner(RouteCornerOption corner) {
    switch (corner) {
    case RouteCornerOption::FOUR_POINT_INTERPOLATION: return 4; // 2 turn points
    case RouteCornerOption::BEZIER_QUADRATIC: return 6; // 4 turn points
    case RouteCornerOption::NONE: break;
    }
    return 3; // repeated end of the previous line
}

inline bool isNan(const Coordinate& c) {
    return std::isnan(c.longitude) && std::isnan(c.latitude);
}

} // namespace route_planner_test

#define EXPECT_WAYPOINT_EQ(expectedCoordinate, expectedType, actual) \
    do { \
        EXPECT_COORD_EQ(expectedCoordinate, (actual).coordinate); \
        EXPECT_EQ(expectedType, (actual).type); \
    } while (0)

#define EXPECT_COORD_EQ(expected, actual) \
    do { \
        EXPECT_FLOAT_EQ((expected).longitude, (actual).longitude); \
        EXPECT_FLOAT_EQ((expected).latitude, (actual).latitude); \
    } while (0)

#define EXPECT_COORD_NEAR(expected, actual, tolerance) \
    do { \
        EXPECT_NEAR((expected).longitude, (actual).longitude, tolerance); \
        EXPECT_NEAR((expected).latitude, (actual).latitude, tolerance); \
    } while (0)

#define EXPECT_IN_BETWEEN(actual, lower, higher) \
    do { \
        EXPECT_LE(lower, actual); \
        EXPECT_GE(higher, actual); \
    } while (0)
