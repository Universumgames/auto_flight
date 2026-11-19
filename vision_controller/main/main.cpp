#include <algorithm>
#include <cstdio>

#include "argtable3/argtable3.h"
#include "esp_console.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "mbedtls/base64.h"

#include "ScannerController.hpp"
#include "esp_gmf_app_cli.h"

static void printFrameInfo(const Camera::FrameData& frame) {
    printf("Frame: %ux%u, format %d, %u bytes\n", static_cast<unsigned>(frame.width),
           static_cast<unsigned>(frame.height), frame.format, static_cast<unsigned>(frame.length));
}

/**
 * Print the JPEG as base64 lines between BEGIN/END markers. Decode a saved monitor log with
 * sed -n '/-----BEGIN JPEG-----/,/-----END JPEG-----/{//!p;}' log.txt | base64 -d > frame.jpg
 */
static void printFrameBase64(const Camera::FrameData& frame) {
    if (frame.format != PIXFORMAT_JPEG) {
        printf("Frame is not a JPEG (format %d), not printing it\n", frame.format);
        return;
    }
    // A multiple of 3 so only the last line is padded and the lines concatenate to one valid base64 string
    constexpr size_t kBytesPerLine = 96;
    unsigned char line[kBytesPerLine / 3 * 4 + 1];
    printf("-----BEGIN JPEG-----\n");
    // Large JPEGs take longer to print than the task watchdog allows the idle task to starve, so block now and then
    constexpr size_t kLinesPerYield = 16;
    size_t lines = 0;
    for (size_t offset = 0; offset < frame.length; offset += kBytesPerLine) {
        size_t written = 0;
        mbedtls_base64_encode(line, sizeof(line), &written, frame.data + offset,
                              std::min(kBytesPerLine, frame.length - offset));
        printf("%.*s\n", static_cast<int>(written), line);
        if (++lines % kLinesPerYield == 0) {
            vTaskDelay(1);
        }
    }
    printf("-----END JPEG-----\n");
    fflush(stdout);
}

static struct {
    struct arg_lit* image;
    struct arg_end* end;
} inferArgs;

static const esp_console_cmd_t cmds[] = {
    {
        .command = "capture",
        .help = "Capture a frame and print it as base64 encoded JPEG",
        .hint = nullptr,
        .func = [](int argc, char** argv) {
            const esp_err_t err = ScannerController.manualScan(false, [](const Camera::FrameData& frame,
                                                                        const auto&, const auto&) {
                printFrameInfo(frame);
                printFrameBase64(frame);
            });
            if (err != ESP_OK) {
                printf("Capture failed: %s\n", esp_err_to_name(err));
                return 1;
            }
            return 0;
        },
    },
    {
        .command = "infer",
        .help = "Capture a frame, run the classifier on it and print the results",
        .hint = nullptr,
        .func = [](int argc, char** argv) {
            if (arg_parse(argc, argv, reinterpret_cast<void**>(&inferArgs)) != 0) {
                arg_print_errors(stderr, inferArgs.end, argv[0]);
                return 1;
            }
            const bool printImage = inferArgs.image->count > 0;

            const int64_t start = esp_timer_get_time();
            const esp_err_t err = ScannerController.manualScan(true, [printImage, start](
                    const Camera::FrameData& frame, const std::optional<CameraCommunication::ScanResult>& result,
                    const std::vector<float>& scores) {
                const int64_t elapsed = esp_timer_get_time() - start;
                printFrameInfo(frame);
                if (printImage) {
                    printFrameBase64(frame);
                }
                if (!result) {
                    printf("Inference failed\n");
                    return;
                }
                printf("Capture + inference took %lld ms\n", elapsed / 1000);
                printf("Result: %s (%u) with confidence %.3f\n", kLabels[result->resultId],
                       result->resultId, result->confidence);
                for (size_t i = 0; i < scores.size(); ++i) {
                    printf("\t%s: %.3f\n", kLabels[i], scores[i]);
                }
            });
            if (err != ESP_OK) {
                printf("Capture failed: %s\n", esp_err_to_name(err));
                return 1;
            }
            return 0;
        },
        .argtable = &inferArgs,
    },
};

extern "C" void app_main() {
    esp_gmf_app_cli_init("cmd> ", [] {
        inferArgs.image = arg_lit0("i", "image", "Also print the classified frame as base64 encoded JPEG");
        inferArgs.end = arg_end(1);
        for (const auto& cmd : cmds) {
            ESP_ERROR_CHECK(esp_console_cmd_register(&cmd));
        }
    });

    ScannerController.init();
}
