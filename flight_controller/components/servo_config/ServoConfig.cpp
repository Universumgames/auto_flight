#include "ServoConfig.hpp"

#include <algorithm>
#include <cmath>
#include <optional>

#include "esp_log.h"

#ifndef NATIVE_BUILD
#include "nvs.h"
#include "nvs_flash.h"
#endif

static ServoConfigClass* servoConfigClass = nullptr;

ServoConfigClass& ServoConfig = ServoConfigClass::getInstance();

namespace {
    constexpr const char* TAG = "ServoConfig";

    constexpr int32_t COMMAND_MIN = -100;
    constexpr int32_t COMMAND_MAX = 100;

    /// Index into the calibration array, nullopt for unknown servos
    std::optional<size_t> indexOf(const ControlCommand servo) {
        switch (servo) {
        case ControlCommand::THRUST: return 0;
        case ControlCommand::PITCH: return 1;
        case ControlCommand::RUDDER: return 2;
        case ControlCommand::AILERON_DIFF: return 3;
        default: return std::nullopt;
        }
    }

    ServoCalibration defaultCalibration(const ControlCommand servo) {
        ServoCalibration calibration;
        calibration.type = servo;
        calibration.min = COMMAND_MIN;
        calibration.max = COMMAND_MAX;
        calibration.neutral = 0;
        calibration.reverse = false;
        return calibration;
    }

    enum class ReadResult { OK, NOT_FOUND, FAILED };

#ifndef NATIVE_BUILD
    constexpr const char* NVS_NAMESPACE = "servo_config";
    constexpr const char* NVS_KEY = "calibration";

    bool initStorage() {
        esp_err_t err = nvs_flash_init();
        if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
            ESP_LOGW(TAG, "NVS partition is unusable (%s), erasing it", esp_err_to_name(err));
            err = nvs_flash_erase();
            if (err == ESP_OK) err = nvs_flash_init();
        }
        if (err != ESP_OK) {
            ESP_LOGE(TAG, "Failed to initialize NVS: %s", esp_err_to_name(err));
        }
        return err == ESP_OK;
    }

    ReadResult readStorage(std::string& data) {
        nvs_handle_t handle;
        esp_err_t err = nvs_open(NVS_NAMESPACE, NVS_READONLY, &handle);
        if (err == ESP_OK) {
            size_t size = 0; // including the null terminator
            err = nvs_get_str(handle, NVS_KEY, nullptr, &size);
            if (err == ESP_OK) {
                data.resize(size);
                err = nvs_get_str(handle, NVS_KEY, data.data(), &size);
            }
            nvs_close(handle);
        }
        if (err == ESP_ERR_NVS_NOT_FOUND) return ReadResult::NOT_FOUND;
        if (err != ESP_OK) {
            ESP_LOGE(TAG, "Failed to read the servo calibration: %s", esp_err_to_name(err));
            return ReadResult::FAILED;
        }
        data.resize(data.empty() ? 0 : data.size() - 1);
        return ReadResult::OK;
    }

    bool writeStorage(const std::string& data) {
        nvs_handle_t handle;
        esp_err_t err = nvs_open(NVS_NAMESPACE, NVS_READWRITE, &handle);
        if (err == ESP_OK) {
            err = nvs_set_str(handle, NVS_KEY, data.c_str());
            if (err == ESP_OK) err = nvs_commit(handle);
            nvs_close(handle);
        }
        if (err != ESP_OK) {
            ESP_LOGE(TAG, "Failed to save the servo calibration: %s", esp_err_to_name(err));
        }
        return err == ESP_OK;
    }
#else
    // in-memory stand-in for the flash
    std::optional<std::string> nativeStorage;

    bool initStorage() {
        return true;
    }

    ReadResult readStorage(std::string& data) {
        if (!nativeStorage) return ReadResult::NOT_FOUND;
        data = *nativeStorage;
        return ReadResult::OK;
    }

    bool writeStorage(const std::string& data) {
        nativeStorage = data;
        return true;
    }
#endif
}

ServoConfigClass* ServoConfigClass::getInstancePtr() {
    if (!servoConfigClass) {
        servoConfigClass = new ServoConfigClass();
    }
    return servoConfigClass;
}

ServoConfigClass& ServoConfigClass::getInstance() {
    return *getInstancePtr();
}

ServoConfigClass::ServoConfigClass() : calibrations(defaultCalibrations()) {}

ServoConfigClass::Calibrations ServoConfigClass::defaultCalibrations() {
    // same order as indexOf()
    return {
        defaultCalibration(ControlCommand::THRUST),
        defaultCalibration(ControlCommand::PITCH),
        defaultCalibration(ControlCommand::RUDDER),
        defaultCalibration(ControlCommand::AILERON_DIFF),
    };
}

bool ServoConfigClass::init() {
    if (!initStorage()) return false;

    std::string data;
    switch (readStorage(data)) {
    case ReadResult::OK:
        return fromJson(data);
    case ReadResult::NOT_FOUND:
        ESP_LOGI(TAG, "No servo calibration stored, writing the defaults");
        resetToDefaults();
        return save();
    case ReadResult::FAILED:
    default:
        return false;
    }
}

bool ServoConfigClass::load() {
    std::string data;
    return readStorage(data) == ReadResult::OK && fromJson(data);
}

bool ServoConfigClass::save() {
    return writeStorage(toJson());
}

int8_t ServoConfigClass::apply(const ControlCommand servo, const int8_t desired) const {
    const ServoCalibration calibration = getCalibration(servo);

    int32_t value = std::clamp<int32_t>(desired, COMMAND_MIN, COMMAND_MAX);
    if (calibration.reverse) value = -value;

    const int32_t travel = value >= 0
                               ? calibration.max - calibration.neutral
                               : calibration.neutral - calibration.min;
    const float offset = static_cast<float>(value * travel) / static_cast<float>(COMMAND_MAX);
    const long output = calibration.neutral + std::lround(offset);
    return static_cast<int8_t>(std::clamp<long>(output, calibration.min, calibration.max));
}

ServoCalibration ServoConfigClass::getCalibration(const ControlCommand servo) const {
    const auto index = indexOf(servo);
    if (!index) return defaultCalibration(servo);
    std::lock_guard lock(mutex);
    return calibrations[*index];
}

std::vector<ServoCalibration> ServoConfigClass::getCalibrations() const {
    std::lock_guard lock(mutex);
    return {calibrations.begin(), calibrations.end()};
}

bool ServoConfigClass::setCalibration(const ServoCalibration& calibration) {
    if (!isValid(calibration)) {
        ESP_LOGE(TAG, "Rejected invalid calibration: %s", calibration.toString().c_str());
        return false;
    }
    std::lock_guard lock(mutex);
    calibrations[*indexOf(calibration.type)] = calibration;
    return true;
}

void ServoConfigClass::resetToDefaults() {
    std::lock_guard lock(mutex);
    calibrations = defaultCalibrations();
}

bool ServoConfigClass::isValid(const ServoCalibration& calibration) {
    if (!indexOf(calibration.type)) return false;
    // thrust is only commanded in [0, 100], reversing it would turn "more thrust" into less
    if (calibration.type == ControlCommand::THRUST && calibration.reverse) return false;
    return COMMAND_MIN <= calibration.min
        && calibration.min <= calibration.neutral
        && calibration.neutral <= calibration.max
        && calibration.max <= COMMAND_MAX
        && calibration.min < calibration.max;
}

std::string ServoConfigClass::toJson() const {
    return nlohmann::json(getCalibrations()).dump();
}

bool ServoConfigClass::fromJson(const std::string& data) {
    const auto json = nlohmann::json::parse(data, nullptr, false);
    if (!json.is_array()) {
        ESP_LOGE(TAG, "Stored servo calibration is corrupt");
        return false;
    }

    Calibrations loaded = defaultCalibrations();
    std::array<bool, SERVO_COUNT> found{};
    for (const auto& entry : json) {
        try {
            const auto calibration = entry.get<ServoCalibration>();
            // unknown enum names are silently decoded as the first enum value (thrust)
            const bool knownType = nlohmann::json(calibration.type) == entry.at("type");
            if (knownType && isValid(calibration)) {
                const size_t index = *indexOf(calibration.type);
                loaded[index] = calibration;
                found[index] = true;
                continue;
            }
        } catch (const nlohmann::json::exception&) {
            // handled like any other invalid entry below
        }
        ESP_LOGW(TAG, "Ignoring invalid stored calibration: %s", entry.dump().c_str());
    }

    for (size_t i = 0; i < SERVO_COUNT; i++) {
        if (!found[i]) {
            ESP_LOGW(TAG, "No valid calibration stored for servo %d, using the default",
                     static_cast<int>(loaded[i].type));
        }
    }
    if (std::none_of(found.begin(), found.end(), [](const bool f) { return f; })) return false;

    std::lock_guard lock(mutex);
    calibrations = loaded;
    return true;
}
