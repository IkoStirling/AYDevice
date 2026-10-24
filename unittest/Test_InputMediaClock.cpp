#include <AYTest.h>
#include <AYDevice/InputMediaClock.h>
#include <AYDevice/InputMediaCalibration.h>
#include <AYDevice/DeviceInputEvent.h>
#include <limits>

using namespace ayt::device;
TEST_SUITE(InputMediaClockTests)
TEST_CASE(source_frame_mapping_applies_output_and_input_latency) {
    InputMediaClock clock;
    const auto now = inputMonotonicTimeNs();
    CHECK(clock.anchor({now, 48'000, 48'000.0, 20'000'000, 200'000'000}));
    CHECK_INT_EQ(clock.frameAt(now).value(), 47'040);
    CHECK_INT_EQ(clock.frameAt(now + 10'000'000).value(), 47'520);
    CHECK_INT_EQ(clock.frameAt(now + 10'000'000, 5'000'000).value(), 47'280);
    CHECK_FALSE(clock.frameAt(now + 300'000'000).has_value());
    clock.clear();
    CHECK_FALSE(clock.frameAt(now).has_value());
}
TEST_CASE(invalid_anchor_and_clock_discontinuity_reject_without_changing_old_anchor) {
    InputMediaClock clock;
    const auto now = inputMonotonicTimeNs();
    CHECK(clock.anchor({now, 5'000, 1'000.0, 0, 50'000'000}));
    CHECK_FALSE(clock.anchor({now, 0, 0, 0, 50'000'000}));
    CHECK_INT_EQ(clock.frameAt(now).value(), 5'000);
    CHECK_FALSE(clock.frameAt(0).has_value());
    CHECK_FALSE(clock.frameAt(now, now + 1).has_value());
    CHECK_FALSE(clock.frameAt(now + 60'000'000).has_value());
    CHECK(clock.anchor({now + 60'000'000, 0, 1'000.0, 0, 50'000'000}));
    CHECK_INT_EQ(clock.frameAt(now + 60'000'000).value(), 0);
}
TEST_CASE(manual_calibration_uses_rolling_median_and_reports_jitter) {
    InputMediaCalibration calibration;
    CHECK_FALSE(calibration.estimate().has_value());
    for (auto residual : {100, 101, 99, 100, 9'000})
        CHECK(calibration.observe(48'000 + residual, 48'000));
    const auto first = calibration.estimate();
    CHECK(first.has_value());
    CHECK_INT_EQ(first->offsetFrames, 100);
    CHECK_INT_EQ(first->jitterFrames, 1);
    CHECK_INT_EQ(first->samples, 5);
    CHECK_INT_EQ(calibration.correctedFrame(50'100).value(), 50'000);
    CHECK_FALSE(calibration.observe(11'000'001, 0));
    CHECK_INT_EQ(calibration.size(), 5);
    for (int i = 0; i < 31; ++i) CHECK(calibration.observe(200, 0));
    CHECK_INT_EQ(calibration.size(), InputMediaCalibration::Capacity);
    CHECK_INT_EQ(calibration.estimate()->offsetFrames, 200);
    CHECK_INT_EQ(calibration.estimate()->jitterFrames, 0);
    calibration.clear();
    CHECK_FALSE(calibration.estimate().has_value());
}
TEST_CASE(calibration_correction_checks_integer_edges) {
    InputMediaCalibration positive;
    for (int i = 0; i < 5; ++i) CHECK(positive.observe(10, 0));
    CHECK_FALSE(positive.correctedFrame(std::numeric_limits<std::int64_t>::min()).has_value());
    InputMediaCalibration negative;
    for (int i = 0; i < 5; ++i) CHECK(negative.observe(0, 10));
    CHECK_FALSE(negative.correctedFrame(std::numeric_limits<std::int64_t>::max()).has_value());
    CHECK_INT_EQ(negative.correctedFrame(100).value(), 110);
}
TEST_SUITE_END
