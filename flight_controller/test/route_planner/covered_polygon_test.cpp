// Tests for CoveredPolygon: the union of the camera footprints (quadrilaterals) the plane has covered so far.
//
// Three groups of tests:
//
//  * CoveredPolygon.*           correctness of every public method (area, outer shape, holes, holes area)
//  * CoveredPolygonEvolution.*  adds the footprints of a small simulated sweep one after the other, prints a table
//                               of how the polygon evolves and writes every step to covered_polygon_evolution.json
//  * CoveredPolygonBenchmark.*  adds up to a few thousand footprints for several footprint sizes and amounts of
//                               uncovered gaps (holes), measuring time and heap usage per added quad, and writes
//                               the series to covered_polygon_benchmark.json
//
//   ./build_native/flight_controller_test --gtest_filter='CoveredPolygon*'
//   python3 test/route_planner/plot_covered_polygon.py covered_polygon_evolution.json
//   python3 test/route_planner/plot_covered_polygon.py covered_polygon_benchmark.json
//
// The benchmark is disabled by default (it takes a while, especially in a Debug build); run it with
//
//   ./build_native/flight_controller_test --gtest_filter='*CoveredPolygonBenchmark*' --gtest_also_run_disabled_tests
//
// Environment variables:
//   ROUTE_PLANNER_OUTPUT_DIR            where the json files are written (default: current working directory)
//   COVERED_POLYGON_BENCHMARK_QUADS     number of quads per benchmark run (default 1500)
//
// Heap usage is measured by replacing the global operator new / delete of the test binary with versions that
// count the bytes malloc reserved (malloc_size on macOS, malloc_usable_size on glibc). On other platforms the
// memory columns are reported as 0.

#include "CoveredPolygon.hpp"
#include "CoveredPolygonBenchmark.hpp"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <format>
#include <fstream>
#include <iostream>
#include <new>
#include <numbers>
#include <random>
#include <string>
#include <vector>

#include <gtest/gtest.h>
#include <nlohmann/json.hpp>

#include "route_planner_test_helpers.hpp"

#if defined(__APPLE__)
#include <malloc/malloc.h>
#define COVERED_POLYGON_TRACK_HEAP 1
static std::size_t usableSize(void* p) { return malloc_size(p); }
#elif defined(__GLIBC__)
#include <malloc.h>
#define COVERED_POLYGON_TRACK_HEAP 1
static std::size_t usableSize(void* p) { return malloc_usable_size(p); }
#else
#define COVERED_POLYGON_TRACK_HEAP 0
#endif

// ---------------------------------------------------------------------------------------------------------------
// Heap tracking (global for the whole test binary, cheap: two relaxed atomics per allocation)
// ---------------------------------------------------------------------------------------------------------------

namespace heap_tracking {
std::atomic<std::int64_t> liveBytes{0};
std::atomic<std::int64_t> peakBytes{0};
std::atomic<std::uint64_t> allocations{0};

/** Resets the peak to the current amount of live bytes, so peakBytes afterward is the peak since this call. */
void resetPeak() { peakBytes.store(liveBytes.load(std::memory_order_relaxed), std::memory_order_relaxed); }
} // namespace heap_tracking

#if COVERED_POLYGON_TRACK_HEAP
namespace {
void* trackedAlloc(std::size_t size) {
    void* p = std::malloc(size == 0 ? 1 : size);
    if (p == nullptr) throw std::bad_alloc();
    const auto bytes = static_cast<std::int64_t>(usableSize(p));
    const auto live = heap_tracking::liveBytes.fetch_add(bytes, std::memory_order_relaxed) + bytes;
    auto peak = heap_tracking::peakBytes.load(std::memory_order_relaxed);
    while (live > peak && !heap_tracking::peakBytes.compare_exchange_weak(peak, live, std::memory_order_relaxed)) {}
    heap_tracking::allocations.fetch_add(1, std::memory_order_relaxed);
    return p;
}

void trackedFree(void* p) noexcept {
    if (p == nullptr) return;
    heap_tracking::liveBytes.fetch_sub(static_cast<std::int64_t>(usableSize(p)), std::memory_order_relaxed);
    std::free(p);
}
} // namespace

void* operator new(std::size_t size) { return trackedAlloc(size); }
void* operator new[](std::size_t size) { return trackedAlloc(size); }
void* operator new(std::size_t size, const std::nothrow_t&) noexcept {
    try { return trackedAlloc(size); } catch (...) { return nullptr; }
}
void* operator new[](std::size_t size, const std::nothrow_t&) noexcept {
    try { return trackedAlloc(size); } catch (...) { return nullptr; }
}
void operator delete(void* p) noexcept { trackedFree(p); }
void operator delete[](void* p) noexcept { trackedFree(p); }
void operator delete(void* p, std::size_t) noexcept { trackedFree(p); }
void operator delete[](void* p, std::size_t) noexcept { trackedFree(p); }
void operator delete(void* p, const std::nothrow_t&) noexcept { trackedFree(p); }
void operator delete[](void* p, const std::nothrow_t&) noexcept { trackedFree(p); }
#endif

using namespace route_planner_test;

namespace {

// ---------------------------------------------------------------------------------------------------------------
// Geometry helpers (everything is built in local meters east / north of kOrigin and converted to coordinates)
// ---------------------------------------------------------------------------------------------------------------

constexpr double kMetersPerDegreeLatitude = 111320.0;

double metersPerDegreeLongitude() {
    return kMetersPerDegreeLatitude * std::cos(static_cast<double>(kOrigin.latitude) * std::numbers::pi / 180.0);
}

/** CoveredPolygon works in degrees, this converts its squared degrees to square meters (around kOrigin). */
double toSquareMeters(double squareDegrees) {
    return squareDegrees * kMetersPerDegreeLatitude * metersPerDegreeLongitude();
}

struct LocalPoint {
    double east;
    double north;
};

LocalPoint toLocal(const Coordinate& c) {
    return {
        (static_cast<double>(c.longitude) - static_cast<double>(kOrigin.longitude)) * metersPerDegreeLongitude(),
        (static_cast<double>(c.latitude) - static_cast<double>(kOrigin.latitude)) * kMetersPerDegreeLatitude,
    };
}

/** Absolute area of a shape in square meters (shoelace formula). */
double shapeAreaM2(const std::vector<Coordinate>& shape) {
    double twiceArea = 0.0;
    for (size_t i = 0; i < shape.size(); ++i) {
        const auto a = toLocal(shape[i]);
        const auto b = toLocal(shape[(i + 1) % shape.size()]);
        twiceArea += a.east * b.north - b.east * a.north;
    }
    return std::abs(twiceArea) / 2.0;
}

CoveredQuadrilateral quadOf(std::vector<Coordinate> points) {
    CoveredQuadrilateral quad;
    quad.areaPoints = std::move(points);
    return quad;
}

/** Axis aligned rectangle, south-west corner at (east, north) meters, counter clockwise. */
CoveredQuadrilateral rectAt(float east, float north, float width, float height) {
    return quadOf({
        offsetMeters(east, north), offsetMeters(east + width, north),
        offsetMeters(east + width, north + height), offsetMeters(east, north + height),
    });
}

/** Camera footprint like the plane would report it, see covered_polygon_benchmark::footprintAt. */
CoveredQuadrilateral footprintAt(double east, double north, double width, double length, double yawDeg,
                                 double farEdgeScale = 1.25) {
    return covered_polygon_benchmark::footprintAt(kOrigin, east, north, width, length, yawDeg, farEdgeScale);
}

/** Rotated square (counter clockwise), centered at (east, north). */
CoveredQuadrilateral rotatedSquare(double east, double north, double size, double yawDeg) {
    return footprintAt(east, north, size, size, yawDeg, 1.0);
}


// Float coordinates around lat 50 have a resolution of ~0.4 m, and addCoveredQuad simplifies with 0.5 m,
// so areas are only accurate to roughly half a meter times the perimeter
double areaTolerance(double expectedM2) { return 20.0 + 0.02 * expectedM2; }

#define EXPECT_AREA_M2(actualM2, expectedM2) EXPECT_NEAR((actualM2), (expectedM2), areaTolerance(expectedM2))

std::filesystem::path outputDirectory() {
    if (const char* dir = std::getenv("ROUTE_PLANNER_OUTPUT_DIR"); dir && *dir) {
        return dir;
    }
    return std::filesystem::current_path();
}

nlohmann::json toLocalJson(const std::vector<Coordinate>& shape) {
    auto points = nlohmann::json::array();
    for (const auto& c : shape) {
        const auto p = toLocal(c);
        points.push_back({p.east, p.north});
    }
    return points;
}

} // namespace

// ---------------------------------------------------------------------------------------------------------------
// Correctness of the single methods
// ---------------------------------------------------------------------------------------------------------------

TEST(CoveredPolygon, EmptyPolygonHasNoAreaShapeOrHoles) {
    const CoveredPolygon polygon;
    EXPECT_EQ(polygon.area(), 0.0f);
    EXPECT_TRUE(polygon.getOuterShape().empty());
    EXPECT_TRUE(polygon.getHoles().empty());
    EXPECT_EQ(polygon.getHolesArea(), 0.0f);
}

TEST(CoveredPolygon, SingleQuadAddsItsArea) {
    CoveredPolygon polygon;
    const float added = polygon.addCoveredQuad(rectAt(0, 0, 100, 100));

    EXPECT_AREA_M2(toSquareMeters(added), 10000.0);
    EXPECT_AREA_M2(toSquareMeters(polygon.area()), 10000.0);

    const auto outer = polygon.getOuterShape();
    EXPECT_EQ(outer.size(), 4u);
    EXPECT_AREA_M2(shapeAreaM2(outer), 10000.0);
    EXPECT_TRUE(polygon.getHoles().empty());
    EXPECT_EQ(polygon.getHolesArea(), 0.0f);
}

TEST(CoveredPolygon, OuterShapeContainsTheQuadCorners) {
    CoveredPolygon polygon;
    const auto quad = rectAt(10, 20, 100, 60);
    polygon.addCoveredQuad(quad);

    const auto outer = polygon.getOuterShape();
    ASSERT_EQ(outer.size(), 4u);
    for (const auto& corner : quad.areaPoints) {
        const bool found = std::ranges::any_of(outer, [&](const Coordinate& c) {
            return std::abs(c.longitude - corner.longitude) < kDegreeTolerance &&
                std::abs(c.latitude - corner.latitude) < kDegreeTolerance;
        });
        EXPECT_TRUE(found) << "corner " << corner.longitude << ", " << corner.latitude << " missing in outer shape";
    }
}

TEST(CoveredPolygon, WindingOfTheQuadDoesNotMatter) {
    auto clockwise = rectAt(0, 0, 100, 100);
    std::ranges::reverse(clockwise.areaPoints);

    CoveredPolygon polygon;
    const float added = polygon.addCoveredQuad(clockwise);
    EXPECT_GT(added, 0.0f);
    EXPECT_AREA_M2(toSquareMeters(polygon.area()), 10000.0);
    EXPECT_TRUE(polygon.getHoles().empty());

    // a counter clockwise quad on top of the clockwise one merges with it instead of cancelling out
    polygon.addCoveredQuad(rectAt(50, 0, 100, 100));
    EXPECT_AREA_M2(toSquareMeters(polygon.area()), 15000.0);
}

TEST(CoveredPolygon, OverlappingQuadOnlyAddsTheUncoveredPart) {
    CoveredPolygon polygon;
    polygon.addCoveredQuad(rectAt(0, 0, 100, 100));
    const float added = polygon.addCoveredQuad(rectAt(50, 0, 100, 100));

    EXPECT_AREA_M2(toSquareMeters(added), 5000.0);
    EXPECT_AREA_M2(toSquareMeters(polygon.area()), 15000.0);
    // two rectangles sharing their top and bottom edge merge into one 150 x 100 rectangle
    EXPECT_EQ(polygon.getOuterShape().size(), 4u);
    EXPECT_AREA_M2(shapeAreaM2(polygon.getOuterShape()), 15000.0);
}

TEST(CoveredPolygon, QuadInsideCoveredAreaAddsNothing) {
    CoveredPolygon polygon;
    polygon.addCoveredQuad(rectAt(0, 0, 100, 100));
    const float added = polygon.addCoveredQuad(rectAt(25, 25, 50, 50));

    EXPECT_NEAR(toSquareMeters(added), 0.0, areaTolerance(0.0));
    EXPECT_AREA_M2(toSquareMeters(polygon.area()), 10000.0);
    EXPECT_EQ(polygon.getOuterShape().size(), 4u);
}

TEST(CoveredPolygon, AddingTheSameQuadTwiceAddsNothing) {
    CoveredPolygon polygon;
    polygon.addCoveredQuad(rotatedSquare(50, 50, 80, 30));
    const float added = polygon.addCoveredQuad(rotatedSquare(50, 50, 80, 30));

    EXPECT_NEAR(toSquareMeters(added), 0.0, areaTolerance(0.0));
    EXPECT_AREA_M2(toSquareMeters(polygon.area()), 6400.0);
}

TEST(CoveredPolygon, RotatedQuadsUnion) {
    CoveredPolygon polygon;
    const float first = polygon.addCoveredQuad(rotatedSquare(0, 0, 100, 45));
    EXPECT_AREA_M2(toSquareMeters(first), 10000.0);

    // the same square shifted by half its size along its own (rotated) axis overlaps by half
    const double shift = 50.0 / std::numbers::sqrt2;
    const float second = polygon.addCoveredQuad(rotatedSquare(shift, shift, 100, 45));
    EXPECT_AREA_M2(toSquareMeters(second), 5000.0);
    EXPECT_AREA_M2(toSquareMeters(polygon.area()), 15000.0);
    EXPECT_TRUE(polygon.getHoles().empty());
}

TEST(CoveredPolygon, DisjointQuadsOuterShapeIsTheLargestPiece) {
    CoveredPolygon polygon;
    polygon.addCoveredQuad(rectAt(0, 0, 50, 50));
    polygon.addCoveredQuad(rectAt(500, 0, 100, 100));

    EXPECT_AREA_M2(toSquareMeters(polygon.area()), 12500.0);
    EXPECT_AREA_M2(shapeAreaM2(polygon.getOuterShape()), 10000.0);
    EXPECT_TRUE(polygon.getHoles().empty());
}

TEST(CoveredPolygon, RingOfQuadsLeavesAHole) {
    CoveredPolygon polygon;
    polygon.addCoveredQuad(rectAt(0, 0, 100, 30));  // bottom
    polygon.addCoveredQuad(rectAt(0, 70, 100, 30)); // top
    polygon.addCoveredQuad(rectAt(0, 0, 30, 100));  // left
    EXPECT_TRUE(polygon.getHoles().empty()) << "the ring is still open";
    polygon.addCoveredQuad(rectAt(70, 0, 30, 100)); // right, closes the ring

    const auto holes = polygon.getHoles();
    ASSERT_EQ(holes.size(), 1u);
    EXPECT_EQ(holes[0].size(), 4u);
    EXPECT_AREA_M2(shapeAreaM2(holes[0]), 1600.0);
    EXPECT_AREA_M2(toSquareMeters(polygon.getHolesArea()), 1600.0);

    // area() is the covered area: outer shape minus holes
    EXPECT_AREA_M2(shapeAreaM2(polygon.getOuterShape()), 10000.0);
    EXPECT_AREA_M2(toSquareMeters(polygon.area()), 8400.0);
}

TEST(CoveredPolygon, FillingAHoleRemovesIt) {
    CoveredPolygon polygon;
    polygon.addCoveredQuad(rectAt(0, 0, 100, 30));
    polygon.addCoveredQuad(rectAt(0, 70, 100, 30));
    polygon.addCoveredQuad(rectAt(0, 0, 30, 100));
    polygon.addCoveredQuad(rectAt(70, 0, 30, 100));
    ASSERT_EQ(polygon.getHoles().size(), 1u);

    const float added = polygon.addCoveredQuad(rectAt(25, 25, 50, 50));
    EXPECT_AREA_M2(toSquareMeters(added), 1600.0);
    EXPECT_TRUE(polygon.getHoles().empty());
    EXPECT_EQ(polygon.getHolesArea(), 0.0f);
    EXPECT_AREA_M2(toSquareMeters(polygon.area()), 10000.0);
    EXPECT_EQ(polygon.getOuterShape().size(), 4u);
}

TEST(CoveredPolygon, PartiallyFillingAHoleShrinksIt) {
    CoveredPolygon polygon;
    polygon.addCoveredQuad(rectAt(0, 0, 100, 30));
    polygon.addCoveredQuad(rectAt(0, 70, 100, 30));
    polygon.addCoveredQuad(rectAt(0, 0, 30, 100));
    polygon.addCoveredQuad(rectAt(70, 0, 30, 100));

    polygon.addCoveredQuad(rectAt(25, 25, 25, 50)); // covers the left half of the 40 x 40 hole
    ASSERT_EQ(polygon.getHoles().size(), 1u);
    EXPECT_AREA_M2(shapeAreaM2(polygon.getHoles()[0]), 800.0);
    EXPECT_AREA_M2(toSquareMeters(polygon.getHolesArea()), 800.0);
}

TEST(CoveredPolygon, GridWithTwoGapsHasTwoHoles) {
    // 5 x 3 grid of 40 m quads overlapping by 10 m, the quads at column 1 and 3 of the middle row are missing
    CoveredPolygon polygon;
    for (int row = 0; row < 3; ++row) {
        for (int col = 0; col < 5; ++col) {
            if (row == 1 && (col == 1 || col == 3)) continue;
            polygon.addCoveredQuad(rectAt(static_cast<float>(col * 30), static_cast<float>(row * 30), 40, 40));
        }
    }
    // each missing quad leaves the 20 x 20 m part its neighbours don't overlap
    const auto holes = polygon.getHoles();
    ASSERT_EQ(holes.size(), 2u);
    for (const auto& hole : holes) EXPECT_AREA_M2(shapeAreaM2(hole), 400.0);
    EXPECT_AREA_M2(toSquareMeters(polygon.getHolesArea()), 800.0);
    EXPECT_AREA_M2(toSquareMeters(polygon.area()), 160.0 * 100.0 - 800.0);
}

TEST(CoveredPolygon, AddedAreasSumUpToTheTotalArea) {
    std::mt19937 rng(42);
    std::uniform_real_distribution<double> position(0.0, 300.0);
    std::uniform_real_distribution<double> size(20.0, 80.0);
    std::uniform_real_distribution<double> yaw(0.0, 180.0);

    CoveredPolygon polygon;
    double sumOfAdded = 0.0;
    for (int i = 0; i < 60; ++i) {
        const float added = polygon.addCoveredQuad(
            footprintAt(position(rng), position(rng), size(rng), size(rng), yaw(rng)));
        EXPECT_GE(toSquareMeters(added), -areaTolerance(0.0)) << "quad " << i << " removed covered area";
        sumOfAdded += added;
    }
    EXPECT_NEAR(toSquareMeters(sumOfAdded), toSquareMeters(polygon.area()), 1.0);

    // covered area = outer shape(s) - holes; with a single outer shape both sides are equal
    const double outer = shapeAreaM2(polygon.getOuterShape());
    const double holes = toSquareMeters(polygon.getHolesArea());
    EXPECT_LE(toSquareMeters(polygon.area()), outer - holes + areaTolerance(outer));
}

TEST(CoveredPolygon, DegenerateQuadAddsNothing) {
    CoveredPolygon polygon;
    polygon.addCoveredQuad(rectAt(0, 0, 100, 100));

    // all four points on one line
    const float added = polygon.addCoveredQuad(quadOf({
        offsetMeters(200, 0), offsetMeters(250, 0), offsetMeters(300, 0), offsetMeters(350, 0)
    }));
    EXPECT_NEAR(toSquareMeters(added), 0.0, areaTolerance(0.0));
    EXPECT_AREA_M2(toSquareMeters(polygon.area()), 10000.0);

    const float addedEmpty = polygon.addCoveredQuad(quadOf({}));
    EXPECT_NEAR(toSquareMeters(addedEmpty), 0.0, areaTolerance(0.0));
    EXPECT_AREA_M2(toSquareMeters(polygon.area()), 10000.0);
}

// ---------------------------------------------------------------------------------------------------------------
// Step by step evolution of a small sweep, printed and written to covered_polygon_evolution.json
// ---------------------------------------------------------------------------------------------------------------

TEST(CoveredPolygonEvolution, SweepStepByStep) {
    // 3 lanes of 6 footprints (40 m wide, 30 m long, 20 % overlap, small yaw jitter), flown as a lawnmower.
    // Footprint 3 of the middle lane is skipped (e.g. a missed picture), which leaves a hole once the third lane
    // closes around it; a last "re-visit" footprint fills it again.
    constexpr double width = 40.0;
    constexpr double length = 30.0;
    constexpr double laneSpacing = width * 0.8;
    constexpr double stepSpacing = length * 0.8;
    constexpr int lanes = 3;
    constexpr int perLane = 6;

    std::mt19937 rng(7);
    std::uniform_real_distribution<double> yawJitter(-4.0, 4.0);

    struct Step {
        std::string label;
        CoveredQuadrilateral quad;
    };
    std::vector<Step> steps;
    for (int lane = 0; lane < lanes; ++lane) {
        const bool northbound = lane % 2 == 0;
        for (int i = 0; i < perLane; ++i) {
            const int along = northbound ? i : perLane - 1 - i;
            const double jitter = yawJitter(rng);
            if (lane == 1 && along == 3) continue; // missed picture
            steps.push_back({
                std::format("lane {} #{}", lane, along),
                footprintAt(lane * laneSpacing, along * stepSpacing, width, length, (northbound ? 0.0 : 180.0) + jitter)
            });
        }
    }
    steps.push_back({"re-visit gap", footprintAt(laneSpacing, 3 * stepSpacing, width, length, 90.0)});

    CoveredPolygon polygon;
    auto stepsJson = nlohmann::json::array();

    std::cout << std::format("{:>4} | {:<13} | {:>10} | {:>11} | {:>12} | {:>5} | {:>11}\n",
                             "step", "quad", "added m²", "covered m²", "outer verts", "holes", "holes m²");
    std::cout << std::string(86, '-') << '\n';

    double previousArea = 0.0;
    for (size_t i = 0; i < steps.size(); ++i) {
        const auto& [label, quad] = steps[i];
        const double added = toSquareMeters(polygon.addCoveredQuad(quad));
        const double covered = toSquareMeters(polygon.area());
        const auto outer = polygon.getOuterShape();
        const auto holes = polygon.getHoles();
        const double holesArea = toSquareMeters(polygon.getHolesArea());

        std::cout << std::format("{:>4} | {:<13} | {:>10.1f} | {:>11.1f} | {:>12} | {:>5} | {:>11.1f}\n",
                                 i, label, added, covered, outer.size(), holes.size(), holesArea);

        // invariants that must hold after every step
        EXPECT_NEAR(covered, previousArea + added, 1.0) << "step " << i;
        EXPECT_GE(added, -areaTolerance(0.0)) << "step " << i;
        previousArea = covered;

        auto holesJson = nlohmann::json::array();
        for (const auto& hole : holes) holesJson.push_back(toLocalJson(hole));
        stepsJson.push_back({
            {"step", i}, {"label", label}, {"quad", toLocalJson(quad.areaPoints)},
            {"addedArea", added}, {"coveredArea", covered}, {"holesArea", holesArea},
            {"outer", toLocalJson(outer)}, {"holes", holesJson},
        });

        // the gap is enclosed once the third lane passed it, and filled by the last step
        if (label == "lane 2 #3") EXPECT_EQ(holes.size(), 1u) << "hole expected after the third lane passed the gap";
        if (i + 1 == steps.size()) EXPECT_TRUE(holes.empty()) << "re-visit should have filled the hole";
    }

    const auto file = outputDirectory() / "covered_polygon_evolution.json";
    std::ofstream os(file);
    ASSERT_TRUE(os.is_open()) << "could not open " << file;
    os << nlohmann::json{{"kind", "evolution"}, {"steps", stepsJson}}.dump(2);
    std::cout << "[ CoveredPolygonEvolution ] wrote " << file << std::endl;
}

// ---------------------------------------------------------------------------------------------------------------
// Benchmark: time and heap per added quad, for several footprint sizes and gap rates (=> number of holes).
// The scenario is shared with the bench_covered_polygon console command on the ESP32 (CoveredPolygonBenchmark.hpp).
// ---------------------------------------------------------------------------------------------------------------

namespace {

int benchmarkQuadCount() {
    if (const char* value = std::getenv("COVERED_POLYGON_BENCHMARK_QUADS"); value && *value) {
        return std::max(1, std::atoi(value));
    }
    return 1500;
}

class HostProbe final : public covered_polygon_benchmark::Probe {
    std::int64_t bytesBeforeAdd = 0;

public:
    std::int64_t nowMicros() override {
        return std::chrono::duration_cast<std::chrono::microseconds>(
            std::chrono::steady_clock::now().time_since_epoch()).count();
    }

    std::int64_t usedHeapBytes() override { return heap_tracking::liveBytes.load(); }

    void beginAdd() override {
        heap_tracking::resetPeak();
        bytesBeforeAdd = heap_tracking::liveBytes.load();
    }

    std::int64_t endAdd() override { return heap_tracking::peakBytes.load() - bytesBeforeAdd; }

    std::uint64_t allocationCount() override { return heap_tracking::allocations.load(); }
};

nlohmann::json toJson(const covered_polygon_benchmark::Sample& s) {
    return {
        {"quads", s.quads}, {"meanAddMicros", s.meanAddMicros}, {"maxAddMicros", s.maxAddMicros},
        {"totalMillis", s.totalMillis}, {"retainedBytes", s.retainedBytes},
        {"peakWorkingBytes", s.peakWorkingBytes}, {"allocationsPerAdd", s.allocationsPerAdd},
        {"vertices", s.vertices}, {"holes", s.holes}, {"coveredM2", s.coveredM2}, {"holesM2", s.holesM2},
    };
}

std::string formatBytes(std::int64_t bytes) {
    if (bytes >= 1024 * 1024) return std::format("{:.2f} MiB", static_cast<double>(bytes) / (1024.0 * 1024.0));
    if (bytes >= 1024) return std::format("{:.1f} KiB", static_cast<double>(bytes) / 1024.0);
    return std::format("{} B", bytes);
}

} // namespace

TEST(CoveredPolygonBenchmark, SweepGeneratorIsDeterministic) {
    const covered_polygon_benchmark::Config config{.footprintMeters = 40.0f, .gapRate = 0.2f, .quadCount = 100};
    covered_polygon_benchmark::SweepGenerator a(config, kOrigin);
    covered_polygon_benchmark::SweepGenerator b(config, kOrigin);
    for (int i = 0; i < config.quadCount; ++i) {
        const auto qa = a.next();
        const auto qb = b.next();
        ASSERT_EQ(qa.areaPoints.size(), 4u);
        for (size_t k = 0; k < 4; ++k) {
            EXPECT_EQ(qa.areaPoints[k].longitude, qb.areaPoints[k].longitude);
            EXPECT_EQ(qa.areaPoints[k].latitude, qb.areaPoints[k].latitude);
        }
    }
}

TEST(CoveredPolygonBenchmark, RandomStaysInRangeAndIsSeeded) {
    covered_polygon_benchmark::Random random(1234);
    double sum = 0.0;
    for (int i = 0; i < 10000; ++i) {
        const double value = random.uniform(-2.0, 3.0);
        ASSERT_GE(value, -2.0);
        ASSERT_LT(value, 3.0);
        sum += value;
    }
    EXPECT_NEAR(sum / 10000.0, 0.5, 0.1);

    covered_polygon_benchmark::Random a(99);
    covered_polygon_benchmark::Random b(99);
    covered_polygon_benchmark::Random c(100);
    const double first = a.uniform(0.0, 1.0);
    EXPECT_EQ(first, b.uniform(0.0, 1.0));
    EXPECT_NE(first, c.uniform(0.0, 1.0));
}

TEST(CoveredPolygonBenchmark, SmallRunReportsSamples) {
    const covered_polygon_benchmark::Config config{
        .footprintMeters = 40.0f, .gapRate = 0.2f, .quadCount = 95, .sampleWindow = 10
    };
    HostProbe probe;
    std::vector<covered_polygon_benchmark::Sample> samples;
    const auto summary = covered_polygon_benchmark::run(config, kOrigin, probe,
                                                        [&](const auto& s) { samples.push_back(s); });

    EXPECT_EQ(summary.stopReason, nullptr);
    EXPECT_EQ(summary.quadsAdded, 95);
    ASSERT_EQ(samples.size(), 10u); // 9 full windows + the remaining 5 quads
    EXPECT_EQ(samples.back().quads, 95);
    EXPECT_NEAR(samples.back().totalMillis, summary.totalMillis, 1e-9);
    for (size_t i = 1; i < samples.size(); ++i) {
        EXPECT_GT(samples[i].quads, samples[i - 1].quads);
        EXPECT_GE(samples[i].coveredM2, samples[i - 1].coveredM2 - areaTolerance(0.0));
    }
    EXPECT_GT(samples.back().coveredM2, 0.0);
    EXPECT_GT(samples.back().vertices, 4u);
}

TEST(CoveredPolygonBenchmark, DISABLED_ScalesWithQuadCountFootprintSizeAndHoles) {
    const int quadCount = benchmarkQuadCount();
    const int window = std::max(1, quadCount / 50);

    const std::vector<std::pair<float, float>> configs = { // footprint meters, gap rate
        {10.0f, 0.0f}, {10.0f, 0.05f}, {10.0f, 0.2f},
        {40.0f, 0.0f}, {40.0f, 0.05f}, {40.0f, 0.2f},
        {120.0f, 0.0f}, {120.0f, 0.05f}, {120.0f, 0.2f},
    };

    if (!COVERED_POLYGON_TRACK_HEAP) {
        std::cout << "[ CoveredPolygonBenchmark ] heap tracking not supported on this platform, memory is 0\n";
    }
    std::cout << std::format("{} quads per run, sampled every {} quads\n\n", quadCount, window);
    std::cout << std::format("{:>9} | {:>5} | {:>10} | {:>12} | {:>12} | {:>10} | {:>12} | {:>8} | {:>5}\n",
                             "footprint", "gaps", "total ms", "last µs/add", "max µs/add", "retained",
                             "peak work", "vertices", "holes");
    std::cout << std::string(108, '-') << '\n';

    auto runsJson = nlohmann::json::array();

    for (const auto& [footprint, gapRate] : configs) {
        const covered_polygon_benchmark::Config config{
            .footprintMeters = footprint, .gapRate = gapRate, .quadCount = quadCount, .sampleWindow = window
        };
        HostProbe probe;
        std::vector<covered_polygon_benchmark::Sample> samples;
        const auto summary = covered_polygon_benchmark::run(config, kOrigin, probe,
                                                            [&](const auto& s) { samples.push_back(s); });
        ASSERT_FALSE(samples.empty());

        const auto& last = samples.back();
        double maxAdd = 0.0;
        std::int64_t maxWorking = 0;
        for (const auto& s : samples) {
            maxAdd = std::max(maxAdd, s.maxAddMicros);
            maxWorking = std::max(maxWorking, s.peakWorkingBytes);
        }
        std::cout << std::format("{:>7.0f} m | {:>4.0f}% | {:>10.1f} | {:>12.1f} | {:>12.1f} | {:>10} | {:>12} | {:>8} | {:>5}\n",
                                 footprint, gapRate * 100.0f, summary.totalMillis, last.meanAddMicros, maxAdd,
                                 formatBytes(last.retainedBytes), formatBytes(maxWorking), last.vertices, last.holes);

        auto samplesJson = nlohmann::json::array();
        for (const auto& s : samples) samplesJson.push_back(toJson(s));
        runsJson.push_back({
            {"footprintMeters", footprint}, {"gapRate", gapRate}, {"quads", quadCount}, {"samples", samplesJson},
        });

        EXPECT_EQ(summary.stopReason, nullptr);
        EXPECT_GT(last.coveredM2, 0.0);
    }

    const auto file = outputDirectory() / "covered_polygon_benchmark.json";
    std::ofstream os(file);
    ASSERT_TRUE(os.is_open()) << "could not open " << file;
    os << nlohmann::json{
        {"kind", "benchmark"}, {"device", "host"}, {"heapTracking", COVERED_POLYGON_TRACK_HEAP == 1},
#ifdef NDEBUG
        {"buildType", "release"},
#else
        {"buildType", "debug"},
#endif
        {"runs", runsJson},
    }.dump(2);
    std::cout << "[ CoveredPolygonBenchmark ] wrote " << file << std::endl;
}
