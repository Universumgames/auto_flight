#include "CNN.hpp"

#include <model_data.h>

#include "esp_heap_caps.h"
#include "esp_log.h"
#include "jpeg_decoder.h"
#include "tensorflow/lite/micro/micro_interpreter.h"

#include <algorithm>
#include <cmath>
#include <ctime>

CNN::CNN() {}

esp_err_t CNN::init() {
    esp_err_t err = loadModel();
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "Failed to load model");
        return err;
    }

    return ESP_OK;
}

esp_err_t CNN::loadModel() {
    labels = std::vector<std::string>(kLabels, kLabels + kNumLabels);

    model = tflite::GetModel(g_model);
    if (model->version() != TFLITE_SCHEMA_VERSION) {
        ESP_LOGE(TAG, "Schema version %lu != supported %d",
                 (unsigned long)model->version(), TFLITE_SCHEMA_VERSION);
        return ESP_ERR_INVALID_VERSION;
    }

    if (registerModelOps(micro_mutable_op_resolver) != kTfLiteOk) {
        ESP_LOGE(TAG, "Failed to register the model's ops");
        return ESP_ERR_INVALID_STATE;
    }

    tensor_arena = (uint8_t*)heap_caps_aligned_alloc(16, kArenaSize, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    if (tensor_arena == nullptr) {
        ESP_LOGW(TAG, "Failed to allocate tensor arena of size %d in RAM", kArenaSize);
        tensor_arena = (uint8_t*)heap_caps_aligned_alloc(16, kArenaSize, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
        if (tensor_arena == nullptr) {
            ESP_LOGE(TAG, "Failed to allocate tensor arena of size %d in SPIRAM", kArenaSize);
            return ESP_ERR_NO_MEM;
        }
    }

    interpreter = new tflite::MicroInterpreter(model, micro_mutable_op_resolver, tensor_arena, kArenaSize);
    if (interpreter == nullptr) {
        ESP_LOGE(TAG, "Failed to create interpreter");
        return ESP_ERR_NO_MEM;
    }

    TfLiteStatus allocate_status = interpreter->AllocateTensors();
    if (allocate_status != kTfLiteOk) {
        ESP_LOGE(TAG, "Failed to allocate tensors");
        return ESP_ERR_NO_MEM;
    }

    ESP_LOGI(TAG, "Arena used: %u / %u bytes", (unsigned) interpreter->arena_used_bytes(), (unsigned) kArenaSize);

    input = interpreter->input(0);
    output = interpreter->output(0);

    // 6) Print what the model expects. Compare with Python's get_input_details()
    ESP_LOGI(TAG, "Input : type=%d dims=[%d,%d,%d,%d] scale=%f zp=%ld",
             input->type, input->dims->data[0], input->dims->data[1],
             input->dims->data[2], input->dims->data[3],
             input->params.scale, (long)input->params.zero_point);
    ESP_LOGI(TAG, "Output: type=%d elements=%d scale=%f zp=%ld",
             output->type, output->dims->data[output->dims->size - 1],
             output->params.scale, (long)output->params.zero_point);


    const int n_out = output->dims->data[output->dims->size - 1];
    if (n_out != kNumLabels && !(n_out == 1 && kNumLabels == 2)) {
        ESP_LOGE(TAG, "Model has %d outputs but %d labels", n_out, kNumLabels);
        return ESP_ERR_INVALID_STATE;
    }

    // fill_input writes NHWC with 1 or 3 channels
    if (input->dims->size != 4 || (input->dims->data[3] != 1 && input->dims->data[3] != 3) ||
        (input->type != kTfLiteInt8 && input->type != kTfLiteFloat32)) {
        ESP_LOGE(TAG, "Unsupported model input, expected int8/float32 NHWC with 1 or 3 channels");
        return ESP_ERR_INVALID_STATE;
    }

    return ESP_OK;
}

int8_t CNN::quantize_input(float x) {
    // q = x / scale + zero_point, clamped to int8
    int32_t q = (int32_t)lroundf(x / input->params.scale) + input->params.zero_point;
    if (q < -128) q = -128;
    if (q >  127) q =  127;
    return (int8_t)q;
}

float CNN::output_value(int i) {
    if (output->type == kTfLiteInt8)   // dequantize: (q - zero_point) * scale
        return (output->data.int8[i] - output->params.zero_point) * output->params.scale;
    if (output->type == kTfLiteFloat32)
        return output->data.f[i];
    return 0.f;
}

bool CNN::inference_run(Prediction* top, float* all_scores)  {
    const int64_t t0 = esp_timer_get_time();
    if (interpreter->Invoke() != kTfLiteOk) {
        ESP_LOGE(TAG, "Invoke() failed");
        return false;
    }
    const int64_t dt = esp_timer_get_time() - t0;

    const int n_out = output->dims->data[output->dims->size - 1];

    if (n_out == 1) {
        // Binary model with a single sigmoid output: p = P(class 1)
        float p = output_value(0);
        if (all_scores) { all_scores[0] = 1.f - p; all_scores[1] = p; }
        top->index = p >= 0.5f ? 1 : 0;
        top->confidence = p >= 0.5f ? p : 1.f - p;
    } else {
        // Softmax: pick the max (argmax)
        int best = 0; float best_v = output_value(0);
        for (int i = 0; i < n_out; ++i) {
            float v = output_value(i);
            if (all_scores) all_scores[i] = v;
            if (v > best_v) { best_v = v; best = i; }
        }
        top->index = best;
        top->confidence = best_v;
    }
    top->label = kLabels[top->index];
    ESP_LOGD(TAG, "Invoke took %lld ms", dt / 1000);
    return true;
}

CNNClassifierMetadata CNN::getFullMetadata() const {
    CNNClassifierMetadata metadata = ::model::kMetadata;
    metadata.timestamp = time(nullptr);
    return metadata;
}

std::optional<CameraCommunication::ScanResult> CNN::classify(const Camera::FrameData& frame,
                                                             std::vector<float>* scores) {
    if (interpreter == nullptr) {
        ESP_LOGE(TAG, "classify called before successful init");
        return std::nullopt;
    }

    if (frame.format == PIXFORMAT_JPEG) {
        size_t width = 0, height = 0;
        if (decode_jpeg(frame, &width, &height) != ESP_OK) {
            return std::nullopt;
        }
        // tjpgd writes RGB888 as R, G, B
        const uint8_t* rgb = decode_buffer;
        fill_input([rgb, width](size_t x, size_t y) {
            const uint8_t* p = rgb + (y * width + x) * 3;
            return Camera::FrameData::Pixel{p[0], p[1], p[2]};
        }, width, height);
    } else {
        if (frame.bytesPerPixel() == 0 || frame.width * frame.height * frame.bytesPerPixel() > frame.length) {
            ESP_LOGE(TAG, "Unsupported frame: format=%d %ux%u length=%u", frame.format,
                     (unsigned)frame.width, (unsigned)frame.height, (unsigned)frame.length);
            return std::nullopt;
        }
        fill_input([&frame](size_t x, size_t y) { return frame[x, y]; }, frame.width, frame.height);
    }

    Prediction top{};
    // inference_run writes kNumLabels scores, also for a single sigmoid output
    std::vector<float> allScores(scores ? kNumLabels : 0);
    if (!inference_run(&top, scores ? allScores.data() : nullptr)) {
        return std::nullopt;
    }
    if (scores) {
        *scores = std::move(allScores);
    }
    ESP_LOGI(TAG, "Classified as %s (%d) with confidence %.3f", top.label, top.index, top.confidence);

    CameraCommunication::ScanResult result;
    result.resultId = static_cast<uint8_t>(top.index);
    result.confidence = top.confidence;
    return result;
}

void CNN::fill_input(const PixelAccessor& pixelAt, size_t width, size_t height) {
    // NHWC input, see the dims check in loadModel
    const int outH = input->dims->data[1];
    const int outW = input->dims->data[2];
    const int channels = input->dims->data[3];

    // Center square crop, like image_dataset_from_directory(crop_to_aspect_ratio=True) in training
    const size_t side = std::min(width, height);
    const size_t x0 = (width - side) / 2;
    const size_t y0 = (height - side) / 2;
    const float scaleX = static_cast<float>(side) / outW;
    const float scaleY = static_cast<float>(side) / outH;

    // Bilinear sampling with half pixel centers, like tf.image.resize
    auto sourceCoord = [](int dst, float scale, size_t size, size_t* lo, size_t* hi, float* frac) {
        float src = (dst + 0.5f) * scale - 0.5f;
        src = std::clamp(src, 0.f, static_cast<float>(size - 1));
        *lo = static_cast<size_t>(src);
        *hi = std::min(*lo + 1, size - 1);
        *frac = src - *lo;
    };

    for (int oy = 0; oy < outH; ++oy) {
        size_t yLo, yHi;
        float fy;
        sourceCoord(oy, scaleY, side, &yLo, &yHi, &fy);
        for (int ox = 0; ox < outW; ++ox) {
            size_t xLo, xHi;
            float fx;
            sourceCoord(ox, scaleX, side, &xLo, &xHi, &fx);

            const auto p00 = pixelAt(x0 + xLo, y0 + yLo);
            const auto p10 = pixelAt(x0 + xHi, y0 + yLo);
            const auto p01 = pixelAt(x0 + xLo, y0 + yHi);
            const auto p11 = pixelAt(x0 + xHi, y0 + yHi);
            auto lerp = [fx, fy](uint8_t a, uint8_t b, uint8_t c, uint8_t d) {
                const float top = a + (b - a) * fx;
                const float bottom = c + (d - c) * fx;
                return top + (bottom - top) * fy;
            };
            const float rgb[3] = {
                lerp(p00.r, p10.r, p01.r, p11.r),
                lerp(p00.g, p10.g, p01.g, p11.g),
                lerp(p00.b, p10.b, p01.b, p11.b),
            };

            const size_t base = (static_cast<size_t>(oy) * outW + ox) * channels;
            for (int c = 0; c < channels; ++c) {
                // A single channel model gets the luma
                const float v = channels == 3 ? rgb[c] : 0.299f * rgb[0] + 0.587f * rgb[1] + 0.114f * rgb[2];
                if (input->type == kTfLiteInt8) {
                    input->data.int8[base + c] = quantize_input(v);
                } else {
                    input->data.f[base + c] = v;
                }
            }
        }
    }
}

esp_err_t CNN::decode_jpeg(const Camera::FrameData& frame, size_t* width, size_t* height) {
    esp_jpeg_image_cfg_t cfg = {
        .indata = frame.data,
        .indata_size = static_cast<uint32_t>(frame.length),
        .out_format = JPEG_IMAGE_FORMAT_RGB888,
        .out_scale = JPEG_IMAGE_SCALE_0,
        .flags = {.swap_color_bytes = 0},
    };
    esp_jpeg_image_output_t info{};
    esp_err_t err = esp_jpeg_get_image_info(&cfg, &info);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "Failed to read JPEG header: %s", esp_err_to_name(err));
        return err;
    }

    // Decode at the smallest size whose short side still covers the model input, tjpgd scales in the DCT for free
    const size_t needed = std::max(input->dims->data[1], input->dims->data[2]);
    const size_t shortSide = std::min(info.width, info.height);
    static constexpr esp_jpeg_image_scale_t scales[] = {
        JPEG_IMAGE_SCALE_1_8, JPEG_IMAGE_SCALE_1_4, JPEG_IMAGE_SCALE_1_2, JPEG_IMAGE_SCALE_0
    };
    static constexpr size_t divisors[] = {8, 4, 2, 1};
    size_t div = 1;
    for (size_t i = 0; i < std::size(scales); ++i) {
        if (shortSide / divisors[i] >= needed) {
            cfg.out_scale = scales[i];
            div = divisors[i];
            break;
        }
    }
    *width = info.width / div;
    *height = info.height / div;

    const size_t size = *width * *height * 3;
    if (size > decode_buffer_size) {
        heap_caps_free(decode_buffer);
        decode_buffer = static_cast<uint8_t*>(heap_caps_malloc(size, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
        if (decode_buffer == nullptr) {
            decode_buffer_size = 0;
            ESP_LOGE(TAG, "Failed to allocate JPEG decode buffer of %u bytes", (unsigned)size);
            return ESP_ERR_NO_MEM;
        }
        decode_buffer_size = size;
    }

    cfg.outbuf = decode_buffer;
    cfg.outbuf_size = static_cast<uint32_t>(decode_buffer_size);
    esp_jpeg_image_output_t out{};
    err = esp_jpeg_decode(&cfg, &out);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "Failed to decode JPEG: %s", esp_err_to_name(err));
        return err;
    }
    ESP_LOGD(TAG, "Decoded %ux%u JPEG at 1/%u to %ux%u", info.width, info.height, (unsigned)div,
             (unsigned)*width, (unsigned)*height);
    return ESP_OK;
}
