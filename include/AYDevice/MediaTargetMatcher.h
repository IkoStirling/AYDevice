#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <utility>
#include <vector>

namespace ayt::device {

/// A game-owned target on the same source-frame timeline as InputMediaClock.
struct MediaTarget {
    std::uint64_t id = 0;
    std::uint32_t lane = 0;
    std::int64_t frame = 0;
};

/// Accepted distance before and after a target, in source frames.
struct MediaTargetWindow {
    std::uint32_t earlyFrames = 0;
    std::uint32_t lateFrames = 0;
};

struct MediaTargetMatch {
    std::uint64_t id = 0;
    std::uint32_t lane = 0;
    /// inputFrame - targetFrame; negative means early.
    std::int64_t offsetFrames = 0;
};

/// Owner-thread matcher for discrete, one-shot media-frame targets.
/// Feed calibrated InputMediaClock frames to consume, then advance the media
/// playhead to expire missed targets. Re-load after seek, loop or chart change.
/// Scoring, note types, actions, rendering and transport remain game-owned.
class MediaTargetMatcher {
public:
    static constexpr std::size_t MaxTargets = 65'536;
    static constexpr std::uint32_t MaxWindowFrames = 1'000'000;

    /// Validates a complete chart before replacing the current state.
    /// IDs must be unique. Invalid input leaves the old chart untouched.
    bool load(std::vector<MediaTarget> targets, MediaTargetWindow window) {
        if (targets.size() > MaxTargets || window.earlyFrames > MaxWindowFrames ||
            window.lateFrames > MaxWindowFrames) return false;
        std::vector<std::uint64_t> ids;
        ids.reserve(targets.size());
        for (const auto& target : targets) ids.push_back(target.id);
        std::sort(ids.begin(), ids.end());
        if (std::adjacent_find(ids.begin(), ids.end()) != ids.end()) return false;
        std::sort(targets.begin(), targets.end(), [](const auto& a, const auto& b) {
            if (a.frame != b.frame) return a.frame < b.frame;
            if (a.lane != b.lane) return a.lane < b.lane;
            return a.id < b.id;
        });
        _targets = std::move(targets);
        _resolved.assign(_targets.size(), false);
        _window = window;
        _nextExpiry = 0;
        _watermark.reset();
        return true;
    }

    void clear() noexcept {
        _targets.clear();
        _resolved.clear();
        _nextExpiry = 0;
        _watermark.reset();
    }

    /// Match the nearest unresolved target in lane. Equal distances choose
    /// the earlier target, then the lower ID. A stale frame cannot consume a
    /// target after advance has passed it.
    std::optional<MediaTargetMatch> consume(std::uint32_t lane,
                                             std::int64_t inputFrame) noexcept {
        if (_watermark && inputFrame < *_watermark) return std::nullopt;
        std::size_t best = _targets.size();
        std::uint64_t bestDistance = 0;
        for (std::size_t i = _nextExpiry; i < _targets.size(); ++i) {
            const auto& target = _targets[i];
            const bool early = inputFrame < target.frame;
            const auto distance = early
                ? static_cast<std::uint64_t>(target.frame) - static_cast<std::uint64_t>(inputFrame)
                : static_cast<std::uint64_t>(inputFrame) - static_cast<std::uint64_t>(target.frame);
            if (early && distance > _window.earlyFrames) break;
            if (_resolved[i] || target.lane != lane ||
                distance > (early ? _window.earlyFrames : _window.lateFrames)) continue;
            if (best == _targets.size() || distance < bestDistance ||
                (distance == bestDistance &&
                    (target.frame < _targets[best].frame ||
                     (target.frame == _targets[best].frame && target.id < _targets[best].id)))) {
                best = i;
                bestDistance = distance;
            }
        }
        if (best == _targets.size()) return std::nullopt;
        _resolved[best] = true;
        const auto& target = _targets[best];
        const auto offset = inputFrame < target.frame
            ? -static_cast<std::int64_t>(bestDistance)
            : static_cast<std::int64_t>(bestDistance);
        return MediaTargetMatch{target.id, target.lane, offset};
    }

    /// Advance a nondecreasing playhead and return newly missed target IDs in
    /// frame/lane/ID order. A target expires only strictly after its late edge.
    /// Backward travel returns no value and leaves state untouched.
    std::optional<std::vector<std::uint64_t>> advance(std::int64_t playheadFrame) {
        if (_watermark && playheadFrame < *_watermark) return std::nullopt;
        std::vector<std::uint64_t> misses;
        while (_nextExpiry < _targets.size()) {
            const auto& target = _targets[_nextExpiry];
            if (playheadFrame <= target.frame ||
                static_cast<std::uint64_t>(playheadFrame) -
                    static_cast<std::uint64_t>(target.frame) <= _window.lateFrames) break;
            if (!_resolved[_nextExpiry]) {
                _resolved[_nextExpiry] = true;
                misses.push_back(target.id);
            }
            ++_nextExpiry;
        }
        _watermark = playheadFrame;
        return misses;
    }

private:
    std::vector<MediaTarget> _targets;
    std::vector<bool> _resolved;
    MediaTargetWindow _window{};
    std::size_t _nextExpiry = 0;
    std::optional<std::int64_t> _watermark;
};

} // namespace ayt::device
