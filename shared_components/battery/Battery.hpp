#pragma once
#include "ads111x.h"

#include <array>

#define MAX_BATTERY_CELL_COUNT 3

class BatteryClass {
private:
    BatteryClass() = default;

public:
    ~BatteryClass() = delete;

    static BatteryClass& getInstance();
    static BatteryClass* getInstancePtr();

    void begin(char cellCount = MAX_BATTERY_CELL_COUNT);

    /// Cheap check for whether the ADC is present and responding on the bus,
    /// without touching TAG_BATTERY logging. Use this before relying on the
    /// other getters if the sense board may not be connected.
    [[nodiscard]] bool isAvailable() const;

    // The 3S pack is sensed through its balance leads: AIN2 reads B- to cell1+,
    // AIN1 to cell2+ and AIN0 to cell3+/pack+ (AIN3 is unused). Each channel
    // therefore reads the *cumulative* voltage from pack negative, so the
    // per-cell voltage is the difference between successive taps.
    // See channelMux in Battery.cpp.
    /// Voltage of each individual cell in millivolts, index 0 = cell nearest B-.
    std::array<uint32_t, 3> getCellVoltagesMillivolts();

    /// Average per-cell voltage in millivolts, for feeding voltageToPercentage()
    /// which is calibrated against a single LiPo cell's discharge curve.
    uint32_t getVoltageMillivolts();

    /// Takes a new reading and returns the charge percentage (0-100) of the
    /// smoothed voltage, so short throttle bursts don't make it jump.
    uint8_t getVoltagePercentage() {
        lastMeasuredVoltagePercentage = voltageToPercentage(smoothVoltage(getVoltageMillivolts()));
        return lastMeasuredVoltagePercentage;
    }

    [[nodiscard]] uint8_t getLastMeasuredVoltagePercentage() const {
        return lastMeasuredVoltagePercentage;
    }

    /// Convert a raw per-cell voltage reading to an estimated charge percentage (0-100).
    static uint8_t voltageToPercentage(uint32_t millivolts);

private:
    struct DischargePoint {
        uint32_t millivolts;
        uint32_t percent;
    };

    // Typical resting discharge curve of a single LiPo cell, ascending by
    // voltage; voltageToPercentage() interpolates linearly between the points.
    // The voltage is nearly flat between ~3.7V and ~3.9V, where most of the
    // capacity sits, so a straight line from empty to full would drop unevenly.
    // Full is the standard 4.2V charge cutoff; empty is 3.5V rather than the
    // 3.0V absolute minimum, so 0% leaves margin to land before the cells
    // take damage (voltage also sags under load, reading lower than resting).
    static constexpr std::array<DischargePoint, 17> dischargeCurve{{
        {3500, 0},
        {3610, 5},
        {3690, 10},
        {3710, 15},
        {3730, 20},
        {3750, 25},
        {3770, 30},
        {3800, 40},
        {3840, 50},
        {3870, 60},
        {3910, 65},
        {3950, 70},
        {3980, 75},
        {4020, 80},
        {4080, 85},
        {4110, 90},
        {4200, 100},
    }};

    // Each AINx-to-GND channel goes through a 220k (top) / 47k (bottom) divider
    // (board Rev1.6_1; earlier boards used 47k / 10k = 5.7),
    // so V_adc = V_tap * 47k / (220k + 47k); un-scale by (220k + 47k) / 47k.
    static constexpr float voltageDividerRatio = (220.0f + 47.0f) / 47.0f;

    // Full 3S pack (12.6V) gives 12.6V / 5.68 = 2.22V at the ADC, so +-4.096V
    // is the smallest range that doesn't clip (+-2.048V would).
    static constexpr ads111x_gain_t adcGain = ADS111X_GAIN_4V096;

    // Conversions can take a few ms; bound the busy-poll so a stuck/disconnected
    // ADC can't hang whoever is reading the battery state.
    static constexpr uint32_t maxConversionPollAttempts = 20;

    // Time constant of the voltage smoothing: after a step in voltage the
    // smoothed value has covered ~63% of it after this time, ~95% after 3x.
    static constexpr float voltageSmoothingSeconds = 10.0f;

    // Average cell voltages outside this range mean a failed read or no pack
    // connected, and must not be mixed into the smoothed voltage.
    static constexpr uint32_t minPlausibleCellMillivolts = 2000;
    static constexpr uint32_t maxPlausibleCellMillivolts = 5000;

    static const char* TAG_BATTERY;

    /// Feeds a per-cell voltage into the time-based moving average and returns
    /// the smoothed voltage. An implausible voltage is returned unchanged and
    /// restarts the average at the next plausible one.
    uint32_t smoothVoltage(uint32_t millivolts);

    /// Starts a conversion on the given single-ended channel, waits for it to
    /// finish and returns the un-scaled (real, post-divider-correction) voltage
    /// in millivolts.
    uint32_t readChannelMillivolts(ads111x_mux_t mux);

    ads111x_handle_t adsHandle = nullptr;
    uint8_t batteryCellCount = MAX_BATTERY_CELL_COUNT;
    uint8_t lastMeasuredVoltagePercentage = 0;
    float smoothedMillivolts = 0.0f; // 0 = no average yet
    int64_t lastSmoothingTimeMicros = 0;
};

extern BatteryClass& Battery;
