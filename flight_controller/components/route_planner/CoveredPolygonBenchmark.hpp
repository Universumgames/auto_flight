#pragma once
// Benchmark scenario for CoveredPolygon, shared by the native test (test/route_planner/covered_polygon_test.cpp)
// and the bench_covered_polygon console command on the ESP32, so both measure exactly the same sequence of quads.
//
// A lawnmower sweep over a square area adds camera footprints (trapezoids with position and yaw jitter) one after
// the other; a configurable share of them is skipped (missed pictures), which leaves holes in the covered polygon.
// Time and heap are measured through a platform specific Probe.

#include <cstdint>
#include <functional>

#include "CoveredPolygon.hpp"
#include "types.hpp"

namespace covered_polygon_benchmark {

struct Config {
    float footprintMeters = 40.0f; ///< footprint width, the length is 0.75 * width
    float gapRate = 0.2f;          ///< probability that a footprint is skipped (missed picture -> hole), max 0.9
    int quadCount = 1500;          ///< quads to add
    int sampleWindow = 30;         ///< a Sample is reported every sampleWindow quads
    uint32_t seed = 1234;
};

/** Deterministic random numbers (splitmix64): identical on every platform, unlike the std:: distributions. */
class Random {
    uint64_t state;

public:
    explicit Random(uint64_t seed) : state(seed) {}

    double uniform(double low, double high);
};

/** Coordinate east / north meters away from origin (flat earth approximation). */
Coordinate offsetMeters(const Coordinate& origin, double east, double north);

/** Converts squared degrees (as returned by CoveredPolygon) to square meters around the given latitude. */
double toSquareMeters(double squareDegrees, float atLatitude);

/**
 * Camera footprint: a trapezoid (far edge wider by farEdgeScale, as from a forward tilted camera) centered at
 * (east, north) meters from origin, rotated by yaw degrees (0 = flying north, clockwise positive).
 */
CoveredQuadrilateral footprintAt(const Coordinate& origin, double east, double north, double width, double length,
                                 double yawDeg, double farEdgeScale = 1.25);

/** Produces the footprints of the sweep one by one, so they don't have to be held in memory all at once. */
class SweepGenerator {
    Coordinate origin;
    double width;
    double length;
    double laneSpacing;
    double stepSpacing;
    double gapRate;
    int perLane;
    int index = 0;
    Random random;

public:
    SweepGenerator(const Config& config, const Coordinate& origin);

    CoveredQuadrilateral next();
};

struct Sample {
    int quads;                     ///< quads added so far
    double meanAddMicros;          ///< mean time of one addCoveredQuad in the sample window
    double maxAddMicros;           ///< slowest addCoveredQuad in the sample window
    double totalMillis;            ///< cumulative time of all addCoveredQuad calls so far
    int64_t retainedBytes;         ///< heap in use now minus before the run (= held by the polygon)
    int64_t peakWorkingBytes;      ///< most extra heap a single addCoveredQuad needed in the window
    double allocationsPerAdd;      ///< heap allocations per add in the window (0 if the probe can't count them)
    size_t vertices;               ///< vertices of the outer shape and all holes
    size_t holes;
    double coveredM2;
    double holesM2;
};

/** Platform specific measurements. */
class Probe {
public:
    virtual ~Probe() = default;

    virtual int64_t nowMicros() = 0;

    /** Heap currently in use, in bytes. */
    virtual int64_t usedHeapBytes() = 0;

    /** Called right before addCoveredQuad (outside the timed part). */
    virtual void beginAdd() = 0;

    /** Called right after addCoveredQuad, returns the most heap above the level at beginAdd() in between. */
    virtual int64_t endAdd() = 0;

    /** Heap allocations so far, 0 if unknown. */
    virtual uint64_t allocationCount() { return 0; }

    /**
     * Checked before every add, false stops the run (e.g. when the device would run out of memory).
     * @param lastPeakWorkingBytes the extra heap the previous add needed
     */
    virtual bool canContinue([[maybe_unused]] int64_t lastPeakWorkingBytes) { return true; }
};

struct Summary {
    int quadsAdded = 0;
    double totalMillis = 0.0;
    const char* stopReason = nullptr; ///< nullptr if all quads were added
};

/**
 * Runs the benchmark, calling onSample every config.sampleWindow quads and after the last one.
 * Out of memory (std::bad_alloc) ends the run instead of propagating.
 */
Summary run(const Config& config, const Coordinate& origin, Probe& probe,
            const std::function<void(const Sample&)>& onSample);

} // namespace covered_polygon_benchmark
