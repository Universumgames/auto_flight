// Tests where the cells of the boustrophedon cell decomposition start and end.
// The cells can be seen in the plot of route_planner_visualization_test.cpp (algorithm boustrophedon cell decomposition).

#include "BoustrophedonCellDecomposition.hpp"

#include <algorithm>
#include <cmath>

#include <gtest/gtest.h>

#include "route_planner_test_helpers.hpp"

using namespace route_planner_test;
using Cell = BoustrophedonCellDecomposition::Cell;

namespace {

// float coordinates have a resolution of ~0.4 m around kOrigin
constexpr double kMeterTolerance = 1.0;

std::vector<Coordinate> rectangleAt(float east, float north, float width, float height) {
    return {
        offsetMeters(east, north), offsetMeters(east + width, north),
        offsetMeters(east + width, north + height), offsetMeters(east, north + height),
    };
}

double eastMeters(float longitude) {
    return (longitude - kOrigin.longitude) / metersToLongitudeDegree(1, kOrigin.latitude);
}

double northMeters(float latitude) {
    return (latitude - kOrigin.latitude) / metersToLatitudeDegree(1);
}

/** Area in square meters (shoelace formula). */
double areaMeters(const std::vector<Coordinate>& polygon) {
    double twiceArea = 0;
    for (size_t i = 0; i < polygon.size(); ++i) {
        const auto& a = polygon[i];
        const auto& b = polygon[(i + 1) % polygon.size()];
        twiceArea += eastMeters(a.longitude) * northMeters(b.latitude) -
            eastMeters(b.longitude) * northMeters(a.latitude);
    }
    return std::abs(twiceArea) / 2;
}

/** Cells sorted west -> east, then south -> north, so tests can address them by index. */
std::vector<Cell> decompose(const std::vector<Coordinate>& shape, const std::vector<NoFlyZone>& noFlyZones = {}) {
    BoustrophedonCellDecomposition bcd;
    auto cells = bcd.decompose(shape, noFlyZones, RouteSettings{});
    std::ranges::sort(cells, [](const Cell& a, const Cell& b) {
        if (a.startLongitude() != b.startLongitude()) return a.startLongitude() < b.startLongitude();
        return a.floorEdges.front().latitude < b.floorEdges.front().latitude;
    });
    return cells;
}

void expectSpan(const Cell& cell, double startEast, double endEast) {
    EXPECT_NEAR(startEast, eastMeters(cell.startLongitude()), kMeterTolerance);
    EXPECT_NEAR(endEast, eastMeters(cell.endLongitude()), kMeterTolerance);
}

/**
 * The cells cover the free area exactly once: their areas add up to it. The expected area has to be computed from
 * the actual (float rounded) corners, a 200 x 100 m rectangle from offsetMeters() only has ~19960 m^2.
 */
void expectCoversArea(const std::vector<Cell>& cells, double freeAreaMeters) {
    double sum = 0;
    for (const auto& cell : cells) sum += areaMeters(cell.toShape());
    EXPECT_NEAR(freeAreaMeters, sum, freeAreaMeters * 1e-3);
}

/** Every cell is a proper polygon: floor and ceiling start and end at the same longitudes. */
void expectWellFormed(const std::vector<Cell>& cells) {
    for (const auto& cell : cells) {
        ASSERT_FALSE(cell.floorEdges.empty());
        ASSERT_FALSE(cell.ceilingEdges.empty());
        EXPECT_EQ(cell.floorEdges.front().longitude, cell.ceilingEdges.front().longitude);
        EXPECT_EQ(cell.floorEdges.back().longitude, cell.ceilingEdges.back().longitude);
        EXPECT_LT(cell.startLongitude(), cell.endLongitude());
        EXPECT_GE(cell.toShape().size(), 3u);
    }
}

} // namespace

TEST(BcdCellDecompositionTest, rectangleIsOneCell) {
    const auto cells = decompose(rectangle(200, 100));
    ASSERT_EQ(1u, cells.size());
    expectSpan(cells[0], 0, 200);
    expectWellFormed(cells);
    expectCoversArea(cells, areaMeters(rectangle(200, 100)));
}

TEST(BcdCellDecompositionTest, triangleIsOneCellWithTips) {
    const auto cells = decompose(triangle(300, 250));
    ASSERT_EQ(1u, cells.size());
    expectSpan(cells[0], 0, 300);
    expectWellFormed(cells);
    expectCoversArea(cells, areaMeters(triangle(300, 250)));
}

TEST(BcdCellDecompositionTest, pointOrderDoesNotMatter) {
    auto clockwise = rectangle(300, 300);
    std::ranges::reverse(clockwise);
    auto zone = rectangleAt(100, 100, 100, 100);
    std::ranges::reverse(zone);
    EXPECT_EQ(4u, decompose(clockwise, {NoFlyZone{.shape = zone}}).size());
}

TEST(BcdCellDecompositionTest, noFlyZoneSplitsAndMerges) {
    // IN at the west side of the zone (split into below and above), OUT at its east side (merge)
    const auto zone = rectangleAt(100, 100, 100, 100);
    const auto cells = decompose(rectangle(300, 300), {NoFlyZone{.shape = zone}});
    ASSERT_EQ(4u, cells.size());
    expectSpan(cells[0], 0, 100);   // west of the zone
    expectSpan(cells[1], 100, 200); // south of the zone
    expectSpan(cells[2], 100, 200); // north of the zone
    expectSpan(cells[3], 200, 300); // east of the zone
    EXPECT_NEAR(100, northMeters(cells[1].ceilingEdges.front().latitude), kMeterTolerance);
    EXPECT_NEAR(200, northMeters(cells[2].floorEdges.front().latitude), kMeterTolerance);
    expectWellFormed(cells);
    expectCoversArea(cells, areaMeters(rectangle(300, 300)) - areaMeters(zone));
}

TEST(BcdCellDecompositionTest, concaveUOpeningNorthStaysOneCell) {
    // the notch only lowers the ceiling, the slice stays connected: no event, the cell continues (MIDDLE)
    const std::vector shape = {
        offsetMeters(0, 0), offsetMeters(300, 0), offsetMeters(300, 250), offsetMeters(200, 250),
        offsetMeters(200, 90), offsetMeters(100, 90), offsetMeters(100, 250), offsetMeters(0, 250)
    };
    const auto cells = decompose(shape);
    ASSERT_EQ(1u, cells.size());
    expectSpan(cells[0], 0, 300);
    expectWellFormed(cells);
    expectCoversArea(cells, areaMeters(shape));
}

TEST(BcdCellDecompositionTest, concaveUOpeningWestMergesArms) {
    // two arms reaching west, merging where the notch ends
    const std::vector shape = {
        offsetMeters(0, 0), offsetMeters(300, 0), offsetMeters(300, 250), offsetMeters(0, 250),
        offsetMeters(0, 160), offsetMeters(200, 160), offsetMeters(200, 90), offsetMeters(0, 90)
    };
    const auto cells = decompose(shape);
    ASSERT_EQ(3u, cells.size());
    expectSpan(cells[0], 0, 200);   // southern arm
    expectSpan(cells[1], 0, 200);   // northern arm
    expectSpan(cells[2], 200, 300); // after the merge
    expectWellFormed(cells);
    expectCoversArea(cells, areaMeters(shape));
}

TEST(BcdCellDecompositionTest, slantedNoFlyZoneStartsCellsAtItsTip) {
    // diamond: the split happens at its western tip, the merge at its eastern tip
    const std::vector diamond = {
        offsetMeters(100, 150), offsetMeters(150, 100), offsetMeters(200, 150), offsetMeters(150, 200)
    };
    const auto cells = decompose(rectangle(300, 300), {NoFlyZone{.shape = diamond}});
    ASSERT_EQ(4u, cells.size());
    expectSpan(cells[0], 0, 100);
    expectSpan(cells[1], 100, 200);
    expectSpan(cells[2], 100, 200);
    expectSpan(cells[3], 200, 300);
    expectWellFormed(cells);
    expectCoversArea(cells, areaMeters(rectangle(300, 300)) - areaMeters(diamond));
}

TEST(BcdCellDecompositionTest, overlappingNoFlyZonesActAsOne) {
    const auto cells = decompose(rectangle(400, 400), {
        NoFlyZone{.shape = rectangleAt(100, 100, 150, 150)},
        NoFlyZone{.shape = rectangleAt(200, 200, 100, 100)},
    });
    ASSERT_EQ(4u, cells.size());
    expectSpan(cells[0], 0, 100);
    expectSpan(cells[1], 100, 300);
    expectSpan(cells[2], 100, 300);
    expectSpan(cells[3], 300, 400);
    expectWellFormed(cells);
    const double blocked = areaMeters(rectangleAt(100, 100, 150, 150)) + areaMeters(rectangleAt(200, 200, 100, 100)) -
        areaMeters(rectangleAt(200, 200, 50, 50)); // counted twice
    expectCoversArea(cells, areaMeters(rectangle(400, 400)) - blocked);
}

TEST(BcdCellDecompositionTest, noFlyZoneCuttingTheAreaInTwo) {
    // the zone reaches over the boundary, nothing is free between 150 and 200 m east
    const auto cells = decompose(rectangle(300, 200), {NoFlyZone{.shape = rectangleAt(150, -20, 50, 240)}});
    ASSERT_EQ(2u, cells.size());
    expectSpan(cells[0], 0, 150);
    expectSpan(cells[1], 200, 300);
    expectWellFormed(cells);
    expectCoversArea(cells, areaMeters(rectangleAt(0, 0, 150, 200)) + areaMeters(rectangleAt(200, 0, 100, 200)));
}

TEST(BcdPlanRouteTest, returnToStartConnectsTheInsetLineEnds) {
    auto settings = settingsWith(RouteCornerOption::NONE);
    settings.insetRouteForCorners = true;
    settings.returnToStart = RouteReturnToStart::NONE;
    BoustrophedonCellDecomposition bcd;
    const auto sweep = bcd.planRoute(rectangle(300, 300), {}, settings, CameraInfo{});
    settings.returnToStart = RouteReturnToStart::STRAIGHT;
    const auto closed = bcd.planRoute(rectangle(300, 300), {}, settings, CameraInfo{});

    ASSERT_GE(sweep.size(), 2u);
    // the sweep is unchanged, followed by a transit from where it ended back onto the (inset) first line
    ASSERT_EQ(sweep.size() + 3, closed.size());
    for (size_t i = 0; i < sweep.size(); ++i) {
        EXPECT_WAYPOINT_EQ(sweep[i].coordinate, sweep[i].type, closed[i]);
    }
    EXPECT_WAYPOINT_EQ(sweep.back().coordinate, WaypointType::TRANSIT, closed[sweep.size()]);
    EXPECT_WAYPOINT_EQ(sweep[0].coordinate, WaypointType::SCAN, closed[sweep.size() + 1]);
    EXPECT_WAYPOINT_EQ(sweep[1].coordinate, WaypointType::SCAN, closed[sweep.size() + 2]);
}
