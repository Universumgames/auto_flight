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
    std::vector<Coordinate> path = {lastLine.first};
    const auto settings = settingsWith(RouteCornerOption::FOUR_POINT_INTERPOLATION);

    IRoutePlanner::generateFourPointCorner(lastLine, nextLine, path,settings);

    ASSERT_EQ(5u, path.size());
    EXPECT_COORD_EQ(nextLine.first, path[3]);
    EXPECT_COORD_EQ(nextLine.second, path[4]);

    // intermediate points lie between both lines and descend towards the next line
    EXPECT_IN_BETWEEN(path[1].latitude, nextLine.first.latitude, lastLine.second.latitude);
    EXPECT_IN_BETWEEN(path[2].latitude, nextLine.first.latitude, lastLine.second.latitude);
    EXPECT_GT(path[1].latitude, path[2].latitude);
}

TEST(FourPointCornerTest, intermediatePointsOvershootOutwardsBetweenLanes) {
    // staggered line ends: the next line starts further east than the last one ends
    const Line lastLine = {{.longitude = 9, .latitude = 10}, {.longitude = 10, .latitude = 10}};
    const Line nextLine = {{.longitude = 11, .latitude = 8}, {.longitude = 0, .latitude = 8}};
    std::vector<Coordinate> path;
    const auto settings = settingsWith(RouteCornerOption::FOUR_POINT_INTERPOLATION);

    IRoutePlanner::generateFourPointCorner(lastLine, nextLine, path, settings);

    ASSERT_EQ(4u, path.size());
    // the turn swings out beyond both line ends (room to turn), like the bezier corner
    EXPECT_GT(path[0].longitude, 11.0f);
    EXPECT_GT(path[1].longitude, 11.0f);
    // ... while staying between the two lanes
    EXPECT_IN_BETWEEN(path[0].latitude, 8.0f, 10.0f);
    EXPECT_IN_BETWEEN(path[1].latitude, 8.0f, 10.0f);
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

TEST(BezierCornerTest, appendsNumPointsEndingAtNextLineStart) {
    const Line lastLine = {{.longitude = 0, .latitude = 10}, {.longitude = 10, .latitude = 10}};
    const Line nextLine = {{.longitude = 10, .latitude = 8}, {.longitude = 0, .latitude = 8}};
    std::vector<Coordinate> path = {lastLine.first, lastLine.second};

    IRoutePlanner::generateBezierCorner(lastLine, nextLine, 1.0f, 6, path, fixedOvershootSettings());

    // the curve start (end of last line) is not duplicated
    ASSERT_EQ(2u + 6u, path.size());
    EXPECT_FALSE(path[2] == lastLine.second);
    EXPECT_COORD_EQ(nextLine.first, path.back());
}

TEST(BezierCornerTest, eastboundTurnOvershootsToTheEast) {
    const Line lastLine = {{.longitude = 0, .latitude = 10}, {.longitude = 10, .latitude = 10}};
    const Line nextLine = {{.longitude = 10, .latitude = 8}, {.longitude = 0, .latitude = 8}};
    std::vector<Coordinate> path;

    IRoutePlanner::generateBezierCorner(lastLine, nextLine, 1.0f, 10, path, fixedOvershootSettings());

    // control points extend the lines beyond their ends, so the turn bulges outwards
    for (const auto& point : path) {
        EXPECT_GE(point.longitude, 10.0f - 1e-5f);
        EXPECT_IN_BETWEEN(point.latitude, 8.0f - 1e-5f, 10.0f + 1e-5f);
    }
    EXPECT_GT(path[path.size() / 2].longitude, 10.5f);
}

TEST(BezierCornerTest, westboundTurnOvershootsToTheWest) {
    const Line lastLine = {{.longitude = 10, .latitude = 8}, {.longitude = 0, .latitude = 8}};
    const Line nextLine = {{.longitude = 0, .latitude = 6}, {.longitude = 10, .latitude = 6}};
    std::vector<Coordinate> path;

    IRoutePlanner::generateBezierCorner(lastLine, nextLine, 1.0f, 10, path, fixedOvershootSettings());

    for (const auto& point : path) {
        EXPECT_LE(point.longitude, 0.0f + 1e-5f);
        EXPECT_IN_BETWEEN(point.latitude, 6.0f - 1e-5f, 8.0f + 1e-5f);
    }
    EXPECT_LT(path[path.size() / 2].longitude, -0.5f);
}

TEST(BezierCornerTest, degenerateLinesDoNotProduceNan) {
    const Line lastLine = {{.longitude = 5, .latitude = 10}, {.longitude = 5, .latitude = 10}};
    const Line nextLine = {{.longitude = 5, .latitude = 8}, {.longitude = 5, .latitude = 8}};
    std::vector<Coordinate> path;

    IRoutePlanner::generateBezierCorner(lastLine, nextLine, 1.0f, 4, path, fixedOvershootSettings());

    ASSERT_EQ(4u, path.size());
    for (const auto& point : path) {
        EXPECT_FALSE(std::isnan(point.longitude));
        EXPECT_FALSE(std::isnan(point.latitude));
    }
    EXPECT_COORD_EQ(nextLine.first, path.back());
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

/** Every line endpoint must appear in the path in flight order. */
void expectContainsLinesInOrder(const std::vector<Line>& lines, const std::vector<Coordinate>& path) {
    size_t pathIndex = 0;
    for (const auto& [first, second] : lines) {
        for (const auto& expected : {first, second}) {
            while (pathIndex < path.size() && !(path[pathIndex] == expected)) ++pathIndex;
            ASSERT_LT(pathIndex, path.size()) << "missing (" << expected.longitude << ", " << expected.latitude << ")";
            ++pathIndex;
        }
    }
}
} // namespace

TEST(MergeLineSegmentsTest, emptyInputYieldsEmptyPath) {
    for (auto corner : {RouteCornerOption::NONE, RouteCornerOption::FOUR_POINT_INTERPOLATION,
                        RouteCornerOption::BEZIER_QUADRATIC}) {
        EXPECT_TRUE(IRoutePlanner::mergeLineSegments({}, settingsWith(corner)).empty());
    }
}

TEST(MergeLineSegmentsTest, singleLineIsReturnedAsIs) {
    for (auto corner : {RouteCornerOption::NONE, RouteCornerOption::FOUR_POINT_INTERPOLATION,
                        RouteCornerOption::BEZIER_QUADRATIC}) {
        const auto path = IRoutePlanner::mergeLineSegments({kOrientedLines[0]}, settingsWith(corner));
        ASSERT_EQ(2u, path.size());
        EXPECT_COORD_EQ(kOrientedLines[0].first, path[0]);
        EXPECT_COORD_EQ(kOrientedLines[0].second, path[1]);
    }
}

TEST(MergeLineSegmentsTest, noCornerOptionConcatenatesEndpoints) {
    const auto path = IRoutePlanner::mergeLineSegments(kOrientedLines, settingsWith(RouteCornerOption::NONE));

    ASSERT_EQ(2 * kOrientedLines.size(), path.size());
    for (size_t i = 0; i < kOrientedLines.size(); ++i) {
        EXPECT_COORD_EQ(kOrientedLines[i].first, path[2 * i]);
        EXPECT_COORD_EQ(kOrientedLines[i].second, path[2 * i + 1]);
    }
}

TEST(MergeLineSegmentsTest, fourPointCornerAddsTwoPointsPerTurn) {
    const auto path = IRoutePlanner::mergeLineSegments(kOrientedLines,
                                                       settingsWith(RouteCornerOption::FOUR_POINT_INTERPOLATION));

    ASSERT_EQ(2 + 4 * (kOrientedLines.size() - 1), path.size());
    expectContainsLinesInOrder(kOrientedLines, path);
}

TEST(MergeLineSegmentsTest, bezierCornerAddsCurvePointsPerTurn) {
    const auto path = IRoutePlanner::mergeLineSegments(kOrientedLines,
                                                       settingsWith(RouteCornerOption::BEZIER_QUADRATIC));

    // per turn: 5 curve points (ending at the next line start) + the next line end
    ASSERT_EQ(2 + 6 * (kOrientedLines.size() - 1), path.size());
    expectContainsLinesInOrder(kOrientedLines, path);
}

TEST(MergeLineSegmentsTest, latitudeNeverIncreasesForSouthwardSweep) {
    for (auto corner : {RouteCornerOption::NONE, RouteCornerOption::FOUR_POINT_INTERPOLATION,
                        RouteCornerOption::BEZIER_QUADRATIC}) {
        const auto path = IRoutePlanner::mergeLineSegments(kOrientedLines, settingsWith(corner));
        for (size_t i = 1; i < path.size(); ++i) {
            EXPECT_LE(path[i].latitude, path[i - 1].latitude + 1e-5f)
                << "corner option " << static_cast<int>(corner) << " at index " << i;
        }
    }
}
