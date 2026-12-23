#pragma once
#include <array>
#include <cstdint>
#include <functional>
#include <stdexcept>
#include <esp_camera.h>
#include <FlightTypes.generated.hpp>

#include "CameraCommunication.hpp"

// Seeed XIAO ESP32S3 Sense PIN Map
// GPIO 26-37 are taken by flash/octal PSRAM, GPIO 47/48 by the camera (not usable for I2C)
#define CAM_PIN_PWDN    -1 //power down is not used
#define CAM_PIN_RESET   -1 //software reset will be performed
#define CAM_PIN_XCLK    10
#define CAM_PIN_SIOD    40
#define CAM_PIN_SIOC    39

#define CAM_PIN_D7      48
#define CAM_PIN_D6      11
#define CAM_PIN_D5      12
#define CAM_PIN_D4      14
#define CAM_PIN_D3      16
#define CAM_PIN_D2      18
#define CAM_PIN_D1      17
#define CAM_PIN_D0      15
#define CAM_PIN_VSYNC   38
#define CAM_PIN_HREF    47
#define CAM_PIN_PCLK    13

/// Everything that belongs to one physical camera module: the sensor, the capture size and the lens.
/// width/height must match frameSize, and frameSize must use the full sensor area (4:3 on both
/// sensors), otherwise diagonalFovDeg no longer describes the image (16:9 sizes on the OV5640 crop).
struct CameraModule {
    const char* name;
    uint16_t sensorPid;     ///< expected sensor ID, checked in Camera::init()
    framesize_t frameSize;
    const char* frameSizeName; ///< name of frameSize as reported in CameraInfo (e.g. "UXGA")
    int width;
    int height;
    float diagonalFovDeg;   ///< from the module/lens datasheet, not the sensor
};

// Module selected in Kconfig (Camera -> Camera module)
#if CONFIG_CAMERA_MODULE_XIAO_OV2640
inline constexpr CameraModule cameraModule{
    .name = "XIAO ESP32S3 Sense OV2640",
    .sensorPid = OV2640_PID,
    .frameSize = FRAMESIZE_UXGA,
    .frameSizeName = "UXGA",
    .width = 1600,
    .height = 1200,
    .diagonalFovDeg = 90.0f,
};
#elif CONFIG_CAMERA_MODULE_OV5640
inline constexpr CameraModule cameraModule{
    .name = "OV5640",
    .sensorPid = OV5640_PID,
    .frameSize = FRAMESIZE_QSXGA,
    .frameSizeName = "QSXGA",
    .width = 2560,
    .height = 1920,
    .diagonalFovDeg = 120.0f,
};
#else
#error "No camera module selected in Kconfig (Camera -> Camera module)"
#endif

class Camera {
public:
    Camera();
    ~Camera() = delete;
    Camera(const Camera&) = delete;

    struct FrameData {
        uint8_t* data;
        size_t length;
        size_t width;
        size_t height;
        pixformat_t format;

        struct Pixel {
            uint8_t r;
            uint8_t g;
            uint8_t b;
        };
        /// Bytes per pixel for raw formats, 0 for compressed/unsupported ones (e.g. JPEG)
        [[nodiscard]] size_t bytesPerPixel() const {
            switch (format) {
                case PIXFORMAT_GRAYSCALE: return 1;
                case PIXFORMAT_RGB565:
                case PIXFORMAT_YUV422:    return 2;
                case PIXFORMAT_RGB888:    return 3;
                default:                  return 0;
            }
        }

        /// Bounds- and format-checked access to the pixel at column x, row y, converted to RGB888.
        /// Throws std::out_of_range for invalid coordinates and std::logic_error for formats
        /// without random access (JPEG).
        [[nodiscard]] Pixel at(size_t x, size_t y) const {
            const size_t bpp = bytesPerPixel();
            if (bpp == 0) {
                throw std::logic_error("FrameData::at: pixel format does not support random access");
            }
            if (x >= width || y >= height || (y * width + x + 1) * bpp > length) {
                throw std::out_of_range("FrameData::at: pixel coordinate out of range");
            }
            return (*this)[x, y];
        }

        /// Unchecked access to the pixel at column x, row y, converted to RGB888.
        /// Use at() if the coordinates/format are not guaranteed to be valid.
        [[nodiscard]] Pixel operator[](size_t x, size_t y) const {
            const size_t offset = (y * width + x) * bytesPerPixel();
            const uint8_t* p = data + offset;

            switch (format) {
                case PIXFORMAT_GRAYSCALE:
                    return {p[0], p[0], p[0]};
                case PIXFORMAT_RGB565: {
                    // esp32-camera stores RGB565 big-endian (high byte first)
                    const uint16_t c = static_cast<uint16_t>(p[0] << 8 | p[1]);
                    const auto r5 = static_cast<uint8_t>((c >> 11) & 0x1F);
                    const auto g6 = static_cast<uint8_t>((c >> 5) & 0x3F);
                    const auto b5 = static_cast<uint8_t>(c & 0x1F);
                    // scale to 8 bit, replicating high bits into the low bits
                    return {
                        static_cast<uint8_t>(r5 << 3 | r5 >> 2),
                        static_cast<uint8_t>(g6 << 2 | g6 >> 4),
                        static_cast<uint8_t>(b5 << 3 | b5 >> 2)
                    };
                }
                case PIXFORMAT_RGB888:
                    // esp32-camera uses BGR byte order for RGB888 buffers
                    return {p[2], p[1], p[0]};
                case PIXFORMAT_YUV422: {
                    // YUYV: each pixel pair shares U and V -> [Y0 U Y1 V]
                    const uint8_t* pair = data + (offset & ~static_cast<size_t>(3));
                    return yuvToRgb(p[0], pair[1], pair[3]);
                }
                default:
                    return {0, 0, 0};
            }
        }

    private:
        static uint8_t clamp(int v) {
            return static_cast<uint8_t>(v < 0 ? 0 : (v > 255 ? 255 : v));
        }

        // BT.601 integer conversion
        static Pixel yuvToRgb(uint8_t y, uint8_t u, uint8_t v) {
            const int c = y - 16;
            const int d = u - 128;
            const int e = v - 128;
            return {
                clamp((298 * c + 409 * e + 128) >> 8),
                clamp((298 * c - 100 * d - 208 * e + 128) >> 8),
                clamp((298 * c + 516 * d + 128) >> 8)
            };
        }
    };
private:
    constexpr static const char* TAG = "Camera";
    camera_config_t camera_config = {
        .pin_pwdn = CAM_PIN_PWDN,
        .pin_reset = CAM_PIN_RESET,
        .pin_xclk = CAM_PIN_XCLK,
        .pin_sccb_sda = CAM_PIN_SIOD,
        .pin_sccb_scl = CAM_PIN_SIOC,

        .pin_d7 = CAM_PIN_D7,
        .pin_d6 = CAM_PIN_D6,
        .pin_d5 = CAM_PIN_D5,
        .pin_d4 = CAM_PIN_D4,
        .pin_d3 = CAM_PIN_D3,
        .pin_d2 = CAM_PIN_D2,
        .pin_d1 = CAM_PIN_D1,
        .pin_d0 = CAM_PIN_D0,
        .pin_vsync = CAM_PIN_VSYNC,
        .pin_href = CAM_PIN_HREF,
        .pin_pclk = CAM_PIN_PCLK,

        .xclk_freq_hz = 20000000,
        .ledc_timer = LEDC_TIMER_0,
        .ledc_channel = LEDC_CHANNEL_0,

        .pixel_format = PIXFORMAT_JPEG, //YUV422,GRAYSCALE,RGB565,JPEG
        .frame_size = cameraModule.frameSize,
        //QQVGA-UXGA, For ESP32, do not use sizes above QVGA when not JPEG. The performance of the ESP32-S series has improved a lot, but JPEG mode always gives better frame rates.

        .jpeg_quality = CONFIG_CAMERA_JPEG_QUALITY, //0-63, for OV series camera sensors, lower number means higher quality
        .fb_count = 1, //When jpeg mode is used, if fb_count more than one, the driver will work in continuous mode.
        .grab_mode = CAMERA_GRAB_WHEN_EMPTY, //CAMERA_GRAB_LATEST. Sets when buffers should be filled
        .jpeg_buffer_size = 0 //Set to a custom size in bytes for JPEG mode, or 0 to use the default size
    };
public:
    esp_err_t init();

    esp_err_t captureFrame(const std::function<void(FrameData)>& callback);

    [[nodiscard]] std::array<Coordinate, 4> getFrustumCorners(const CameraCommunication::ScanRequest& request);

    [[nodiscard]] float getFOV() const {
        return cameraModule.diagonalFovDeg;
    }

    /**
     * Describe the selected camera module and its capture settings for the flight controller (CAMERA_INFO).
     * mountTiltDeg is left at 0, the mount tilt is configured on the flight controller.
     * @return the info, initialized is false until init() succeeded
     */
    [[nodiscard]] CameraInfo getInfo() const;

private:
    bool initialized = false;

    void processImage(const camera_fb_t* frame, const std::function<void(FrameData)>& callback);
};
