#pragma once
#include <functional>
#include <optional>
#include <string>

#include "esp_err.h"
#include <vector>

#include "Camera.hpp"
#include "CameraCommunication.hpp"

#include "esp_log.h"
#include "esp_timer.h"
#include "inference.h"
#include "model_data.h"
#include "tensorflow/lite/micro/micro_interpreter.h"
#include "tensorflow/lite/schema/schema_generated.h"
#include "tensorflow/lite/micro/micro_mutable_op_resolver.h"

class CNN {
public:
    CNN();
    ~CNN() = delete;
private:
    const char * TAG = "CNN";
    static constexpr size_t kArenaSize = 300 * 1024;

    const tflite::Model* model = nullptr;
    ModelOpResolver micro_mutable_op_resolver;
    tflite::MicroInterpreter* interpreter;

    TfLiteTensor* input = nullptr;
    TfLiteTensor* output = nullptr;

    uint8_t* tensor_arena = nullptr;

    esp_err_t loadModel();


    std::vector<std::string> labels;


public:
    esp_err_t init();

    /**
     * The full metadata of the embedded model (model::kMetadata), stamped with the current time
     */
    CNNClassifierMetadata getFullMetadata() const;

    /**
     * Classify a camera frame: decode it if it is a JPEG, center crop it to a square, resize it to the model input
     * (like the training preprocessing) and run inference.
     * Not thread safe, the model input and the decode buffer are shared between calls.
     * @param frame frame from Camera::captureFrame, JPEG or a raw format supported by FrameData
     * @return result with resultId = class index into kLabels and its confidence, area is left default
     *         (it depends on the scan request, not the image). std::nullopt if decoding or inference failed.
     * @param scores if not null, set to the score of every label (indexed like kLabels) on success
     */
    std::optional<CameraCommunication::ScanResult> classify(const Camera::FrameData& frame,
                                                            std::vector<float>* scores = nullptr);

private:

    int8_t quantize_input(float x);

    float output_value(int i);

    bool inference_run(Prediction* top, float* all_scores);

    using PixelAccessor = std::function<Camera::FrameData::Pixel(size_t x, size_t y)>;

    /**
     * Fill the input tensor from an image of the given size: crop a centered square and resize it bilinearly
     * @param pixelAt returns the RGB pixel at column x, row y, x < width, y < height
     */
    void fill_input(const PixelAccessor& pixelAt, size_t width, size_t height);

    /**
     * Decode a JPEG to RGB888 into decode_buffer, downscaled as far as possible while staying at least as large as the
     * model input
     * @param width set to the width of the decoded image
     * @param height set to the height of the decoded image
     * @return ESP_OK on success
     */
    esp_err_t decode_jpeg(const Camera::FrameData& frame, size_t* width, size_t* height);

    // RGB888 output of decode_jpeg, grown on demand
    uint8_t* decode_buffer = nullptr;
    size_t decode_buffer_size = 0;
};
