#include "ServoConfig.hpp"

#include <gtest/gtest.h>

namespace {
    ServoCalibration makeCalibration(const ControlCommand type, const int32_t min, const int32_t neutral,
                                     const int32_t max, const bool reverse = false) {
        ServoCalibration calibration;
        calibration.type = type;
        calibration.min = min;
        calibration.neutral = neutral;
        calibration.max = max;
        calibration.reverse = reverse;
        return calibration;
    }

    class ServoConfigTest : public ::testing::Test {
    protected:
        void SetUp() override {
            ServoConfig.resetToDefaults();
        }
    };
}

TEST_F(ServoConfigTest, defaultsPassValuesThrough) {
    for (const auto servo : {ControlCommand::THRUST, ControlCommand::PITCH, ControlCommand::RUDDER,
                             ControlCommand::AILERON_DIFF}) {
        for (int value = -100; value <= 100; value++) {
            EXPECT_EQ(ServoConfig.apply(servo, static_cast<int8_t>(value)), value);
        }
    }
}

TEST_F(ServoConfigTest, scalesEachSideOfNeutralIndependently) {
    ASSERT_TRUE(ServoConfig.setCalibration(makeCalibration(ControlCommand::RUDDER, -60, 10, 90)));
    EXPECT_EQ(ServoConfig.apply(ControlCommand::RUDDER, -100), -60);
    EXPECT_EQ(ServoConfig.apply(ControlCommand::RUDDER, -50), -25);
    EXPECT_EQ(ServoConfig.apply(ControlCommand::RUDDER, 0), 10);
    EXPECT_EQ(ServoConfig.apply(ControlCommand::RUDDER, 50), 50);
    EXPECT_EQ(ServoConfig.apply(ControlCommand::RUDDER, 100), 90);
    EXPECT_EQ(ServoConfig.apply(ControlCommand::PITCH, 50), 50); // other servos are unaffected
}

TEST_F(ServoConfigTest, reverseMirrorsTheInput) {
    ASSERT_TRUE(ServoConfig.setCalibration(makeCalibration(ControlCommand::PITCH, -60, 10, 90, true)));
    EXPECT_EQ(ServoConfig.apply(ControlCommand::PITCH, -100), 90);
    EXPECT_EQ(ServoConfig.apply(ControlCommand::PITCH, 0), 10);
    EXPECT_EQ(ServoConfig.apply(ControlCommand::PITCH, 100), -60);
}

TEST_F(ServoConfigTest, clampsOutOfRangeInput) {
    EXPECT_EQ(ServoConfig.apply(ControlCommand::PITCH, 127), 100);
    EXPECT_EQ(ServoConfig.apply(ControlCommand::PITCH, -128), -100);
}

TEST_F(ServoConfigTest, thrustCanUseTheFullRange) {
    ASSERT_TRUE(ServoConfig.setCalibration(makeCalibration(ControlCommand::THRUST, -100, -100, 100)));
    EXPECT_EQ(ServoConfig.apply(ControlCommand::THRUST, 0), -100);
    EXPECT_EQ(ServoConfig.apply(ControlCommand::THRUST, 50), 0);
    EXPECT_EQ(ServoConfig.apply(ControlCommand::THRUST, 100), 100);
}

TEST_F(ServoConfigTest, rejectsInvalidCalibrations) {
    const auto before = ServoConfig.getCalibrations();
    EXPECT_FALSE(ServoConfig.setCalibration(makeCalibration(ControlCommand::PITCH, -101, 0, 100)));
    EXPECT_FALSE(ServoConfig.setCalibration(makeCalibration(ControlCommand::PITCH, -100, 0, 101)));
    EXPECT_FALSE(ServoConfig.setCalibration(makeCalibration(ControlCommand::PITCH, 10, 0, 100)));
    EXPECT_FALSE(ServoConfig.setCalibration(makeCalibration(ControlCommand::PITCH, -100, 50, 40)));
    EXPECT_FALSE(ServoConfig.setCalibration(makeCalibration(ControlCommand::PITCH, 0, 0, 0)));
    EXPECT_FALSE(ServoConfig.setCalibration(makeCalibration(ControlCommand::THRUST, -100, 0, 100, true)));
    EXPECT_FALSE(ServoConfig.setCalibration(makeCalibration(static_cast<ControlCommand>(0x7F), -100, 0, 100)));
    EXPECT_EQ(ServoConfig.getCalibrations(), before);
}

TEST_F(ServoConfigTest, saveAndLoadRoundTrip) {
    const auto calibration = makeCalibration(ControlCommand::AILERON_DIFF, -70, -5, 80, true);
    ASSERT_TRUE(ServoConfig.setCalibration(calibration));
    ASSERT_TRUE(ServoConfig.save());

    ServoConfig.resetToDefaults();
    ASSERT_NE(ServoConfig.getCalibration(ControlCommand::AILERON_DIFF), calibration);

    ASSERT_TRUE(ServoConfig.load());
    EXPECT_EQ(ServoConfig.getCalibration(ControlCommand::AILERON_DIFF), calibration);

    ServoConfig.resetToDefaults();
    ASSERT_TRUE(ServoConfig.init()); // must not overwrite stored values
    EXPECT_EQ(ServoConfig.getCalibration(ControlCommand::AILERON_DIFF), calibration);
}

TEST_F(ServoConfigTest, corruptDataKeepsTheCurrentCalibration) {
    const auto calibration = makeCalibration(ControlCommand::RUDDER, -50, 0, 50);
    ASSERT_TRUE(ServoConfig.setCalibration(calibration));
    for (const auto* data : {"", "not json", "{}", "[]", "[1, null]", R"([{"type": "rudder"}])"}) {
        EXPECT_FALSE(ServoConfig.fromJson(data)) << data;
        EXPECT_EQ(ServoConfig.getCalibration(ControlCommand::RUDDER), calibration) << data;
    }
}

TEST_F(ServoConfigTest, invalidEntriesFallBackToTheDefault) {
    ASSERT_TRUE(ServoConfig.fromJson(R"([
        {"type": "pitch", "min": -40, "max": 60, "neutral": 5, "reverse": false},
        {"type": "rudder", "min": -400, "max": 60, "neutral": 5, "reverse": false},
        {"type": "flaps", "min": -10, "max": 10, "neutral": 0, "reverse": false}
    ])"));
    EXPECT_EQ(ServoConfig.getCalibration(ControlCommand::PITCH),
              makeCalibration(ControlCommand::PITCH, -40, 5, 60));
    EXPECT_EQ(ServoConfig.getCalibration(ControlCommand::RUDDER),
              makeCalibration(ControlCommand::RUDDER, -100, 0, 100));
    // the unknown servo must not end up as thrust
    EXPECT_EQ(ServoConfig.getCalibration(ControlCommand::THRUST),
              makeCalibration(ControlCommand::THRUST, -100, 0, 100));
}
