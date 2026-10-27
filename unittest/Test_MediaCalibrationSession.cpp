#include <AYTest.h>
#include <AYDevice/MediaCalibrationSession.h>
#include <AYDevice/MediaCalibrationProfiles.h>
#include <limits>

using namespace ayt::device;
namespace {
MediaCalibrationRoute route() { return {"keyboard-a","headphones-a",48'000}; }
std::vector<std::int64_t> beats() { return {0,48'000,96'000,144'000,192'000,240'000,288'000}; }
MediaCalibrationPlan plan() { return {4'800,120,5}; }
void refreshProfileChecksum(std::string& bytes) {
    std::uint32_t hash=2166136261u;
    for (std::size_t i=0;i+4<bytes.size();++i)
        hash=(hash^static_cast<unsigned char>(bytes[i]))*16777619u;
    for (unsigned i=0;i<4;++i)
        bytes[bytes.size()-4+i]=static_cast<char>(hash>>(i*8));
}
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
TEST_CASE(profile_collection_round_trips_multiple_routes_and_replaces_atomically) {
    MediaCalibrationProfiles profiles;
    const MediaCalibrationProfile first{route(),100,2,7};
    auto second=first;
    second.route.outputDevice="speakers";
    second.route.sourceFramesPerSecond=44'100;
    second.offsetFrames=-200;
    CHECK(profiles.upsert(first));
    CHECK(profiles.upsert(second));
    CHECK_INT_EQ(profiles.size(),2);
    auto updated=first;
    updated.offsetFrames=125;
    CHECK(profiles.upsert(updated));
    CHECK_INT_EQ(profiles.size(),2);
    CHECK_INT_EQ(profiles.find(route())->offsetFrames,125);
    CHECK_FALSE(profiles.find({"keyboard-a","headphones-a",48'000.5}).has_value());
    const auto bytes=profiles.encode();
    MediaCalibrationProfiles restored;
    CHECK(restored.decode(bytes));
    CHECK_INT_EQ(restored.size(),2);
    CHECK_INT_EQ(restored.find(route())->offsetFrames,125);
    CHECK_INT_EQ(restored.find(second.route)->offsetFrames,-200);
    CHECK_INT_EQ(MediaCalibrationSession::correctedFrame(
        *restored.find(route()),route(),1000).value(),875);

    auto corrupt=bytes;
    corrupt[8]^=1;
    CHECK_FALSE(restored.decode(corrupt));
    CHECK_FALSE(restored.decode(bytes.substr(0,bytes.size()-1)));
    corrupt=bytes; corrupt[4]=2;
    CHECK_FALSE(restored.decode(corrupt));
    CHECK_FALSE(restored.decode(bytes+"x"));
    CHECK_INT_EQ(restored.size(),2);
    CHECK_INT_EQ(restored.find(route())->offsetFrames,125);
    CHECK(restored.erase(route()));
    CHECK_FALSE(restored.erase(route()));
    CHECK_INT_EQ(restored.size(),1);
}
TEST_CASE(profile_collection_rejects_unaccepted_values_and_capacity_overflow) {
    MediaCalibrationProfiles profiles;
    MediaCalibrationProfile profile{route(),10,0,5};
    profile.samples=0;
    CHECK_FALSE(profiles.upsert(profile));
    profile.samples=5;
    profile.route.sourceFramesPerSecond=std::numeric_limits<double>::infinity();
    CHECK_FALSE(profiles.upsert(profile));
    profile.route=route();
    profile.offsetFrames=10'000'001;
    CHECK_FALSE(profiles.upsert(profile));
    profile.offsetFrames=10;
    for (std::size_t i=0;i<MediaCalibrationProfiles::Capacity;++i) {
        profile.route.inputDevice="input-"+std::to_string(i);
        CHECK(profiles.upsert(profile));
    }
    CHECK_INT_EQ(profiles.size(),MediaCalibrationProfiles::Capacity);
    profile.route.inputDevice="overflow";
    CHECK_FALSE(profiles.upsert(profile));
    const auto bytes=profiles.encode();
    MediaCalibrationProfiles restored;
    CHECK(restored.decode(bytes));
    CHECK_INT_EQ(restored.size(),MediaCalibrationProfiles::Capacity);
}
TEST_CASE(profile_decode_rejects_duplicate_route_and_invalid_rate_with_valid_checksum) {
    MediaCalibrationProfiles profiles;
    CHECK(profiles.upsert({{"a","x",48'000},1,0,5}));
    CHECK(profiles.upsert({{"b","x",48'000},2,0,5}));
    const auto original=profiles.encode();
    // The second input ID is at byte 36 in the fixed-length two-route fixture.
    auto duplicate=original;
    duplicate[36]='a';
    refreshProfileChecksum(duplicate);
    CHECK_FALSE(profiles.decode(duplicate));
    CHECK_INT_EQ(profiles.find({"b","x",48'000})->offsetFrames,2);
    auto invalidRate=original;
    for (std::size_t i=10;i<18;++i) invalidRate[i]=0;
    refreshProfileChecksum(invalidRate);
    CHECK_FALSE(profiles.decode(invalidRate));
    CHECK_INT_EQ(profiles.size(),2);
}
TEST_SUITE_END
