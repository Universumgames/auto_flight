#pragma once
#include <array>
#include <cstdint>
#include <mutex>
#include <string>
#include <vector>

// ControlCommand and ServoCalibration are generated from packets.jtd.json (flight_com)
#include "types.hpp"

/**
 * Holds the calibration of every servo, persists it in flash (NVS) and converts desired
 * servo values into the calibrated values to send to the motor controller.
 *
 * All values, including min/max/neutral, are in the motor controller's command range [-100, 100].
 */
class ServoConfigClass {
private:
    ServoConfigClass();

public:
    ~ServoConfigClass() = delete;

    static ServoConfigClass* getInstancePtr();
    static ServoConfigClass& getInstance();

    /**
     * Initialize the flash storage and load the calibration. Writes the defaults if nothing is stored yet.
     * The defaults stay active if this fails, so apply() is always safe to use.
     * @return true if the calibration was loaded or the defaults were written
     */
    bool init();

    /**
     * Replace the current calibration with the stored one. Servos without a valid stored entry get their default.
     * @return false if nothing usable is stored, the current calibration is kept in that case
     */
    bool load();

    /**
     * Write the current calibration to flash
     * @return true on success
     */
    bool save();

    /**
     * Convert a desired value into the value to send to the servo:
     * -100 -> min, 0 -> neutral, 100 -> max, linear in between, mirrored if the servo is reversed.
     * @param servo the servo to control
     * @param desired desired value, clamped to [-100, 100]
     * @return calibrated value, always within [min, max]
     */
    [[nodiscard]] int8_t apply(ControlCommand servo, int8_t desired) const;

    struct ServoOutputs {
        int8_t thrust;
        int8_t pitch;
        int8_t rudder;
        int8_t aileronDiff;
    };

    [[nodiscard]] ServoOutputs apply(const ServoOutputs& desired) const {
        return {
            .thrust = apply(ControlCommand::THRUST, desired.thrust),
            .pitch = apply(ControlCommand::PITCH, desired.pitch),
            .rudder = apply(ControlCommand::RUDDER, desired.rudder),
            .aileronDiff = apply(ControlCommand::AILERON_DIFF, desired.aileronDiff)
        };
    }

    [[nodiscard]] ServoCalibration getCalibration(ControlCommand servo) const;

    [[nodiscard]] std::vector<ServoCalibration> getCalibrations() const;

    /**
     * Set the calibration of the servo given by calibration.type. Call save() to persist it.
     * @return false if the calibration is invalid, nothing is changed in that case
     */
    bool setCalibration(const ServoCalibration& calibration);

    /**
     * Reset all servos to the default calibration. Call save() to persist it.
     */
    void resetToDefaults();

    /**
     * Requires -100 <= min <= neutral <= max <= 100, min < max and a known servo. Thrust can't be reversed.
     */
    [[nodiscard]] static bool isValid(const ServoCalibration& calibration);

    /// The stored representation
    [[nodiscard]] std::string toJson() const;

    /// Counterpart of toJson(), see load() for the handling of invalid data
    bool fromJson(const std::string& data);

private:
    static constexpr size_t SERVO_COUNT = 4;
    using Calibrations = std::array<ServoCalibration, SERVO_COUNT>;

    static Calibrations defaultCalibrations();

    /// guards calibrations, never held during flash access
    mutable std::mutex mutex;
    Calibrations calibrations;
};

extern ServoConfigClass& ServoConfig;
