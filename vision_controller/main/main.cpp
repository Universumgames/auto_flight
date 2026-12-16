#include <algorithm>
#include <cctype>
#include <cstdio>
#include <fcntl.h>
#include <optional>
#include <string>
#include <unistd.h>
#include <vector>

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

static void printClassification(const std::optional<CameraCommunication::ScanResult>& result,
                                const std::vector<float>& scores) {
    if (!result) {
        printf("Inference failed\n");
        return;
    }
    const int top = result->topClass();
    if (top < 0) {
        printf("Result: no class probabilities\n");
    } else {
        printf("Result: %s (%d) with confidence %.3f\n", kLabels[top], top, result->classProbabilities[top]);
    }
    for (size_t i = 0; i < scores.size(); ++i) {
        printf("\t%s: %.3f\n", kLabels[i], scores[i]);
    }
}

/**
 * Lines a sender may send before waiting for the next "ACK <lines>" of infer_b64 --ack. 16 lines of 128 base64
 * characters are about 2 KB, half the console RX buffer, so a window always fits with room for longer lines or
 * leftover input, and the acks are rare enough that the round trips barely slow down the transfer.
 */
constexpr unsigned kAckLines = 16;
static_assert(kAckLines * (128 + 2) <= APP_CLI_RX_BUFFER_SIZE, "an ack window has to fit into the RX buffer");

/**
 * Read base64 from the console until a -----END JPEG----- line, an empty line after data or Ctrl-D.
 * Lines starting with '-' (the BEGIN/END markers of printFrameBase64) and characters outside the base64 alphabet are
 * skipped, so a single long line works as well as the wrapped output of `capture`.
 * The input is read raw, bypassing linenoise, whose line length limit is far too short for an image.
 * @param ack print "ACK <lines received>" after every kAckLines non empty lines (markers included) unless the input
 *            is complete, so a program sending the image can wait for it instead of overflowing the RX buffer
 * @return the base64 characters, std::nullopt if aborted with Ctrl-C
 */
static std::optional<std::string> readBase64FromConsole(bool ack) {
    const int fd = fileno(stdin);
    // The REPL may have switched stdin to non blocking
    const int flags = fcntl(fd, F_GETFL);
    fcntl(fd, F_SETFL, flags & ~O_NONBLOCK);

    std::string base64;
    std::string marker;
    bool inMarker = false;
    bool lineEmpty = true;
    bool previousCR = false;
    unsigned lines = 0;
    std::optional<bool> completed;
    char buffer[256];
    while (!completed) {
        const ssize_t n = read(fd, buffer, sizeof(buffer));
        if (n <= 0) {
            vTaskDelay(1);
            continue;
        }
        for (ssize_t i = 0; i < n && !completed; ++i) {
            const char c = buffer[i];
            // CRLF counts as a single line break, otherwise it would look like an empty line
            const bool skip = previousCR && c == '\n';
            previousCR = c == '\r';
            if (skip) {
                continue;
            }

            if (c == 0x03) {
                completed = false;
            } else if (c == 0x04) {
                completed = true;
            } else if (c == '\r' || c == '\n') {
                if (inMarker ? marker.find("END") != std::string::npos : lineEmpty && !base64.empty()) {
                    completed = true;
                } else if (ack && (inMarker || !lineEmpty) && ++lines % kAckLines == 0) {
                    printf("ACK %u\n", lines);
                    fflush(stdout);
                }
                inMarker = false;
                marker.clear();
                lineEmpty = true;
            } else if (inMarker || (lineEmpty && c == '-')) {
                inMarker = true;
                if (marker.size() < 64) {
                    marker += c;
                }
            } else {
                lineEmpty = false;
                if (isalnum(static_cast<unsigned char>(c)) || c == '+' || c == '/' || c == '=') {
                    base64 += c;
                }
            }
        }
    }

    fcntl(fd, F_SETFL, flags);
    if (!*completed) {
        return std::nullopt;
    }
    return base64;
}

static struct {
    struct arg_lit* image;
    struct arg_end* end;
} inferArgs;

static struct {
    struct arg_lit* ack;
    struct arg_end* end;
} inferB64Args;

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
                printf("Capture + inference took %lld ms\n", elapsed / 1000);
                printClassification(result, scores);
            });
            if (err != ESP_OK) {
                printf("Capture failed: %s\n", esp_err_to_name(err));
                return 1;
            }
            return 0;
        },
        .argtable = &inferArgs,
    },
    {
        .command = "infer_b64",
        .help = "Read a base64 encoded JPEG from the console and run the classifier on it. "
                "End the input with a -----END JPEG----- line, an empty line or Ctrl-D, abort with Ctrl-C",
        .hint = nullptr,
        .func = [](int argc, char** argv) {
            if (arg_parse(argc, argv, reinterpret_cast<void**>(&inferB64Args)) != 0) {
                arg_print_errors(stderr, inferB64Args.end, argv[0]);
                return 1;
            }
            const bool ack = inferB64Args.ack->count > 0;
            if (ack) {
                printf("Paste the base64 JPEG, acking every %u lines:\n", kAckLines);
            } else {
                printf("Paste the base64 JPEG:\n");
            }
            fflush(stdout);
            const auto base64 = readBase64FromConsole(ack);
            if (!base64) {
                printf("Aborted\n");
                return 1;
            }

            const auto* encoded = reinterpret_cast<const unsigned char*>(base64->data());
            size_t length = 0;
            // Called without output buffer it only reports the decoded length
            mbedtls_base64_decode(nullptr, 0, &length, encoded, base64->size());
            std::vector<uint8_t> jpeg(length);
            if (length == 0 ||
                mbedtls_base64_decode(jpeg.data(), jpeg.size(), &length, encoded, base64->size()) != 0) {
                printf("Invalid base64 input (%u chars)\n", static_cast<unsigned>(base64->size()));
                return 1;
            }
            printf("Received %u bytes of JPEG\n", static_cast<unsigned>(length));

            // The classifier reads the dimensions from the JPEG header
            const Camera::FrameData frame{
                .data = jpeg.data(),
                .length = length,
                .width = 0,
                .height = 0,
                .format = PIXFORMAT_JPEG,
            };
            std::vector<float> scores;
            const int64_t start = esp_timer_get_time();
            const auto result = ScannerController.classifyFrame(frame, &scores);
            printf("Inference took %lld ms\n", (esp_timer_get_time() - start) / 1000);
            printClassification(result, scores);
            return result ? 0 : 1;
        },
        .argtable = &inferB64Args,
    },
};

extern "C" void app_main() {
    esp_gmf_app_cli_init("cmd> ", [] {
        inferArgs.image = arg_lit0("i", "image", "Also print the classified frame as base64 encoded JPEG");
        inferArgs.end = arg_end(1);
        inferB64Args.ack = arg_lit0("a", "ack", "Acknowledge received lines with \"ACK <lines>\" now and then, "
                                               "for programs sending the image");
        inferB64Args.end = arg_end(1);
        for (const auto& cmd : cmds) {
            ESP_ERROR_CHECK(esp_console_cmd_register(&cmd));
        }
    });

    ScannerController.init();
}
