#include "CoveredPolygonBenchmark.hpp"

#include <algorithm>
#include <cmath>
#include <new>
#include <numbers>
#include <utility>

namespace covered_polygon_benchmark {

namespace {
constexpr double kMetersPerDegreeLatitude = 111320.0;

double metersPerDegreeLongitude(double atLatitude) {
    return kMetersPerDegreeLatitude * std::cos(atLatitude * std::numbers::pi / 180.0);
}
} // namespace

double Random::uniform(double low, double high) {
    state += 0x9E3779B97F4A7C15ull;
    uint64_t z = state;
    z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ull;
    z = (z ^ (z >> 27)) * 0x94D049BB133111EBull;
    z ^= z >> 31;
    const double unit = static_cast<double>(z >> 11) * 0x1.0p-53; // [0, 1)
    return low + (high - low) * unit;
}

Coordinate offsetMeters(const Coordinate& origin, double east, double north) {
    const auto latitude = static_cast<double>(origin.latitude);
    return {
        .longitude = static_cast<float>(static_cast<double>(origin.longitude) + east / metersPerDegreeLongitude(latitude)),
        .latitude = static_cast<float>(latitude + north / kMetersPerDegreeLatitude),
    };
}

double toSquareMeters(double squareDegrees, float atLatitude) {
    return squareDegrees * kMetersPerDegreeLatitude * metersPerDegreeLongitude(static_cast<double>(atLatitude));
}

CoveredQuadrilateral footprintAt(const Coordinate& origin, double east, double north, double width, double length,
                                 double yawDeg, double farEdgeScale) {
    const double yaw = yawDeg * std::numbers::pi / 180.0;
    const double s = std::sin(yaw);
    const double c = std::cos(yaw);
    const double halfNear = width / 2.0;
    const double halfFar = width * farEdgeScale / 2.0;
    const double halfLength = length / 2.0;
    // (right, forward) in the plane's frame
    const std::pair<double, double> corners[] = {
        {-halfNear, -halfLength}, {halfNear, -halfLength}, {halfFar, halfLength}, {-halfFar, halfLength}
    };
    CoveredQuadrilateral quad;
    quad.areaPoints.reserve(4);
    for (const auto& [right, forward] : corners) {
        quad.areaPoints.push_back(offsetMeters(origin, east + right * c + forward * s, north - right * s + forward * c));
    }
    return quad;
}

SweepGenerator::SweepGenerator(const Config& config, const Coordinate& sweepOrigin)
    : origin(sweepOrigin),
      width(static_cast<double>(config.footprintMeters)),
      length(width * 0.75),
      laneSpacing(width * 0.8),
      stepSpacing(length * 0.8),
      gapRate(std::clamp(static_cast<double>(config.gapRate), 0.0, 0.9)),
      // footprints per lane so the swept area stays roughly square
      perLane(std::max(1, static_cast<int>(std::ceil(std::sqrt(config.quadCount * laneSpacing / stepSpacing))))),
      random(config.seed) {}

CoveredQuadrilateral SweepGenerator::next() {
    while (true) {
        const int lane = index / perLane;
        const int i = index % perLane;
        ++index;
        const bool northbound = lane % 2 == 0;
        const int along = northbound ? i : perLane - 1 - i;
        const double east = lane * laneSpacing + random.uniform(-0.05 * width, 0.05 * width);
        const double north = along * stepSpacing + random.uniform(-0.05 * width, 0.05 * width);
        const double yaw = (northbound ? 0.0 : 180.0) + random.uniform(-5.0, 5.0);
        // never skip the first and last footprint of a lane, so gaps end up enclosed (=> holes) more often
        if (random.uniform(0.0, 1.0) < gapRate && i != 0 && i != perLane - 1) continue;
        return footprintAt(origin, east, north, width, length, yaw);
    }
}

namespace {
size_t totalVertices(const CoveredPolygon& polygon) {
    size_t count = polygon.getOuterShape().size();
    for (const auto& hole : polygon.getHoles()) count += hole.size();
    return count;
}
} // namespace

Summary run(const Config& config, const Coordinate& origin, Probe& probe,
            const std::function<void(const Sample&)>& onSample) {
    const int window = std::max(1, config.sampleWindow);
    SweepGenerator generator(config, origin);
    Summary summary;

    double totalMicros = 0.0;
    double windowMicros = 0.0;
    double windowMaxMicros = 0.0;
    int64_t windowPeakWorking = 0;
    int64_t lastPeakWorking = 0;
    uint64_t windowAllocations = 0;
    int inWindow = 0;

    const int64_t baselineBytes = probe.usedHeapBytes();
    CoveredPolygon polygon;

    auto flushWindow = [&](int quads) {
        if (inWindow == 0) return;
        // measured outside of the timed part: these calls allocate themselves
        const int64_t retained = probe.usedHeapBytes() - baselineBytes;
        onSample({
            .quads = quads,
            .meanAddMicros = windowMicros / inWindow,
            .maxAddMicros = windowMaxMicros,
            .totalMillis = totalMicros / 1000.0,
            .retainedBytes = retained,
            .peakWorkingBytes = windowPeakWorking,
            .allocationsPerAdd = static_cast<double>(windowAllocations) / inWindow,
            .vertices = totalVertices(polygon),
            .holes = polygon.getHoles().size(),
            .coveredM2 = toSquareMeters(polygon.area(), origin.latitude),
            .holesM2 = toSquareMeters(polygon.getHolesArea(), origin.latitude),
        });
        windowMicros = windowMaxMicros = 0.0;
        windowPeakWorking = 0;
        windowAllocations = 0;
        inWindow = 0;
    };

    for (int i = 0; i < config.quadCount; ++i) {
        const CoveredQuadrilateral quad = generator.next();
        if (!probe.canContinue(lastPeakWorking)) {
            summary.stopReason = "low memory";
            break;
        }

        const uint64_t allocationsBefore = probe.allocationCount();
        probe.beginAdd();
        const int64_t start = probe.nowMicros();
        try {
            static_cast<void>(polygon.addCoveredQuad(quad));
        } catch (const std::bad_alloc&) {
            static_cast<void>(probe.endAdd());
            summary.stopReason = "out of memory";
            break;
        }
        const int64_t end = probe.nowMicros();
        lastPeakWorking = probe.endAdd();

        const auto micros = static_cast<double>(end - start);
        totalMicros += micros;
        windowMicros += micros;
        windowMaxMicros = std::max(windowMaxMicros, micros);
        windowPeakWorking = std::max(windowPeakWorking, lastPeakWorking);
        windowAllocations += probe.allocationCount() - allocationsBefore;
        ++inWindow;
        summary.quadsAdded = i + 1;

        if (inWindow == window) flushWindow(i + 1);
    }
    flushWindow(summary.quadsAdded);

    summary.totalMillis = totalMicros / 1000.0;
    return summary;
}

} // namespace covered_polygon_benchmark
