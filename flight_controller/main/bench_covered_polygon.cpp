// bench_covered_polygon console command: runs the CoveredPolygon benchmark on the device.
//
//   cmd> bench_covered_polygon [quads] [footprint_m] [gap_rate] [priority]
//   cmd> bench_covered_polygon all [quads] [priority]
//
// The single form runs one configuration (defaults: 1500 quads, 40 m footprint, 0.2 gap rate), "all" runs the
// same nine configurations as the native benchmark (10 / 40 / 120 m footprints x 0 / 5 / 20 % gaps). The quads
// are identical to the native run with the same parameters (see CoveredPolygonBenchmark.hpp), so the numbers can
// be compared directly.
//
// The benchmark runs in its own task (16 KiB stack, priority 1 by default) and the console blocks until it is
// done. The flight tasks keep running, so the measured times include them preempting the benchmark; pass a
// higher priority to reduce that.
//
// Output (machine readable, collect with `idf.py monitor | tee bench.log`):
//   CPB_INFO,cpu_mhz,optimization,free_heap,largest_block,total_heap
//   CPB_SAMPLE,footprint_m,gap_rate,quads,mean_us,max_us,total_ms,retained_b,peak_work_b,vertices,holes,covered_m2,holes_m2
//   CPB_DONE,footprint_m,gap_rate,quads_added,quads_requested,total_ms,stop_reason
// plot it with: python3 test/route_planner/plot_covered_polygon.py bench.log
//
// Heap numbers come from heap_caps (MALLOC_CAP_DEFAULT) and therefore include allocations of other tasks that
// happen during the measurement. The run stops early (stop_reason low_memory) if the free heap gets close to what
// the previous add needed, so the rest of the firmware doesn't run out of memory.

#include "bench_covered_polygon.hpp"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

#include <esp_console.h>
#include <esp_heap_caps.h>
#include <esp_rom_sys.h>
#include <esp_timer.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include <freertos/task.h>
#include <sdkconfig.h>

#include "CoveredPolygonBenchmark.hpp"

namespace {

constexpr uint32_t kHeapCaps = MALLOC_CAP_DEFAULT;
constexpr uint32_t kTaskStackBytes = 16 * 1024;
// keep at least this much heap free for the rest of the firmware
constexpr int64_t kReserveBytes = 24 * 1024;
const Coordinate kOrigin{.longitude = 8.0f, .latitude = 50.0f};

const char* optimizationLevel() {
#if defined(CONFIG_COMPILER_OPTIMIZATION_PERF)
    return "perf(-O2)";
#elif defined(CONFIG_COMPILER_OPTIMIZATION_SIZE)
    return "size(-Os)";
#elif defined(CONFIG_COMPILER_OPTIMIZATION_NONE)
    return "none(-O0)";
#else
    return "debug(-Og)";
#endif
}

class EspProbe final : public covered_polygon_benchmark::Probe {
    int64_t freeBeforeAdd = 0;
    bool monitoring = false;

public:
    int64_t nowMicros() override { return esp_timer_get_time(); }

    int64_t usedHeapBytes() override {
        return static_cast<int64_t>(heap_caps_get_total_size(kHeapCaps)) -
            static_cast<int64_t>(heap_caps_get_free_size(kHeapCaps));
    }

    void beginAdd() override {
        freeBeforeAdd = static_cast<int64_t>(heap_caps_get_free_size(kHeapCaps));
        monitoring = heap_caps_monitor_local_minimum_free_size_start() == ESP_OK;
    }

    int64_t endAdd() override {
        if (!monitoring) return 0;
        const auto minimumFree = static_cast<int64_t>(heap_caps_get_minimum_free_size(kHeapCaps));
        heap_caps_monitor_local_minimum_free_size_stop();
        monitoring = false;
        return freeBeforeAdd - minimumFree;
    }

    bool canContinue(int64_t lastPeakWorkingBytes) override {
        const auto freeBytes = static_cast<int64_t>(heap_caps_get_free_size(kHeapCaps));
        return freeBytes > lastPeakWorkingBytes * 3 / 2 + kReserveBytes;
    }
};

struct BenchmarkRequest {
    std::vector<covered_polygon_benchmark::Config> configs;
    SemaphoreHandle_t done = nullptr;
};

void runConfig(const covered_polygon_benchmark::Config& config) {
    const double footprint = static_cast<double>(config.footprintMeters);
    const double gapRate = static_cast<double>(config.gapRate);
    printf("\n# footprint %.0f m, gap rate %.2f, %d quads\n", footprint, gapRate, config.quadCount);
    printf("# %6s | %9s | %9s | %10s | %10s | %10s | %8s | %5s\n",
           "quads", "mean us", "max us", "total ms", "retained", "peak work", "vertices", "holes");

    EspProbe probe;
    const auto summary = covered_polygon_benchmark::run(config, kOrigin, probe, [&](const auto& s) {
        printf("CPB_SAMPLE,%.0f,%.2f,%d,%.1f,%.1f,%.2f,%lld,%lld,%u,%u,%.1f,%.1f\n",
               footprint, gapRate, s.quads, s.meanAddMicros, s.maxAddMicros, s.totalMillis,
               static_cast<long long>(s.retainedBytes), static_cast<long long>(s.peakWorkingBytes),
               static_cast<unsigned>(s.vertices), static_cast<unsigned>(s.holes), s.coveredM2, s.holesM2);
        printf("# %6d | %9.1f | %9.1f | %10.1f | %10lld | %10lld | %8u | %5u\n",
               s.quads, s.meanAddMicros, s.maxAddMicros, s.totalMillis,
               static_cast<long long>(s.retainedBytes), static_cast<long long>(s.peakWorkingBytes),
               static_cast<unsigned>(s.vertices), static_cast<unsigned>(s.holes));
        fflush(stdout);
    });
    printf("CPB_DONE,%.0f,%.2f,%d,%d,%.2f,%s\n", footprint, gapRate, summary.quadsAdded, config.quadCount,
           summary.totalMillis, summary.stopReason == nullptr ? "completed" : summary.stopReason);
    fflush(stdout);
}

void benchmarkTask(void* argument) {
    auto* request = static_cast<BenchmarkRequest*>(argument);
    printf("CPB_INFO,%lu,%s,%u,%u,%u\n",
           static_cast<unsigned long>(esp_rom_get_cpu_ticks_per_us()), optimizationLevel(),
           static_cast<unsigned>(heap_caps_get_free_size(kHeapCaps)),
           static_cast<unsigned>(heap_caps_get_largest_free_block(kHeapCaps)),
           static_cast<unsigned>(heap_caps_get_total_size(kHeapCaps)));

    for (const auto& config : request->configs) {
        runConfig(config);
    }
    printf("# minimum free benchmark task stack: %u bytes\n",
           static_cast<unsigned>(uxTaskGetStackHighWaterMark(nullptr)));
    fflush(stdout);

    xSemaphoreGive(request->done);
    vTaskDelete(nullptr);
}

int parseInt(const char* text, int fallback) {
    if (text == nullptr) return fallback;
    char* end = nullptr;
    const long value = strtol(text, &end, 10);
    return end != text && value > 0 ? static_cast<int>(value) : fallback;
}

float parseFloat(const char* text, float fallback) {
    if (text == nullptr) return fallback;
    char* end = nullptr;
    const float value = strtof(text, &end);
    return end != text && value >= 0.0f ? value : fallback;
}

int benchCoveredPolygon(int argc, char** argv) {
    const bool all = argc > 1 && strcmp(argv[1], "all") == 0;
    const int first = all ? 2 : 1;
    auto arg = [&](int index) -> const char* { return first + index < argc ? argv[first + index] : nullptr; };

    const int quads = parseInt(arg(0), 1500);
    const int window = quads / 50 > 0 ? quads / 50 : 1;

    BenchmarkRequest request;
    UBaseType_t priority = 1;
    if (all) {
        priority = static_cast<UBaseType_t>(parseInt(arg(1), 1));
        for (const float footprint : {10.0f, 40.0f, 120.0f}) {
            for (const float gapRate : {0.0f, 0.05f, 0.2f}) {
                request.configs.push_back({
                    .footprintMeters = footprint, .gapRate = gapRate, .quadCount = quads, .sampleWindow = window
                });
            }
        }
    } else {
        request.configs.push_back({
            .footprintMeters = parseFloat(arg(1), 40.0f),
            .gapRate = parseFloat(arg(2), 0.2f),
            .quadCount = quads,
            .sampleWindow = window,
        });
        priority = static_cast<UBaseType_t>(parseInt(arg(3), 1));
    }
    if (priority >= configMAX_PRIORITIES) priority = configMAX_PRIORITIES - 1;

    request.done = xSemaphoreCreateBinary();
    if (request.done == nullptr) {
        printf("bench_covered_polygon: could not create semaphore\n");
        return 1;
    }
    if (xTaskCreate(benchmarkTask, "bench_cpoly", kTaskStackBytes, &request, priority, nullptr) != pdPASS) {
        printf("bench_covered_polygon: could not create the benchmark task (free heap %u)\n",
               static_cast<unsigned>(heap_caps_get_free_size(kHeapCaps)));
        vSemaphoreDelete(request.done);
        return 1;
    }
    xSemaphoreTake(request.done, portMAX_DELAY);
    vSemaphoreDelete(request.done);
    return 0;
}

} // namespace

void registerCoveredPolygonBenchmarkCommand() {
    const esp_console_cmd_t command = {
        .command = "bench_covered_polygon",
        .help = "Benchmark CoveredPolygon: bench_covered_polygon [quads=1500] [footprint_m=40] [gap_rate=0.2] "
                "[priority=1] | bench_covered_polygon all [quads=1500] [priority=1]",
        .hint = nullptr,
        .func = &benchCoveredPolygon,
        .argtable = nullptr,
        .func_w_context = nullptr,
        .context = nullptr,
    };
    ESP_ERROR_CHECK(esp_console_cmd_register(&command));
}
