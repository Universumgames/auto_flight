#pragma once

/**
 * Registers the bench_covered_polygon console command, which runs the CoveredPolygon benchmark
 * (components/route_planner/CoveredPolygonBenchmark.hpp) on the device and prints CSV lines prefixed with CPB_.
 * Must be called from the esp_gmf_app_cli_init register callback.
 */
void registerCoveredPolygonBenchmarkCommand();
