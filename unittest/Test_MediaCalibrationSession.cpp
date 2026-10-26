#include <AYTest.h>
#include <AYDevice/MediaCalibrationSession.h>
#include <limits>

using namespace ayt::device;
namespace {
MediaCalibrationRoute route() { return {"keyboard-a","headphones-a",48'000}; }
std::vector<std::int64_t> beats() { return {0,48'000,96'000,144'000,192'000,240'000,288'000}; }
MediaCalibrationPlan plan() { return {4'800,120,5}; }
}
TEST_SUITE(MediaCalibrationSessionTests)
TEST_CASE(known_beat_taps_produce_route_bound_quality_gated_profile) {
    MediaCalibrationSession session;
    CHECK(session.begin(route(),beats(),plan()));
    CHECK_INT_EQ(session.observeFrame(20'000),MediaCalibrationTapResult::OutsideWindow);
    for (auto residual:{100,102,99,101,100}) {
        const auto frame=beats()[session.tapCount()]+residual;
        CHECK_INT_EQ(session.observeFrame(frame),MediaCalibrationTapResult::Accepted);
    }
    CHECK_INT_EQ(session.observeFrame(100),MediaCalibrationTapResult::AlreadyUsed);
    const auto profile=session.acceptedProfile();
    CHECK(profile.has_value());
    CHECK_INT_EQ(profile->offsetFrames,100);
    CHECK_INT_EQ(profile->jitterFrames,1);
    CHECK_INT_EQ(profile->samples,5);
    CHECK_INT_EQ(MediaCalibrationSession::correctedFrame(*profile,route(),300'100).value(),300'000);
    auto changed=route(); changed.outputDevice="speakers";
    CHECK_FALSE(MediaCalibrationSession::correctedFrame(*profile,changed,300'100).has_value());
    changed=route(); changed.sourceFramesPerSecond=48'000.5;
    CHECK_FALSE(MediaCalibrationSession::correctedFrame(*profile,changed,300'100).has_value());
    CHECK_FALSE(MediaCalibrationSession::correctedFrame(*profile,route(),
        std::numeric_limits<std::int64_t>::min()).has_value());
}
TEST_CASE(clock_mapping_and_invalid_round_do_not_consume_beats) {
    MediaCalibrationSession session;
    CHECK(session.begin(route(),beats(),plan()));
    auto tooClose=beats(); tooClose[1]=100;
    CHECK_FALSE(session.begin(route(),tooClose,plan()));
    CHECK_INT_EQ(session.tapCount(),0);
    InputMediaClock clock;
    CHECK_INT_EQ(session.observeTap(clock,1000),MediaCalibrationTapResult::Unmapped);
    CHECK(clock.anchor({1'000'000'000,0,48'000.0,0,100'000'000}));
    CHECK_INT_EQ(session.observeTap(clock,1'002'000'000),MediaCalibrationTapResult::Accepted);
    CHECK_INT_EQ(session.observeTap(clock,1'002'000'000),MediaCalibrationTapResult::AlreadyUsed);
    CHECK_INT_EQ(session.observeTap(clock,2'000'000'000),MediaCalibrationTapResult::Unmapped);
    CHECK_INT_EQ(session.tapCount(),1);
    session.clear();
    CHECK_INT_EQ(session.observeFrame(48'100),MediaCalibrationTapResult::NotStarted);
}
TEST_CASE(noisy_taps_require_a_fresh_quality_round) {
    MediaCalibrationSession session;
    CHECK(session.begin(route(),beats(),plan()));
    const auto values=beats();
    for (std::size_t i=0;i<5;++i)
        CHECK_INT_EQ(session.observeFrame(values[i]+std::int64_t(i*500)),
                     MediaCalibrationTapResult::Accepted);
    CHECK(session.estimate().has_value());
    CHECK_FALSE(session.acceptedProfile().has_value());
    CHECK(session.begin(route(),beats(),plan()));
    CHECK_INT_EQ(session.tapCount(),0);
    CHECK_FALSE(session.estimate().has_value());
}
TEST_SUITE_END
