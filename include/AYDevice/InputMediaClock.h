#pragma once
#include <cstdint>
#include <optional>
#include <cmath>
#include <limits>

namespace ayt::device {
/// One observation of a media read head on the DeviceInputEvent steady clock.
/// cursorFrame and framesPerSecond use the media source frame domain, which
/// may differ from the audio device output rate after resampling or pitch.
struct MediaClockAnchor {
    uint64_t timestampNs = 0;
    uint64_t cursorFrame = 0;
    double framesPerSecond = 0;
    uint64_t outputLatencyNs = 0;
    uint64_t maxExtrapolationNs = 100'000'000;
};

/// Convert a timestamped input into an estimated audible media source frame.
/// Supply fresh anchors from the host's media voice read head. Clear on
/// pause, stop, seek, loop discontinuity or playback-rate change; no hidden
/// smoothing or game-specific judgement window is applied.
class InputMediaClock {
public:
    bool anchor(MediaClockAnchor value) noexcept {
        if (!value.timestampNs || !std::isfinite(value.framesPerSecond) ||
            value.framesPerSecond <= 0 || value.framesPerSecond > 10'000'000 ||
            value.outputLatencyNs > 1'000'000'000 ||
            !value.maxExtrapolationNs || value.maxExtrapolationNs > 1'000'000'000)
            return false;
        _anchor = value;
        return true;
    }
    void clear() noexcept { _anchor.reset(); }
    bool hasAnchor() const noexcept { return _anchor.has_value(); }

    /// inputLatencyNs is the measured device/input-route delay: subtract it
    /// from the event's software timestamp before comparing with audio.
    /// A stale event/anchor or invalid timestamp returns no estimate.
    std::optional<int64_t> frameAt(uint64_t eventTimestampNs,
                                   uint64_t inputLatencyNs = 0) const noexcept {
        if (!_anchor || !eventTimestampNs || eventTimestampNs < inputLatencyNs)
            return std::nullopt;
        const auto corrected = eventTimestampNs - inputLatencyNs;
        const auto anchorTime = _anchor->timestampNs;
        const auto age = corrected >= anchorTime ? corrected - anchorTime
                                                  : anchorTime - corrected;
        if (age > _anchor->maxExtrapolationNs) return std::nullopt;
        const auto offsetNs = static_cast<long double>(corrected) -
            static_cast<long double>(anchorTime) -
            static_cast<long double>(_anchor->outputLatencyNs);
        const auto frame = static_cast<long double>(_anchor->cursorFrame) +
            offsetNs * _anchor->framesPerSecond / 1'000'000'000.0L;
        const auto rounded = std::round(frame);
        if (rounded < static_cast<long double>(std::numeric_limits<int64_t>::min()) ||
            rounded >= static_cast<long double>(std::numeric_limits<int64_t>::max()))
            return std::nullopt;
        return static_cast<int64_t>(rounded);
    }
private:
    std::optional<MediaClockAnchor> _anchor;
};
} // namespace ayt::device
