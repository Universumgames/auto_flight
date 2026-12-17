#include "Battery.hpp"

#include <algorithm> // std::clamp

#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "i2c_manager.hpp"

static BatteryClass* batteryInstance = nullptr;

BatteryClass& Battery = BatteryClass::getInstance();

const char* BatteryClass::TAG_BATTERY = "Battery";

BatteryClass* BatteryClass::getInstancePtr() {
    if (!batteryInstance) {
        batteryInstance = new BatteryClass();
    }
    return batteryInstance;
}

BatteryClass& BatteryClass::getInstance() {
    return *getInstancePtr();
}

void BatteryClass::begin(char cellCount) {
    batteryCellCount = cellCount;
    adsHandle = ads111x_create(I2CManager::getBus(), ADS111X_ADDR_GND);

    esp_err_t err = ads111x_set_mode(adsHandle, ADS111X_MODE_SINGLE_SHOT);
    I2C_ERROR_LOG(TAG_BATTERY, "set mode failed", err);
    err = ads111x_set_data_rate(adsHandle, ADS111X_DATA_RATE_128);
    I2C_ERROR_LOG(TAG_BATTERY, "set data rate failed", err);
    err = ads111x_set_gain(adsHandle, adcGain);
    I2C_ERROR_LOG(TAG_BATTERY, "set gain failed", err);
}

bool BatteryClass::isAvailable() const {
    if (!adsHandle) return false;
    bool busy = false;
    return ads111x_is_busy(adsHandle, &busy) == ESP_OK;
}

uint32_t BatteryClass::readChannelMillivolts(const ads111x_mux_t mux) {
    esp_err_t err = ads111x_set_input_mux(adsHandle, mux);
    I2C_ERROR_LOG(TAG_BATTERY, "set mux failed", err);
    err = ads111x_start_conversion(adsHandle);
    I2C_ERROR_LOG(TAG_BATTERY, "start conversion failed", err);

    bool busy = true;
    for (uint32_t attempt = 0; attempt < maxConversionPollAttempts && busy; attempt++) {
        vTaskDelay(pdMS_TO_TICKS(1));
        err = ads111x_is_busy(adsHandle, &busy);
        I2C_ERROR_LOG(TAG_BATTERY, "busy poll failed", err);
        if (err != ESP_OK) {
            break;
        }
    }

    int16_t raw = 0;
    err = ads111x_get_value(adsHandle, &raw);
    I2C_ERROR_LOG(TAG_BATTERY, "get value failed", err);

    const float adcVolts = (static_cast<float>(raw) / ADS111X_MAX_VALUE) * ads111x_gain_values[adcGain];
    return static_cast<uint32_t>(adcVolts * voltageDividerRatio * 1000.0f);
}

std::array<uint32_t, 3> BatteryClass::getCellVoltagesMillivolts() {
    // Indexed by the cell whose positive tap is read (0 = cell1+, nearest B-).
    // Plane PCB (JST-XH balance header): pin 4 = B- = GND (via JP3), pin 3
    // (cell1+) -> AIN2, pin 2 (cell2+) -> AIN1, pin 1 (cell3+/pack+) -> AIN0.
    // Each pin goes to the divider next to it, so the channel order is reversed.
    static constexpr ads111x_mux_t channelMux[MAX_BATTERY_CELL_COUNT] = {
        ADS111X_MUX_2_GND, ADS111X_MUX_1_GND, ADS111X_MUX_0_GND
    };

    std::array<uint32_t, MAX_BATTERY_CELL_COUNT> cumulativeMillivolts{};
    for (size_t i = 0; i < batteryCellCount; i++) {
        cumulativeMillivolts[i] = readChannelMillivolts(channelMux[i]);
        ESP_LOGD(TAG_BATTERY, "Read cumulative voltage for cell %d: %d mV", i + 1, cumulativeMillivolts[i]);
    }


    std::array<uint32_t, MAX_BATTERY_CELL_COUNT> cellVoltages{};
    uint32_t previous = 0;
    for (size_t i = 0; i < batteryCellCount; i++) {
        cellVoltages[i] = cumulativeMillivolts[i] - previous;
        previous = cumulativeMillivolts[i];
    }
    for (size_t i = 0; i < batteryCellCount; i++) {
        ESP_LOGD(TAG_BATTERY, "Calculated voltage for cell %d: %d mV", i + 1, cellVoltages[i]);
    }
    return cellVoltages;
}

uint32_t BatteryClass::getVoltageMillivolts() {
    const auto cells = getCellVoltagesMillivolts();
    uint32_t sum = 0;
    for (const uint32_t cellMillivolts : cells) {
        sum += cellMillivolts;
    }
    return sum / batteryCellCount;
}

uint32_t BatteryClass::smoothVoltage(const uint32_t millivolts) {
    if (millivolts < minPlausibleCellMillivolts || millivolts > maxPlausibleCellMillivolts) {
        smoothedMillivolts = 0.0f;
        return millivolts;
    }

    const int64_t now = esp_timer_get_time();
    const auto measured = static_cast<float>(millivolts);
    if (smoothedMillivolts <= 0.0f) {
        smoothedMillivolts = measured;
    } else {
        // Weight by elapsed time, so the smoothing doesn't depend on how often the battery is read.
        const float elapsedSeconds = static_cast<float>(now - lastSmoothingTimeMicros) / 1e6f;
        smoothedMillivolts += (measured - smoothedMillivolts) * elapsedSeconds / (voltageSmoothingSeconds + elapsedSeconds);
    }
    lastSmoothingTimeMicros = now;
    return static_cast<uint32_t>(smoothedMillivolts + 0.5f);
}

uint8_t BatteryClass::voltageToPercentage(const uint32_t millivolts) {
    const uint32_t clamped = std::clamp(millivolts, dischargeCurve.front().millivolts, dischargeCurve.back().millivolts);

    // Find the curve segment containing the voltage and interpolate within it.
    size_t i = 1;
    while (clamped > dischargeCurve[i].millivolts) i++;
    const auto& lower = dischargeCurve[i - 1];
    const auto& upper = dischargeCurve[i];
    return static_cast<uint8_t>(lower.percent + (clamped - lower.millivolts) * (upper.percent - lower.percent) /
                                                    (upper.millivolts - lower.millivolts));
}
