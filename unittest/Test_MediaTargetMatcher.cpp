#include <AYTest.h>
#include <AYDevice/MediaTargetMatcher.h>
#include <AYDevice/InputMediaClock.h>
#include <cstdint>
#include <limits>

using namespace ayt::device;
TEST_SUITE(MediaTargetMatcherTests)
TEST_CASE(nearest_one_shot_and_stable_ties) {
    MediaTargetMatcher matcher;
    CHECK(matcher.load({{4, 1, 100}, {3, 1, 110}, {2, 2, 105}, {1, 1, 100}}, {10, 12}));
    const auto first = matcher.consume(1, 105);
    CHECK(first.has_value());
    CHECK_INT_EQ(first->id, 1);
    CHECK_INT_EQ(first->offsetFrames, 5);
    const auto second = matcher.consume(1, 105);
    CHECK(second.has_value());
    CHECK_INT_EQ(second->id, 4);
    const auto third = matcher.consume(1, 105);
    CHECK(third.has_value());
    CHECK_INT_EQ(third->id, 3);
    CHECK_INT_EQ(third->offsetFrames, -5);
    CHECK_FALSE(matcher.consume(1, 105).has_value());
    CHECK_INT_EQ(matcher.consume(2, 105)->id, 2);
}
TEST_CASE(expiry_is_strict_and_backward_advance_is_rejected) {
    MediaTargetMatcher matcher;
    CHECK(matcher.load({{10, 0, 100}, {11, 0, 120}, {12, 1, 120}}, {5, 7}));
    CHECK_INT_EQ(matcher.advance(107)->size(), 0);
    CHECK_INT_EQ(matcher.consume(0, 107)->id, 10);
    CHECK_INT_EQ(matcher.advance(108)->size(), 0);
    CHECK_FALSE(matcher.consume(0, 107).has_value());
    CHECK_FALSE(matcher.advance(107).has_value());
    CHECK_INT_EQ(matcher.advance(127)->size(), 0);
    const auto misses = matcher.advance(128);
    CHECK(misses.has_value());
    CHECK_INT_EQ(misses->size(), 2);
    CHECK_INT_EQ((*misses)[0], 11);
    CHECK_INT_EQ((*misses)[1], 12);
    CHECK_INT_EQ(matcher.advance(128)->size(), 0);
}
TEST_CASE(invalid_load_preserves_state_and_reload_resets_progress) {
    MediaTargetMatcher matcher;
    CHECK(matcher.load({{1, 0, 0}}, {2, 2}));
    CHECK_FALSE(matcher.load({{5, 0, 1}, {5, 1, 2}}, {2, 2}));
    CHECK_FALSE(matcher.load({{6, 0, 1}}, {MediaTargetMatcher::MaxWindowFrames + 1, 0}));
    CHECK_INT_EQ(matcher.consume(0, 0)->id, 1);
    CHECK(matcher.load({{1, 0, 0}}, {0, 0}));
    CHECK_INT_EQ(matcher.consume(0, 0)->id, 1);
    matcher.clear();
    CHECK_FALSE(matcher.consume(0, 0).has_value());
}
TEST_CASE(extreme_frames_and_media_clock_composition) {
    MediaTargetMatcher matcher;
    const auto minFrame = std::numeric_limits<std::int64_t>::min();
    const auto maxFrame = std::numeric_limits<std::int64_t>::max();
    CHECK(matcher.load({{1, 0, minFrame}, {2, 0, maxFrame}}, {4, 4}));
    CHECK_INT_EQ(matcher.consume(0, minFrame + 4)->id, 1);
    CHECK_INT_EQ(matcher.advance(maxFrame - 4)->size(), 0);
    CHECK_INT_EQ(matcher.consume(0, maxFrame - 4)->id, 2);
    InputMediaClock clock;
    CHECK(clock.anchor({1'000'000'000, 48'000, 48'000.0, 0, 100'000'000}));
    CHECK(matcher.load({{9, 2, 48'480}}, {48, 48}));
    const auto inputFrame = clock.frameAt(1'010'000'000);
    CHECK(inputFrame.has_value());
    CHECK_INT_EQ(matcher.consume(2, *inputFrame)->id, 9);
}
TEST_SUITE_END
