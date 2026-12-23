//
// Created by Tom Arlt on 22.10.26.
//

#include "Camera.hpp"
#include "GroundIntersectionBoundingBox.hpp"

#include <cmath>
#include <glm/trigonometric.hpp>

#include "esp_log.h"
#include "soc/gpio_num.h"
#include "driver/gpio.h"


Camera::Camera() {
}

esp_err_t Camera::init() {
    //power up the camera if PWDN pin is defined
    if(CAM_PIN_PWDN != -1){
        gpio_set_direction((gpio_num_t)CAM_PIN_PWDN, GPIO_MODE_OUTPUT);
        gpio_set_level((gpio_num_t)CAM_PIN_PWDN, 0);
    }

    //initialize the camera
    esp_err_t err = esp_camera_init(&camera_config);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "Camera Init Failed");
        return err;
    }

    // The FOV and frame size of the selected module belong to one sensor; a different one would
    // make the ground footprint wrong without any other visible error.
    const sensor_t* sensor = esp_camera_sensor_get();
    if (sensor == nullptr) {
        ESP_LOGE(TAG, "Camera sensor not available after init");
        esp_camera_deinit();
        return ESP_ERR_INVALID_STATE;
    }
    if (sensor->id.PID != cameraModule.sensorPid) {
        ESP_LOGE(TAG, "Detected sensor PID 0x%04x, but Kconfig selects module %s (PID 0x%04x)",
                 sensor->id.PID, cameraModule.name, cameraModule.sensorPid);
        esp_camera_deinit();
        return ESP_ERR_NOT_SUPPORTED;
    }
    ESP_LOGI(TAG, "Camera module %s (PID 0x%04x, %dx%d, %.0f deg diagonal FOV) initialized",
             cameraModule.name, sensor->id.PID, cameraModule.width, cameraModule.height,
             static_cast<double>(cameraModule.diagonalFovDeg));

    initialized = true;
    return ESP_OK;
}

namespace {
    const char* pixelFormatName(pixformat_t format) {
        switch (format) {
            case PIXFORMAT_RGB565:    return "RGB565";
            case PIXFORMAT_YUV422:    return "YUV422";
            case PIXFORMAT_YUV420:    return "YUV420";
            case PIXFORMAT_GRAYSCALE: return "GRAYSCALE";
            case PIXFORMAT_JPEG:      return "JPEG";
            case PIXFORMAT_RGB888:    return "RGB888";
            case PIXFORMAT_RAW:       return "RAW";
            case PIXFORMAT_RGB444:    return "RGB444";
            case PIXFORMAT_RGB555:    return "RGB555";
            default:                  return "UNKNOWN";
        }
    }
}

CameraInfo Camera::getInfo() const {
    // Same split of the diagonal FOV by the aspect ratio as GroundIntersectionBoundingBox::calculateGroundCorners
    const auto width = static_cast<float>(cameraModule.width);
    const auto height = static_cast<float>(cameraModule.height);
    const float diagonal = std::hypot(width, height);
    const float tanHalfDiagonal = std::tan(glm::radians(cameraModule.diagonalFovDeg) / 2.0f);

    CameraInfo info;
    info.initialized = initialized;
    info.moduleName = cameraModule.name;
    info.sensorPid = cameraModule.sensorPid;
    info.frameSize = cameraModule.frameSizeName;
    info.width = cameraModule.width;
    info.height = cameraModule.height;
    info.pixelFormat = pixelFormatName(camera_config.pixel_format);
    info.jpegQuality = camera_config.jpeg_quality;
    info.diagonalFovDeg = cameraModule.diagonalFovDeg;
    info.horizontalFovDeg = glm::degrees(2.0f * std::atan(tanHalfDiagonal * width / diagonal));
    info.verticalFovDeg = glm::degrees(2.0f * std::atan(tanHalfDiagonal * height / diagonal));
    info.maxGroundDistanceM = CONFIG_CAMERA_MAX_DISTANCE;
    return info;
}

esp_err_t Camera::captureFrame(const std::function<void(FrameData)>& callback) {
    // Capture a frame
    camera_fb_t *fb = esp_camera_fb_get();
    if (!fb) {
        ESP_LOGE(TAG, "Camera capture failed");
        return ESP_ERR_INVALID_STATE;
    }

     processImage(fb, callback);

    esp_camera_fb_return(fb);
    // Return the frame buffer pointer
    return ESP_OK;
}

void Camera::processImage(const camera_fb_t* frame, const std::function<void(FrameData)>& callback) {
    FrameData frameData{
        .data = frame->buf,
        .length = frame->len,
        .width = frame->width,
        .height = frame->height,
        .format = frame->format
    };

    // Call the callback function with the processed image data
    callback(frameData);

}

std::array<Coordinate, 4> Camera::getFrustumCorners(const CameraCommunication::ScanRequest& request) {
    static constexpr GroundIntersectionBoundingBox::CameraOptics optics{
        .diagonalFovDeg = cameraModule.diagonalFovDeg,
        .imageWidth = cameraModule.width,
        .imageHeight = cameraModule.height,
        .maxGroundDistance = static_cast<float>(CONFIG_CAMERA_MAX_DISTANCE)
    };
    return GroundIntersectionBoundingBox::calculateGroundCorners(request, optics);
}
