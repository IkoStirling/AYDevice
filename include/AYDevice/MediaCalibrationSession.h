#pragma once

#include <AYDevice/InputMediaCalibration.h>
#include <AYDevice/InputMediaClock.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <optional>
#include <string>
#include <vector>

namespace ayt::device {

/// Caller-known route identity. Persist it with an accepted profile; discard
/// the profile after either input/output device or effective media rate changes.
struct MediaCalibrationRoute {
    std::string inputDevice, outputDevice;
    double sourceFramesPerSecond=0;
    bool operator==(const MediaCalibrationRoute&) const = default;
};
struct MediaCalibrationPlan {
    std::uint32_t matchWindowFrames=0;
    std::uint32_t maximumJitterFrames=0;
    std::uint32_t requiredTaps=5;
};
struct MediaCalibrationProfile {
    MediaCalibrationRoute route;
    std::int64_t offsetFrames=0;
    std::uint64_t jitterFrames=0;
    std::uint32_t samples=0;
};
enum class MediaCalibrationTapResult {
    Accepted, NotStarted, Unmapped, OutsideWindow, AlreadyUsed, Rejected
};

/// One owner-thread, game-driven tap calibration round. The game supplies a
/// known beat chart and audio/UI presentation. Exactly one mapped tap is
/// paired to each beat; ambiguous overlapping beat windows are rejected at
/// setup. The accepted profile combines player reaction and route latency.
class MediaCalibrationSession {
public:
    static constexpr std::size_t MaxBeats=InputMediaCalibration::Capacity;
    bool begin(MediaCalibrationRoute route,std::vector<std::int64_t> beats,
               MediaCalibrationPlan plan) {
        if (route.inputDevice.empty() || route.outputDevice.empty() ||
            route.inputDevice.size()>128 || route.outputDevice.size()>128 ||
            !std::isfinite(route.sourceFramesPerSecond) ||
            route.sourceFramesPerSecond<=0 || route.sourceFramesPerSecond>10'000'000 ||
            beats.size()<5 || beats.size()>MaxBeats ||
            !plan.matchWindowFrames || plan.matchWindowFrames>1'000'000 ||
            plan.maximumJitterFrames>plan.matchWindowFrames ||
            plan.requiredTaps<5 || plan.requiredTaps>beats.size()) return false;
        for (std::size_t i=1;i<beats.size();++i) {
            const auto gap=static_cast<std::uint64_t>(beats[i])-
                           static_cast<std::uint64_t>(beats[i-1]);
            if (beats[i]<=beats[i-1] || gap<=2ull*plan.matchWindowFrames)
                return false;
        }
        _route=std::move(route); _beats=std::move(beats); _plan=plan;
        _used.fill(false); _calibration.clear(); _active=true;
        return true;
    }
    void clear() noexcept {
        _beats.clear(); _used.fill(false); _calibration.clear(); _active=false;
    }
    /// Convert one already filtered tap event to a source frame and pair it
    /// with exactly one unused known beat; failed mapping consumes nothing.
    MediaCalibrationTapResult observeTap(const InputMediaClock& clock,
                                         std::uint64_t eventTimestampNs,
                                         std::uint64_t inputLatencyNs=0) noexcept {
        if (!_active) return MediaCalibrationTapResult::NotStarted;
        const auto frame=clock.frameAt(eventTimestampNs,inputLatencyNs);
        return frame ? observeFrame(*frame) : MediaCalibrationTapResult::Unmapped;
    }
    /// Host tests and non-device timing backends may feed mapped frames.
    MediaCalibrationTapResult observeFrame(std::int64_t frame) noexcept {
        if (!_active) return MediaCalibrationTapResult::NotStarted;
        std::size_t best=_beats.size();
        std::uint64_t distance=std::numeric_limits<std::uint64_t>::max();
        for (std::size_t i=0;i<_beats.size();++i) {
            const auto delta=frame>=_beats[i]
                ? static_cast<std::uint64_t>(frame)-static_cast<std::uint64_t>(_beats[i])
                : static_cast<std::uint64_t>(_beats[i])-static_cast<std::uint64_t>(frame);
            if (delta<distance) { distance=delta; best=i; }
        }
        if (best==_beats.size() || distance>_plan.matchWindowFrames)
            return MediaCalibrationTapResult::OutsideWindow;
        if (_used[best]) return MediaCalibrationTapResult::AlreadyUsed;
        if (!_calibration.observe(frame,_beats[best]))
            return MediaCalibrationTapResult::Rejected;
        _used[best]=true;
        return MediaCalibrationTapResult::Accepted;
    }
    std::size_t tapCount() const noexcept { return _calibration.size(); }
    std::optional<MediaCalibrationEstimate> estimate() const noexcept {
        return _active ? _calibration.estimate() : std::nullopt;
    }
    /// Only enough low-jitter taps produce a reusable, route-bound profile.
    std::optional<MediaCalibrationProfile> acceptedProfile() const {
        const auto value=estimate();
        if (!value || value->samples<_plan.requiredTaps ||
            value->jitterFrames>_plan.maximumJitterFrames) return std::nullopt;
        return MediaCalibrationProfile{_route,value->offsetFrames,
            value->jitterFrames,static_cast<std::uint32_t>(value->samples)};
    }
    /// Reject a profile from another route or a correction that overflows.
    static std::optional<std::int64_t> correctedFrame(
        const MediaCalibrationProfile& profile,const MediaCalibrationRoute& route,
        std::int64_t observedFrame) noexcept {
        if (!(profile.route==route) || !profile.samples) return std::nullopt;
        const auto offset=profile.offsetFrames;
        if ((offset>0 && observedFrame<std::numeric_limits<std::int64_t>::min()+offset) ||
            (offset<0 && observedFrame>std::numeric_limits<std::int64_t>::max()+offset))
            return std::nullopt;
        return observedFrame-offset;
    }
private:
    MediaCalibrationRoute _route;
    MediaCalibrationPlan _plan;
    std::vector<std::int64_t> _beats;
    std::array<bool,MaxBeats> _used{};
    InputMediaCalibration _calibration;
    bool _active=false;
};
} // namespace ayt::device
