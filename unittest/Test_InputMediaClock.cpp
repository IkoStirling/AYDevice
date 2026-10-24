#include <AYTest.h>
#include <AYDevice/InputMediaClock.h>
#include <AYDevice/DeviceInputEvent.h>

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
TEST_SUITE_END
