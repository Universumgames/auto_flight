#include "BoustrophedonRoutePlanner.hpp"
#include "geometry_helper.hpp"
#include "route_planner.hpp"

#include <algorithm>

#include <gtest/gtest.h>

#include "route_planner_test_helpers.hpp"

using namespace route_planner_test;

namespace {

constexpr float kShapeSizeMeters = 200;

const std::vector<RouteCornerOption> kCornerOptions = {
    RouteCornerOption::NONE,
    RouteCornerOption::FOUR_POINT_INTERPOLATION,
    RouteCornerOption::BEZIER_QUADRATIC,
};

struct Bounds {
    Coordinate leftMost{}, rightMost{}, topMost{}, bottomMost{};
};

Bounds boundsOf(const std::vector<Coordinate>& shape) {
    Bounds b;
    GeometryHelper::getMostOuterPoints(shape, b.leftMost, b.rightMost, b.topMost, b.bottomMost);
    return b;
}

} // namespace

// ---------------------------------------------------------
// algorithm selection
// ---------------------------------------------------------

TEST(BoustrophedonRoutePlannerTest, implementsBoustrophedon) {
    const BoustrophedonRoutePlanner planner;
    EXPECT_EQ(RouteAlgorithm::BOUSTROPHEDON, planner.getImplementedAlgorithm());
}

TEST(BoustrophedonRoutePlannerTest, supportsBasicAndBoustrophedon) {
    const BoustrophedonRoutePlanner planner;
    EXPECT_TRUE(planner.supportsAlgorithm(RouteAlgorithm::BOUSTROPHEDON));
    EXPECT_TRUE(planner.supportsAlgorithm(RouteAlgorithm::BASIC));
}

// ---------------------------------------------------------
// generateSimpleSweepLines
// ---------------------------------------------------------

TEST(SimpleSweepLinesTest, tooFewShapePointsYieldNoLines) {
    const auto settings = settingsWith(RouteCornerOption::NONE);
    EXPECT_TRUE(BoustrophedonRoutePlanner::generateSimpleSweepLines({}, settings).empty());
    EXPECT_TRUE(BoustrophedonRoutePlanner::generateSimpleSweepLines({kOrigin}, settings).empty());
    EXPECT_TRUE(BoustrophedonRoutePlanner::generateSimpleSweepLines({kOrigin, offsetMeters(100, 100)}, settings).
        empty());
}

TEST(SimpleSweepLinesTest, linesAreHorizontalAndSpanTheBoundingBox) {
    const auto shape = rectangle(kShapeSizeMeters, kShapeSizeMeters);
    const auto bounds = boundsOf(shape);

    const auto lines = BoustrophedonRoutePlanner::generateSimpleSweepLines(shape, settingsWith(RouteCornerOption::NONE));

    ASSERT_FALSE(lines.empty());
    for (const auto& [first, second] : lines) {
        EXPECT_FLOAT_EQ(first.latitude, second.latitude);
        EXPECT_FLOAT_EQ(bounds.leftMost.longitude, first.longitude);
        EXPECT_FLOAT_EQ(bounds.rightMost.longitude, second.longitude);
        EXPECT_IN_BETWEEN(first.latitude, bounds.bottomMost.latitude, bounds.topMost.latitude);
    }
}

TEST(SimpleSweepLinesTest, firstLineIsHalfASwathBelowTheTop) {
    constexpr int overlap = 20;
    const auto shape = rectangle(kShapeSizeMeters, kShapeSizeMeters);
    const auto bounds = boundsOf(shape);

    const auto lines = BoustrophedonRoutePlanner::generateSimpleSweepLines(
        shape, settingsWith(RouteCornerOption::NONE, overlap));

    ASSERT_FALSE(lines.empty());
    EXPECT_NEAR(bounds.topMost.latitude - 0.5f * expectedSwathDegrees(overlap), lines.front().first.latitude,
                kDegreeTolerance);
}

TEST(SimpleSweepLinesTest, linesAreOrderedTopToBottomWithinSwathDistance) {
    constexpr int overlap = 20;
    const auto shape = rectangle(kShapeSizeMeters, kShapeSizeMeters);
    const float swath = expectedSwathDegrees(overlap);

    const auto lines = BoustrophedonRoutePlanner::generateSimpleSweepLines(
        shape, settingsWith(RouteCornerOption::NONE, overlap));

    ASSERT_GE(lines.size(), 2u);
    for (size_t i = 1; i < lines.size(); ++i) {
        const float spacing = lines[i - 1].first.latitude - lines[i].first.latitude;
        EXPECT_GT(spacing, 0.0f) << "line " << i;
        // lines further apart than the (overlap reduced) camera footprint leave gaps
        EXPECT_LE(spacing, swath + kDegreeTolerance) << "line " << i;
    }
}

TEST(SimpleSweepLinesTest, lineCountMatchesCameraFootprint) {
    constexpr int overlap = 20;
    const auto shape = rectangle(kShapeSizeMeters, kShapeSizeMeters);
    const auto bounds = boundsOf(shape);
    const float swath = expectedSwathDegrees(overlap);
    const float height = bounds.topMost.latitude - bounds.bottomMost.latitude;

    const auto lines = BoustrophedonRoutePlanner::generateSimpleSweepLines(
        shape, settingsWith(RouteCornerOption::NONE, overlap));

    // 200 m with a 40 m footprint and 20 % overlap (32 m swath) needs ~6 lines, not thousands
    EXPECT_GE(lines.size(), static_cast<size_t>(std::floor(height / swath)) - 1);
    EXPECT_LE(lines.size(), static_cast<size_t>(std::ceil(height / swath)) + 1);
}

TEST(SimpleSweepLinesTest, higherOverlapProducesMoreLines) {
    const auto shape = rectangle(kShapeSizeMeters, kShapeSizeMeters);

    const auto lowOverlap = BoustrophedonRoutePlanner::generateSimpleSweepLines(
        shape, settingsWith(RouteCornerOption::NONE, 0));
    const auto highOverlap = BoustrophedonRoutePlanner::generateSimpleSweepLines(
        shape, settingsWith(RouteCornerOption::NONE, 60));

    ASSERT_FALSE(lowOverlap.empty());
    EXPECT_GT(highOverlap.size(), lowOverlap.size());
}

TEST(SimpleSweepLinesTest, shapeLowerThanOneSwathGetsASingleLine) {
    const auto shape = rectangle(kShapeSizeMeters, 10);

    const auto lines = BoustrophedonRoutePlanner::generateSimpleSweepLines(shape, settingsWith(RouteCornerOption::NONE));

    EXPECT_EQ(2u, lines.size());
}

TEST(SimpleSweepLinesTest, vertexOrderDoesNotMatter) {
    auto shape = rectangle(kShapeSizeMeters, kShapeSizeMeters);
    const auto settings = settingsWith(RouteCornerOption::NONE);
    const auto expected = BoustrophedonRoutePlanner::generateSimpleSweepLines(shape, settings);

    std::ranges::reverse(shape);
    EXPECT_EQ(expected, BoustrophedonRoutePlanner::generateSimpleSweepLines(shape, settings));
}

// ---------------------------------------------------------
// generateContainedSimpleSweepLines
// ---------------------------------------------------------

TEST(ContainedSweepLinesTest, tooFewShapePointsYieldNoLines) {
    EXPECT_TRUE(BoustrophedonRoutePlanner::generateContainedSimpleSweepLines(
        {kOrigin, offsetMeters(10, 10)}, settingsWith(RouteCornerOption::NONE)).empty());
}

TEST(ContainedSweepLinesTest, rectangleKeepsEverySimpleLine) {
    const auto shape = rectangle(kShapeSizeMeters, kShapeSizeMeters);
    const auto settings = settingsWith(RouteCornerOption::NONE);

    const auto simple = BoustrophedonRoutePlanner::generateSimpleSweepLines(shape, settings);
    const auto contained = BoustrophedonRoutePlanner::generateContainedSimpleSweepLines(shape, settings);

    ASSERT_EQ(simple.size(), contained.size());
    for (size_t i = 0; i < simple.size(); ++i) {
        EXPECT_COORD_NEAR(simple[i].first, contained[i].first, kDegreeTolerance);
        EXPECT_COORD_NEAR(simple[i].second, contained[i].second, kDegreeTolerance);
    }
}

TEST(ContainedSweepLinesTest, triangleLinesAreClippedToTheEdges) {
    const auto shape = triangle(kShapeSizeMeters, kShapeSizeMeters);
    const auto bounds = boundsOf(shape);
    const float width = bounds.rightMost.longitude - bounds.leftMost.longitude;
    const float height = bounds.topMost.latitude - bounds.bottomMost.latitude;
    const float centerLongitude = bounds.leftMost.longitude + width / 2;

    const auto lines = BoustrophedonRoutePlanner::generateContainedSimpleSweepLines(
        shape, settingsWith(RouteCornerOption::NONE));

    ASSERT_GE(lines.size(), 2u);
    float lastWidth = 0;
    for (const auto& [left, right] : lines) {
        EXPECT_FLOAT_EQ(left.latitude, right.latitude);
        EXPECT_LT(left.longitude, right.longitude);

        // half width of the triangle shrinks linearly towards the tip
        const float relativeHeight = (left.latitude - bounds.bottomMost.latitude) / height;
        const float expectedHalfWidth = width / 2 * (1 - relativeHeight);
        EXPECT_NEAR(centerLongitude - expectedHalfWidth, left.longitude, kDegreeTolerance);
        EXPECT_NEAR(centerLongitude + expectedHalfWidth, right.longitude, kDegreeTolerance);

        // lines run top to bottom, so they get wider
        EXPECT_GT(right.longitude - left.longitude, lastWidth);
        lastWidth = right.longitude - left.longitude;
    }
}

// ---------------------------------------------------------
// generateSimpleSweepPath
// ---------------------------------------------------------

TEST(SweepPathTest, emptyForDegenerateShape) {
    for (auto corner : kCornerOptions) {
        EXPECT_TRUE(BoustrophedonRoutePlanner::generateSimpleSweepPath({kOrigin}, settingsWith(corner)).empty());
    }
}

TEST(SweepPathTest, sharpCornersAlternateFlightDirection) {
    const auto shape = rectangle(kShapeSizeMeters, kShapeSizeMeters);
    const auto settings = settingsWithoutInset(RouteCornerOption::NONE);
    const auto lines = BoustrophedonRoutePlanner::generateContainedSimpleSweepLines(shape, settings);

    const auto path = BoustrophedonRoutePlanner::generateSimpleSweepPath(shape, settings);

    ASSERT_GE(lines.size(), 2u);
    // both points of every line, in between the line's end is repeated as start of the transit to the next line
    ASSERT_EQ(2 + 3 * lines.size(), path.size());
    for (size_t i = 0; i < lines.size(); ++i) {
        const bool eastbound = i % 2 == 0;
        SCOPED_TRACE("line " + std::to_string(i));
        const auto& lineEnd = eastbound ? lines[i].second : lines[i].first;
        EXPECT_WAYPOINT_EQ(eastbound ? lines[i].first : lines[i].second, WaypointType::SCAN, path[3 * i]);
        EXPECT_WAYPOINT_EQ(lineEnd, WaypointType::SCAN, path[3 * i + 1]);
        EXPECT_WAYPOINT_EQ(lineEnd, WaypointType::TRANSIT, path[3 * i + 2]);
    }
    // the route is closed back onto the first line
    EXPECT_WAYPOINT_EQ(lines.front().first, WaypointType::SCAN, path[path.size() - 2]);
    EXPECT_WAYPOINT_EQ(lines.front().second, WaypointType::SCAN, path.back());
}

class SweepPathCornerTest : public ::testing::TestWithParam<RouteCornerOption> {};

TEST_P(SweepPathCornerTest, startsAtTopLeftAndVisitsEveryLineInOrder) {
    const auto shape = rectangle(kShapeSizeMeters, kShapeSizeMeters);
    const auto settings = settingsWithoutInset(GetParam());
    const auto lines = BoustrophedonRoutePlanner::generateContainedSimpleSweepLines(shape, settings);

    const auto path = BoustrophedonRoutePlanner::generateSimpleSweepPath(shape, settings);

    ASSERT_FALSE(lines.empty());
    ASSERT_FALSE(path.empty());
    EXPECT_WAYPOINT_EQ(lines.front().first, WaypointType::SCAN, path.front());

    // every line must be flown completely, alternating direction
    size_t pathIndex = 0;
    for (size_t i = 0; i < lines.size(); ++i) {
        const bool eastbound = i % 2 == 0;
        for (const auto& expected : {eastbound ? lines[i].first : lines[i].second,
                                     eastbound ? lines[i].second : lines[i].first}) {
            while (pathIndex < path.size() && !(path[pathIndex].coordinate == expected)) {
                EXPECT_EQ(WaypointType::TRANSIT, path[pathIndex].type) << "turn before line " << i;
                ++pathIndex;
            }
            ASSERT_LT(pathIndex, path.size()) << "line " << i << " not flown in expected direction";
            EXPECT_EQ(WaypointType::SCAN, path[pathIndex].type) << "line " << i;
            ++pathIndex;
        }
    }
}

TEST_P(SweepPathCornerTest, latitudeNeverIncreases) {
    const auto shape = rectangle(kShapeSizeMeters, kShapeSizeMeters);

    const auto path = BoustrophedonRoutePlanner::generateSimpleSweepPath(shape, settingsWith(GetParam()));

    ASSERT_GT(path.size(), waypointsPerCorner(GetParam()));
    // the corner closing the route has to go back north
    const size_t sweepEnd = path.size() - waypointsPerCorner(GetParam());
    for (size_t i = 1; i < sweepEnd; ++i) {
        EXPECT_LE(path[i].coordinate.latitude, path[i - 1].coordinate.latitude + kDegreeTolerance) << "at index " << i;
    }
}

TEST_P(SweepPathCornerTest, staysCloseToTheShape) {
    const auto shape = rectangle(kShapeSizeMeters, kShapeSizeMeters);
    const auto bounds = boundsOf(shape);
    // turns may overshoot the shape, but not further than one camera footprint
    const float margin = metersToLongitudeDegree(kFootprintMeters, kOrigin.latitude);

    const auto path = BoustrophedonRoutePlanner::generateSimpleSweepPath(shape, settingsWith(GetParam()));

    ASSERT_FALSE(path.empty());
    for (const auto& point : path) {
        EXPECT_IN_BETWEEN(point.coordinate.longitude, bounds.leftMost.longitude - margin, bounds.rightMost.longitude + margin);
        EXPECT_IN_BETWEEN(point.coordinate.latitude, bounds.bottomMost.latitude, bounds.topMost.latitude);
        EXPECT_FALSE(std::isnan(point.coordinate.longitude));
        EXPECT_FALSE(std::isnan(point.coordinate.latitude));
    }
}

TEST_P(SweepPathCornerTest, worksForTriangle) {
    const auto shape = triangle(kShapeSizeMeters, kShapeSizeMeters);
    const auto settings = settingsWithoutInset(GetParam());
    const auto lines = BoustrophedonRoutePlanner::generateContainedSimpleSweepLines(shape, settings);

    const auto path = BoustrophedonRoutePlanner::generateSimpleSweepPath(shape, settings);

    ASSERT_GT(path.size(), waypointsPerCorner(GetParam()));
    EXPECT_WAYPOINT_EQ(lines.front().first, WaypointType::SCAN, path.front());
    // end of the last line, before the corner closing the route
    EXPECT_WAYPOINT_EQ(lines.size() % 2 == 1 ? lines.back().second : lines.back().first, WaypointType::SCAN,
                       path[path.size() - 1 - waypointsPerCorner(GetParam())]);
    EXPECT_WAYPOINT_EQ(lines.front().second, WaypointType::SCAN, path.back());
}

INSTANTIATE_TEST_SUITE_P(AllCornerOptions, SweepPathCornerTest, ::testing::ValuesIn(kCornerOptions),
                         [](const ::testing::TestParamInfo<RouteCornerOption>& info) {
                             switch (info.param) {
                             case RouteCornerOption::NONE: return std::string("None");
                             case RouteCornerOption::FOUR_POINT_INTERPOLATION: return std::string("FourPoint");
                             case RouteCornerOption::BEZIER_QUADRATIC: return std::string("Bezier");
                             }
                             return std::to_string(static_cast<int>(info.param));
                         });

// ---------------------------------------------------------
// planRoute
// ---------------------------------------------------------

TEST(BoustrophedonPlanRouteTest, matchesSweepPath) {
    BoustrophedonRoutePlanner planner;
    const auto shape = rectangle(kShapeSizeMeters, kShapeSizeMeters);
    for (auto corner : kCornerOptions) {
        const auto settings = settingsWith(corner);
        EXPECT_EQ(BoustrophedonRoutePlanner::generateSimpleSweepPath(shape, settings), planner.planRoute(shape, settings));
    }
}

TEST(BoustrophedonPlanRouteTest, emptyForDegenerateShape) {
    BoustrophedonRoutePlanner planner;
    EXPECT_TRUE(planner.planRoute({kOrigin, offsetMeters(10, 0)}, settingsWith(RouteCornerOption::NONE)).empty());
}

// ---------------------------------------------------------
// RoutePlanner (singleton dispatching to the implementations)
// ---------------------------------------------------------

TEST(RoutePlannerClassTest, singletonReturnsSameInstance) {
    EXPECT_EQ(RoutePlannerClass::getInstancePtr(), &RoutePlannerClass::getInstance());
    EXPECT_EQ(&RoutePlanner, &RoutePlannerClass::getInstance());
}

TEST(RoutePlannerClassTest, plansRouteForEverySupportedAlgorithm) {
    const auto shape = rectangle(kShapeSizeMeters, kShapeSizeMeters);
    for (auto algorithm : {RouteAlgorithm::BOUSTROPHEDON, RouteAlgorithm::BASIC}) {
        const auto settings = settingsWith(RouteCornerOption::NONE, 20, algorithm);

        const auto route = RoutePlanner.planRoute(shape, settings);

        EXPECT_TRUE(route.isInitialized());
        EXPECT_EQ(settings, route.getSettings());
        const auto path = BoustrophedonRoutePlanner::generateSimpleSweepPath(shape, settings);
        EXPECT_EQ(path, route.getRoute());
        EXPECT_EQ(settings, route.getMetadata().settings);
        EXPECT_EQ(path.size(), route.getMetadata().entireSize);
        EXPECT_EQ(RouteType::ENTIRE, route.getMetadata().routeType);
        EXPECT_NE(0u, route.getMetadata().hash);
    }
}

TEST(RoutePlannerClassTest, routeLengthCoversAllLines) {
    const auto shape = rectangle(kShapeSizeMeters, kShapeSizeMeters);
    const auto settings = settingsWith(RouteCornerOption::NONE);
    const auto lineCount = BoustrophedonRoutePlanner::generateContainedSimpleSweepLines(shape, settings).size();

    const auto route = RoutePlanner.planRoute(shape, settings);

    // at least every line flown across the full width
    EXPECT_GE(route.getMetadata().length, static_cast<float>(lineCount) * kShapeSizeMeters * 0.99f);
}

TEST(RoutePlannerClassTest, degenerateShapeYieldsUninitializedRoute) {
    const auto route = RoutePlanner.planRoute({kOrigin}, settingsWith(RouteCornerOption::NONE));
    EXPECT_FALSE(route.isInitialized());
}
