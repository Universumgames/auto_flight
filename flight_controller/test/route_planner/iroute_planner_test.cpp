#include "IRoutePlanner.hpp"

#include <gtest/gtest.h>

#include "route_planner_test_helpers.hpp"

using namespace route_planner_test;

// ---------------------------------------------------------
// Bezier curves
// ---------------------------------------------------------

TEST(BezierCurveTest, cubicContainsBothEndpointsAndNumPointsPlusOneSamples) {
    const Coordinate p0{.longitude = 0, .latitude = 0};
    const Coordinate p1{.longitude = 0, .latitude = 1};
    const Coordinate p2{.longitude = 1, .latitude = 1};
    const Coordinate p3{.longitude = 1, .latitude = 0};

    const auto curve = IRoutePlanner::calculateCubicBezierCurve(p0, p1, p2, p3, 8);

    ASSERT_EQ(9u, curve.size());
    EXPECT_COORD_EQ(p0, curve.front());
    EXPECT_COORD_EQ(p3, curve.back());
}

TEST(BezierCurveTest, cubicMidpointMatchesFormula) {
    const Coordinate p0{.longitude = 0, .latitude = 0};
    const Coordinate p1{.longitude = 0, .latitude = 1};
    const Coordinate p2{.longitude = 1, .latitude = 1};
    const Coordinate p3{.longitude = 1, .latitude = 0};

    const auto curve = IRoutePlanner::calculateCubicBezierCurve(p0, p1, p2, p3, 2);

    ASSERT_EQ(3u, curve.size());
    // B(0.5) = (p0 + 3 p1 + 3 p2 + p3) / 8
    EXPECT_COORD_NEAR((Coordinate{.longitude = 0.5f, .latitude = 0.75f}), curve[1], 1e-6);
}

TEST(BezierCurveTest, cubicWithCollinearControlPointsStaysOnLine) {
    const Coordinate p0{.longitude = 0, .latitude = 2};
    const Coordinate p1{.longitude = 1, .latitude = 2};
    const Coordinate p2{.longitude = 2, .latitude = 2};
    const Coordinate p3{.longitude = 3, .latitude = 2};

    const auto curve = IRoutePlanner::calculateCubicBezierCurve(p0, p1, p2, p3, 10);

    float lastLongitude = -1;
    for (const auto& point : curve) {
        EXPECT_FLOAT_EQ(2.0f, point.latitude);
        EXPECT_GT(point.longitude, lastLongitude);
        lastLongitude = point.longitude;
    }
}

TEST(BezierCurveTest, quadraticContainsBothEndpointsAndMidpointMatchesFormula) {
    const Coordinate p0{.longitude = 0, .latitude = 0};
    const Coordinate p1{.longitude = 1, .latitude = 2};
    const Coordinate p2{.longitude = 2, .latitude = 0};

    const auto curve = IRoutePlanner::calculateQuadraticBezierCurve(p0, p1, p2, 4);

    ASSERT_EQ(5u, curve.size());
    EXPECT_COORD_EQ(p0, curve.front());
    EXPECT_COORD_EQ(p2, curve.back());
    // B(0.5) = (p0 + 2 p1 + p2) / 4
    EXPECT_COORD_NEAR((Coordinate{.longitude = 1.0f, .latitude = 1.0f}), curve[2], 1e-6);
}

// ---------------------------------------------------------
// calculateIntermediatePoints
// ---------------------------------------------------------

TEST(IntermediatePointsTest, shortSegmentsAreKeptUnchanged) {
    const std::vector<Coordinate> raw = {offsetMeters(0, 0), offsetMeters(10, 0), offsetMeters(10, 10)};

    const auto path = IRoutePlanner::calculateIntermediatePoints(raw, 50);

    ASSERT_EQ(raw.size(), path.size());
    for (size_t i = 0; i < raw.size(); ++i) {
        EXPECT_COORD_EQ(raw[i], path[i]);
    }
}

TEST(IntermediatePointsTest, longSegmentIsSplitIntoEqualParts) {
    const Coordinate start = offsetMeters(0, 0);
    const Coordinate end = offsetMeters(0, 100);

    const auto path = IRoutePlanner::calculateIntermediatePoints({start, end}, 30);

    // ceil(100 / 30) = 4 parts -> start, 3 intermediate points, end
    ASSERT_EQ(5u, path.size());
    EXPECT_COORD_EQ(start, path.front());
    EXPECT_COORD_EQ(end, path.back());
    for (size_t i = 1; i < path.size(); ++i) {
        EXPECT_NEAR(25.0f, distanceInMeters(path[i - 1], path[i]), 0.5f);
    }
}

TEST(IntermediatePointsTest, noGapExceedsMaxDistanceAndOriginalPointsAreKept) {
    const std::vector<Coordinate> raw = {
        offsetMeters(0, 0), offsetMeters(250, 0), offsetMeters(250, 30), offsetMeters(0, 30), offsetMeters(0, 400)
    };
    constexpr float maxDistance = 20;

    const auto path = IRoutePlanner::calculateIntermediatePoints(raw, maxDistance);

    for (size_t i = 1; i < path.size(); ++i) {
        EXPECT_LE(distanceInMeters(path[i - 1], path[i]), maxDistance + 0.5f) << "at index " << i;
    }

    // all original points must still appear, in order
    size_t rawIndex = 0;
    for (const auto& point : path) {
        if (rawIndex < raw.size() && point == raw[rawIndex]) ++rawIndex;
    }
    EXPECT_EQ(raw.size(), rawIndex);
}

// ---------------------------------------------------------
// generateFourPointCorner
// ---------------------------------------------------------

TEST(FourPointCornerTest, appendsTwoIntermediatePointsAndTheNextLine) {
    const Line lastLine = {{.longitude = 0, .latitude = 10}, {.longitude = 10, .latitude = 10}};
    const Line nextLine = {{.longitude = 10, .latitude = 8}, {.longitude = 0, .latitude = 8}};
    std::vector<Waypoint> path = {{lastLine.first, WaypointType::SCAN}};
    const auto settings = settingsWith(RouteCornerOption::FOUR_POINT_INTERPOLATION);

    IRoutePlanner::generateFourPointCorner(lastLine, nextLine, 2.0f, path, settings); // overshoot = distance between the lanes

    ASSERT_EQ(5u, path.size());
    EXPECT_WAYPOINT_EQ(nextLine.first, WaypointType::SCAN, path[3]);
    EXPECT_WAYPOINT_EQ(nextLine.second, WaypointType::SCAN, path[4]);

    EXPECT_EQ(WaypointType::TRANSIT, path[1].type);
    EXPECT_EQ(WaypointType::TRANSIT, path[2].type);

    // intermediate points lie between both lines and descend towards the next line
    EXPECT_IN_BETWEEN(path[1].coordinate.latitude, nextLine.first.latitude, lastLine.second.latitude);
    EXPECT_IN_BETWEEN(path[2].coordinate.latitude, nextLine.first.latitude, lastLine.second.latitude);
    EXPECT_GT(path[1].coordinate.latitude, path[2].coordinate.latitude);
}

TEST(FourPointCornerTest, intermediatePointsOvershootOutwardsBetweenLanes) {
    // staggered line ends: the next line starts further east than the last one ends
    const Line lastLine = {{.longitude = 9, .latitude = 10}, {.longitude = 10, .latitude = 10}};
    const Line nextLine = {{.longitude = 11, .latitude = 8}, {.longitude = 0, .latitude = 8}};
    std::vector<Waypoint> path;
    const auto settings = settingsWith(RouteCornerOption::FOUR_POINT_INTERPOLATION);

    IRoutePlanner::generateFourPointCorner(lastLine, nextLine, std::sqrt(5.0f), path, settings); // overshoot = distance between the line ends

    ASSERT_EQ(4u, path.size());
    // the turn swings out beyond both line ends (room to turn), like the bezier corner
    EXPECT_GT(path[0].coordinate.longitude, 11.0f);
    EXPECT_GT(path[1].coordinate.longitude, 11.0f);
    // ... while staying between the two lanes
    EXPECT_IN_BETWEEN(path[0].coordinate.latitude, 8.0f, 10.0f);
    EXPECT_IN_BETWEEN(path[1].coordinate.latitude, 8.0f, 10.0f);
}

// ---------------------------------------------------------
// generateBezierCorner
// ---------------------------------------------------------

// The geometry checks below use the fixed overshoot for both control points; scaling the
// entry control point by the line distance (considerPointDistance) is covered via the planners.
static RouteSettings fixedOvershootSettings() {
    RouteSettings settings;
    settings.considerPointDistance = false;
    return settings;
}

TEST(BezierCornerTest, appendsCurvePointsAndTheNextLine) {
    const Line lastLine = {{.longitude = 0, .latitude = 10}, {.longitude = 10, .latitude = 10}};
    const Line nextLine = {{.longitude = 10, .latitude = 8}, {.longitude = 0, .latitude = 8}};
    std::vector<Waypoint> path = {{lastLine.first, WaypointType::SCAN}, {lastLine.second, WaypointType::SCAN}};

    IRoutePlanner::generateBezierCorner(lastLine, nextLine, 1.0f, 6, path, fixedOvershootSettings());

    // the curve start (end of last line) is not duplicated
    // 5 turn points + both points of the next line
    ASSERT_EQ(2u + 5u + 2u, path.size());
    EXPECT_FALSE(path[2].coordinate == lastLine.second);
    for (size_t i = 2; i < 7; ++i) {
        EXPECT_EQ(WaypointType::TRANSIT, path[i].type) << "at index " << i;
    }
    EXPECT_WAYPOINT_EQ(nextLine.first, WaypointType::SCAN, path[7]);
    EXPECT_WAYPOINT_EQ(nextLine.second, WaypointType::SCAN, path[8]);
}

TEST(CornerTest, usesTheGivenWaypointTypes) {
    const Line lastLine = {{.longitude = 0, .latitude = 10}, {.longitude = 10, .latitude = 10}};
    const Line nextLine = {{.longitude = 10, .latitude = 8}, {.longitude = 0, .latitude = 8}};
    std::vector<Waypoint> fourPoint, bezier;

    IRoutePlanner::generateFourPointCorner(lastLine, nextLine, 2.0f, fourPoint, RouteSettings{}, WaypointType::TAKEOFF,
                                           WaypointType::LANDING);
    IRoutePlanner::generateBezierCorner(lastLine, nextLine, 1.0f, 3, bezier, fixedOvershootSettings(),
                                        WaypointType::TAKEOFF, WaypointType::LANDING);

    for (const auto& path : {fourPoint, bezier}) {
        ASSERT_EQ(4u, path.size()); // 2 turn points + both points of the next line
        EXPECT_EQ(WaypointType::TAKEOFF, path[0].type);
        EXPECT_EQ(WaypointType::TAKEOFF, path[1].type);
        EXPECT_EQ(WaypointType::LANDING, path[2].type);
        EXPECT_EQ(WaypointType::LANDING, path[3].type);
    }
}

TEST(BezierCornerTest, eastboundTurnOvershootsToTheEast) {
    const Line lastLine = {{.longitude = 0, .latitude = 10}, {.longitude = 10, .latitude = 10}};
    const Line nextLine = {{.longitude = 10, .latitude = 8}, {.longitude = 0, .latitude = 8}};
    std::vector<Waypoint> path;

    IRoutePlanner::generateBezierCorner(lastLine, nextLine, 1.0f, 10, path, fixedOvershootSettings());
    path.pop_back(); // only check the turn, not the end of the next line

    // control points extend the lines beyond their ends, so the turn bulges outwards
    for (const auto& point : path) {
        EXPECT_GE(point.coordinate.longitude, 10.0f - 1e-5f);
        EXPECT_IN_BETWEEN(point.coordinate.latitude, 8.0f - 1e-5f, 10.0f + 1e-5f);
    }
    EXPECT_GT(path[path.size() / 2].coordinate.longitude, 10.5f);
}

TEST(BezierCornerTest, westboundTurnOvershootsToTheWest) {
    const Line lastLine = {{.longitude = 10, .latitude = 8}, {.longitude = 0, .latitude = 8}};
    const Line nextLine = {{.longitude = 0, .latitude = 6}, {.longitude = 10, .latitude = 6}};
    std::vector<Waypoint> path;

    IRoutePlanner::generateBezierCorner(lastLine, nextLine, 1.0f, 10, path, fixedOvershootSettings());
    path.pop_back(); // only check the turn, not the end of the next line

    for (const auto& point : path) {
        EXPECT_LE(point.coordinate.longitude, 0.0f + 1e-5f);
        EXPECT_IN_BETWEEN(point.coordinate.latitude, 6.0f - 1e-5f, 8.0f + 1e-5f);
    }
    EXPECT_LT(path[path.size() / 2].coordinate.longitude, -0.5f);
}

TEST(BezierCornerTest, degenerateLinesDoNotProduceNan) {
    const Line lastLine = {{.longitude = 5, .latitude = 10}, {.longitude = 5, .latitude = 10}};
    const Line nextLine = {{.longitude = 5, .latitude = 8}, {.longitude = 5, .latitude = 8}};
    std::vector<Waypoint> path;

    IRoutePlanner::generateBezierCorner(lastLine, nextLine, 1.0f, 4, path, fixedOvershootSettings());

    ASSERT_EQ(5u, path.size()); // 4 curve points + the end of the next line
    for (const auto& point : path) {
        EXPECT_FALSE(std::isnan(point.coordinate.longitude));
        EXPECT_FALSE(std::isnan(point.coordinate.latitude));
    }
    EXPECT_WAYPOINT_EQ(nextLine.first, WaypointType::SCAN, path.back());
}

// ---------------------------------------------------------
// mergeLineSegments
// ---------------------------------------------------------

namespace {
// three lines, already oriented in flight direction (alternating east / west)
const std::vector<Line> kOrientedLines = {
    {{.longitude = 0, .latitude = 10}, {.longitude = 10, .latitude = 10}},
    {{.longitude = 10, .latitude = 8}, {.longitude = 0, .latitude = 8}},
    {{.longitude = 0, .latitude = 6}, {.longitude = 10, .latitude = 6}},
};

/** Every line endpoint must appear in the path in flight order as SCAN, everything else is TRANSIT. */
void expectContainsLinesInOrder(const std::vector<Line>& lines, const std::vector<Waypoint>& path) {
    size_t pathIndex = 0;
    for (const auto& [first, second] : lines) {
        for (const auto& expected : {first, second}) {
            while (pathIndex < path.size() && !(path[pathIndex].coordinate == expected)) {
                EXPECT_EQ(WaypointType::TRANSIT, path[pathIndex].type) << "at index " << pathIndex;
                ++pathIndex;
            }
            ASSERT_LT(pathIndex, path.size()) << "missing (" << expected.longitude << ", " << expected.latitude << ")";
            EXPECT_EQ(WaypointType::SCAN, path[pathIndex].type) << "at index " << pathIndex;
            ++pathIndex;
        }
    }
}
} // namespace

TEST(MergeLineSegmentsTest, emptyInputYieldsEmptyPath) {
    for (auto corner : {RouteCornerOption::NONE, RouteCornerOption::FOUR_POINT_INTERPOLATION,
                        RouteCornerOption::BEZIER_QUADRATIC}) {
        EXPECT_TRUE(IRoutePlanner::mergeLineSegments({}, settingsWithoutInset(corner)).empty());
    }
}

TEST(MergeLineSegmentsTest, singleLineIsReturnedAsIs) {
    for (auto corner : {RouteCornerOption::NONE, RouteCornerOption::FOUR_POINT_INTERPOLATION,
                        RouteCornerOption::BEZIER_QUADRATIC}) {
        const auto path = IRoutePlanner::mergeLineSegments({kOrientedLines[0]}, settingsWithoutInset(corner));
        ASSERT_EQ(2u, path.size());
        EXPECT_WAYPOINT_EQ(kOrientedLines[0].first, WaypointType::SCAN, path[0]);
        EXPECT_WAYPOINT_EQ(kOrientedLines[0].second, WaypointType::SCAN, path[1]);
    }
}

TEST(MergeLineSegmentsTest, noCornerOptionMarksTransitBetweenLines) {
    const auto path = IRoutePlanner::mergeLineSegments(kOrientedLines, settingsWithoutInset(RouteCornerOption::NONE));

    // both points of every line, in between the line's end is repeated as start of the transit to the next line
    ASSERT_EQ(3 * kOrientedLines.size() - 1, path.size());
    for (size_t i = 0; i < kOrientedLines.size(); ++i) {
        SCOPED_TRACE("line " + std::to_string(i));
        EXPECT_WAYPOINT_EQ(kOrientedLines[i].first, WaypointType::SCAN, path[3 * i]);
        EXPECT_WAYPOINT_EQ(kOrientedLines[i].second, WaypointType::SCAN, path[3 * i + 1]);
        if (i + 1 < kOrientedLines.size()) {
            EXPECT_WAYPOINT_EQ(kOrientedLines[i].second, WaypointType::TRANSIT, path[3 * i + 2]);
        }
    }
    // the route is not closed, returning to the start is done by generateConnectToStart
    EXPECT_WAYPOINT_EQ(kOrientedLines.back().second, WaypointType::SCAN, path.back());
}

TEST(MergeLineSegmentsTest, fourPointCornerAddsTwoPointsPerTurn) {
    const auto path = IRoutePlanner::mergeLineSegments(kOrientedLines,
                                                       settingsWithoutInset(RouteCornerOption::FOUR_POINT_INTERPOLATION));

    // one corner between every two lines
    ASSERT_EQ(2 + 4 * (kOrientedLines.size() - 1), path.size());
    expectContainsLinesInOrder(kOrientedLines, path);
}

TEST(MergeLineSegmentsTest, bezierCornerAddsCurvePointsPerTurn) {
    const auto path = IRoutePlanner::mergeLineSegments(kOrientedLines,
                                                       settingsWithoutInset(RouteCornerOption::BEZIER_QUADRATIC));

    // per turn: 4 turn points + both points of the next line
    ASSERT_EQ(2 + 6 * (kOrientedLines.size() - 1), path.size());
    expectContainsLinesInOrder(kOrientedLines, path);
}

TEST(MergeLineSegmentsTest, latitudeNeverIncreasesForSouthwardSweep) {
    for (auto corner : {RouteCornerOption::NONE, RouteCornerOption::FOUR_POINT_INTERPOLATION,
                        RouteCornerOption::BEZIER_QUADRATIC}) {
        const auto path = IRoutePlanner::mergeLineSegments(kOrientedLines, settingsWithoutInset(corner));
        for (size_t i = 1; i < path.size(); ++i) {
            EXPECT_LE(path[i].coordinate.latitude, path[i - 1].coordinate.latitude + 1e-5f)
                << "corner option " << static_cast<int>(corner) << " at index " << i;
        }
    }
}

namespace {
/** Lanes of the given length, 32 m apart, in alternating direction. Near 0/0 for float precision. */
std::vector<Line> parallelLanes(size_t count, float lengthMeters) {
    std::vector<Line> lanes;
    for (size_t i = 0; i < count; ++i) {
        const float latitude = -metersToLatitudeDegree(32.0f * static_cast<float>(i));
        const Coordinate west{.longitude = 0, .latitude = latitude};
        const Coordinate east{.longitude = metersToLatitudeDegree(lengthMeters), .latitude = latitude};
        lanes.push_back(i % 2 == 0 ? Line{west, east} : Line{east, west});
    }
    return lanes;
}
} // namespace

TEST(InsetRouteTest, everyLineEndIsInsetByTheSameAmount) {
    constexpr float tolerance = 1e-7f; // ~1 cm
    const float expectedInset = std::pow(metersToLatitudeDegree(32), 1.1f) * 1.1f;

    // with 4 and 5 lanes the route ends on either side of the area
    for (const size_t count : {4u, 5u}) {
        const auto lanes = parallelLanes(count, 300);
        const auto path = IRoutePlanner::mergeLineSegments(lanes, settingsWith(RouteCornerOption::NONE));

        ASSERT_EQ(3 * count - 1, path.size());
        for (size_t i = 0; i < count; ++i) {
            SCOPED_TRACE("line " + std::to_string(i) + " of " + std::to_string(count));
            const float inset = i % 2 == 0 ? expectedInset : -expectedInset;
            const auto& start = path[3 * i].coordinate;
            const auto& end = path[3 * i + 1].coordinate;
            EXPECT_NEAR(lanes[i].first.longitude + inset, start.longitude, tolerance);
            EXPECT_NEAR(lanes[i].second.longitude - inset, end.longitude, tolerance);
            EXPECT_FLOAT_EQ(lanes[i].first.latitude, start.latitude);
            EXPECT_FLOAT_EQ(lanes[i].second.latitude, end.latitude);
        }
    }
}

TEST(InsetRouteTest, shortLinesKeepTheirDirection) {
    // shorter than both insets together
    const auto lanes = parallelLanes(4, 20);
    const auto path = IRoutePlanner::mergeLineSegments(lanes, settingsWith(RouteCornerOption::NONE));

    ASSERT_EQ(3 * lanes.size() - 1, path.size());
    for (size_t i = 0; i < lanes.size(); ++i) {
        const float flown = path[3 * i + 1].coordinate.longitude - path[3 * i].coordinate.longitude;
        EXPECT_GT(i % 2 == 0 ? flown : -flown, 0.0f) << "line " << i;
    }
}

TEST(InsetRouteTest, onlyZeroLengthLinesYieldEmptyPath) {
    const std::vector<Line> lines = {{kOrigin, kOrigin}};
    EXPECT_TRUE(IRoutePlanner::mergeLineSegments(lines, settingsWith(RouteCornerOption::NONE)).empty());
}

// ---------------------------------------------------------
// generateConnectToStart
// ---------------------------------------------------------

TEST(ConnectToStartTest, noneAddsNothing) {
    auto settings = settingsWithoutInset(RouteCornerOption::NONE);
    settings.returnToStart = RouteReturnToStart::NONE;
    EXPECT_TRUE(IRoutePlanner::generateConnectToStart({}, settings, {}, kOrientedLines.front(), kOrientedLines.back())
                    .empty());
}

TEST(ConnectToStartTest, straightTurnsFromTheLastLineOntoTheFirstOne) {
    for (auto corner : {RouteCornerOption::NONE, RouteCornerOption::FOUR_POINT_INTERPOLATION,
                        RouteCornerOption::BEZIER_QUADRATIC}) {
        SCOPED_TRACE("corner option " + std::to_string(static_cast<int>(corner)));
        auto settings = settingsWithoutInset(corner);
        settings.returnToStart = RouteReturnToStart::STRAIGHT;

        const auto path = IRoutePlanner::generateConnectToStart({}, settings, {}, kOrientedLines.front(),
                                                                kOrientedLines.back());

        ASSERT_EQ(waypointsPerCorner(corner), path.size());
        EXPECT_WAYPOINT_EQ(kOrientedLines.front().first, WaypointType::SCAN, path[path.size() - 2]);
        EXPECT_WAYPOINT_EQ(kOrientedLines.front().second, WaypointType::SCAN, path.back());
    }
}
