#pragma once
#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>

namespace ayt::device {
struct MediaCalibrationEstimate {
    /// Subtract this from later InputMediaClock::frameAt results.
    std::int64_t offsetFrames = 0;
    /// Median absolute deviation, in media source frames; the game decides
    /// whether the tap quality is sufficient for its judgement window.
    std::uint64_t jitterFrames = 0;
    std::size_t samples = 0;
};

/// Bounded manual calibration for taps against known media source frames.
/// This estimates the combined route and player response offset; it cannot
/// independently identify input device delay or audio presentation delay.
/// Use a fresh instance after changing device, route, playback rate or chart.
class InputMediaCalibration {
public:
    static constexpr std::size_t Capacity = 31;
    void clear() noexcept { _count = _next = 0; }
    std::size_t size() const noexcept { return _count; }

    /// Supply frameAt(event.timestampNs) and the matching known beat frame.
    /// Reject obviously mismatched taps outside a 10-million-frame bound.
    bool observe(std::int64_t observedFrame, std::int64_t expectedFrame) noexcept {
        const auto positive = observedFrame >= expectedFrame;
        const auto distance = positive
            ? static_cast<std::uint64_t>(observedFrame) - static_cast<std::uint64_t>(expectedFrame)
            : static_cast<std::uint64_t>(expectedFrame) - static_cast<std::uint64_t>(observedFrame);
        if (distance > 10'000'000) return false;
        _residuals[_next] = positive ? static_cast<std::int64_t>(distance)
                                     : -static_cast<std::int64_t>(distance);
        _next = (_next + 1) % Capacity;
        if (_count < Capacity) ++_count;
        return true;
    }

    /// Median offset resists a minority of stray taps. At least five samples
    /// are needed; an even sample count uses the lower median consistently.
    std::optional<MediaCalibrationEstimate> estimate() const noexcept {
        if (_count < 5) return std::nullopt;
        auto ordered = _residuals;
        std::sort(ordered.begin(), ordered.begin() + _count);
        const auto median = ordered[(_count - 1) / 2];
        std::array<std::uint64_t, Capacity> deviations{};
        for (std::size_t i = 0; i < _count; ++i)
            deviations[i] = ordered[i] >= median
                ? static_cast<std::uint64_t>(ordered[i] - median)
                : static_cast<std::uint64_t>(median - ordered[i]);
        std::sort(deviations.begin(), deviations.begin() + _count);
        return MediaCalibrationEstimate{median, deviations[(_count - 1) / 2], _count};
    }

    /// Apply an accepted estimate without overflowing the source-frame type.
    std::optional<std::int64_t> correctedFrame(std::int64_t observedFrame) const noexcept {
        const auto value = estimate();
        if (!value) return std::nullopt;
        const auto offset = value->offsetFrames;
        if ((offset > 0 && observedFrame < std::numeric_limits<std::int64_t>::min() + offset) ||
            (offset < 0 && observedFrame > std::numeric_limits<std::int64_t>::max() + offset))
            return std::nullopt;
        return observedFrame - offset;
    }
private:
    std::array<std::int64_t, Capacity> _residuals{};
    std::size_t _count = 0;
    std::size_t _next = 0;
};
} // namespace ayt::device
