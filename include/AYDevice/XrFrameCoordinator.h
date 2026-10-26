#pragma once

#include <array>
#include <cmath>
#include <cstdint>
#include <functional>

namespace ayt::device {

enum class XrEye : std::uint8_t { Left, Right };
/// Predicted tracking pose converted to engine LH/Y-up/+Z space by the host.
struct XrPose {
    std::array<float, 3> position{};
    std::array<float, 4> orientation{0, 0, 0, 1};
    bool positionValid = false;
    bool orientationValid = false;
};
struct XrEyeView {
    XrPose pose;
    /// Projection in engine row-major storage / column-vector convention;
    /// the runtime adapter converts its native matrix before locate returns.
    std::array<float, 16> projection{};
};
enum class XrControllerButton : std::uint32_t {
    Primary = 1u, Secondary = 2u, Thumbstick = 4u, Menu = 8u
};
/// Backend-neutral action values sampled for this frame. Each hand is
/// independent of its tracking pose; active=false must clear all values so a
/// disconnected controller cannot replay stale presses. Games assign actions
/// to these controls and decide whether an interaction requires valid pose.
struct XrHandControls {
    bool active = false;
    float trigger = 0.0f, grip = 0.0f;
    std::array<float, 2> thumbstick{};
    std::uint32_t buttons = 0;
};
struct XrFrameSnapshot {
    std::uint64_t frameId = 0;
    std::uint64_t predictedDisplayTimeNs = 0;
    XrPose head;
    std::array<XrPose, 2> hands{}; // optional tracking; invalid is allowed.
    /// Independent left/right action snapshots sampled at predicted display time.
    std::array<XrHandControls, 2> controls{};
    std::array<XrEyeView, 2> eyes{};
};
struct XrWaitResult {
    std::uint64_t frameId = 0;
    std::uint64_t predictedDisplayTimeNs = 0;
    bool shouldRender = false;
};
struct XrEyeImage { std::uint64_t token = 0; };

/// Host adapter for an XR runtime's wait/begin/locate/acquire/release/end API.
/// The engine does not claim a headset implementation from this interface.
class IXrFrameBackend {
public:
    virtual ~IXrFrameBackend() = default;
    virtual bool waitFrame(XrWaitResult&) noexcept = 0;
    virtual bool beginFrame() noexcept = 0;
    virtual bool locate(std::uint64_t predictedDisplayTimeNs,
                        XrFrameSnapshot&) noexcept = 0;
    virtual bool acquire(XrEye, XrEyeImage&) noexcept = 0;
    virtual bool release(XrEye, XrEyeImage) noexcept = 0;
    virtual bool endFrame(bool submitStereo) noexcept = 0;
};

enum class XrFrameStatus {
    Submitted, Skipped, WaitFailed, InvalidTiming, BeginFailed,
    LocateFailed, InvalidPose, AcquireFailed, RenderFailed,
    ReleaseFailed, EndFailed, InvalidAction
};

/// Enforces one XR frame transaction and cleanup after every begun frame.
/// The render callback receives borrowed image tokens and predicted poses;
/// it must finish both eye renders before returning. Reset on session restart.
class XrFrameCoordinator {
public:
    using RenderEyes = std::function<bool(const XrFrameSnapshot&,
                                           const std::array<XrEyeImage, 2>&)>;

    /// Complete one wait/begin/locate/acquire/render/release/end transaction.
    /// A failed acquire must not retain an image; backend methods are noexcept.
    XrFrameStatus run(IXrFrameBackend& backend, const RenderEyes& renderEyes) {
        XrWaitResult wait{};
        if (!backend.waitFrame(wait)) return XrFrameStatus::WaitFailed;
        if (!wait.frameId || !wait.predictedDisplayTimeNs ||
            wait.frameId <= _lastFrameId ||
            wait.predictedDisplayTimeNs <= _lastPredictedTimeNs)
            return XrFrameStatus::InvalidTiming;
        if (!backend.beginFrame()) return XrFrameStatus::BeginFailed;
        _lastFrameId = wait.frameId;
        _lastPredictedTimeNs = wait.predictedDisplayTimeNs;
        if (!wait.shouldRender)
            return backend.endFrame(false) ? XrFrameStatus::Skipped
                                           : XrFrameStatus::EndFailed;
        XrFrameSnapshot snapshot{};
        snapshot.frameId = wait.frameId;
        snapshot.predictedDisplayTimeNs = wait.predictedDisplayTimeNs;
        if (!backend.locate(wait.predictedDisplayTimeNs, snapshot))
            return endEmpty(backend, XrFrameStatus::LocateFailed);
        // Runtime cannot replace the frame identity or presentation time.
        if (snapshot.frameId != wait.frameId ||
            snapshot.predictedDisplayTimeNs != wait.predictedDisplayTimeNs ||
            !valid(snapshot.head) || !valid(snapshot.eyes[0].pose) ||
            !valid(snapshot.eyes[1].pose) ||
            !validOptional(snapshot.hands[0]) ||
            !validOptional(snapshot.hands[1]) ||
            !validProjection(snapshot.eyes[0].projection) ||
            !validProjection(snapshot.eyes[1].projection))
            return endEmpty(backend, XrFrameStatus::InvalidPose);
        if (!validControls(snapshot.controls[0]) ||
            !validControls(snapshot.controls[1]))
            return endEmpty(backend, XrFrameStatus::InvalidAction);
        std::array<XrEyeImage, 2> images{};
        if (!backend.acquire(XrEye::Left, images[0]) || !images[0].token)
            return endEmpty(backend, XrFrameStatus::AcquireFailed);
        if (!backend.acquire(XrEye::Right, images[1]) || !images[1].token) {
            const bool released = backend.release(XrEye::Left, images[0]);
            return endEmpty(backend, released ? XrFrameStatus::AcquireFailed
                                              : XrFrameStatus::ReleaseFailed);
        }
        bool rendered = false;
        try { rendered = renderEyes && renderEyes(snapshot, images); }
        catch (...) { rendered = false; }
        const bool rightReleased = backend.release(XrEye::Right, images[1]);
        const bool leftReleased = backend.release(XrEye::Left, images[0]);
        const bool releaseOk = rightReleased && leftReleased;
        const bool submitted = rendered && releaseOk;
        if (!backend.endFrame(submitted)) return XrFrameStatus::EndFailed;
        if (!releaseOk) return XrFrameStatus::ReleaseFailed;
        return rendered ? XrFrameStatus::Submitted : XrFrameStatus::RenderFailed;
    }

    void reset() noexcept { _lastFrameId = _lastPredictedTimeNs = 0; }

private:
    static bool valid(const XrPose& pose) noexcept {
        if (!pose.positionValid || !pose.orientationValid) return false;
        for (auto value : pose.position) if (!std::isfinite(value)) return false;
        float length = 0;
        for (auto value : pose.orientation) {
            if (!std::isfinite(value)) return false;
            length += value * value;
        }
        return length > 0.9f && length < 1.1f;
    }
    static bool validOptional(const XrPose& pose) noexcept {
        return (!pose.positionValid && !pose.orientationValid) || valid(pose);
    }
    static bool validControls(const XrHandControls& controls) noexcept {
        if (controls.buttons & ~0x0fu) return false;
        if (!controls.active)
            return controls.buttons == 0 && controls.trigger == 0.0f &&
                controls.grip == 0.0f && controls.thumbstick[0] == 0.0f &&
                controls.thumbstick[1] == 0.0f;
        return std::isfinite(controls.trigger) &&
            controls.trigger >= 0.0f && controls.trigger <= 1.0f &&
            std::isfinite(controls.grip) && controls.grip >= 0.0f &&
            controls.grip <= 1.0f &&
            std::isfinite(controls.thumbstick[0]) &&
            controls.thumbstick[0] >= -1.0f && controls.thumbstick[0] <= 1.0f &&
            std::isfinite(controls.thumbstick[1]) &&
            controls.thumbstick[1] >= -1.0f && controls.thumbstick[1] <= 1.0f;
    }
    static bool validProjection(const std::array<float, 16>& matrix) noexcept {
        bool nonzero = false;
        for (auto value : matrix) {
            if (!std::isfinite(value)) return false;
            nonzero |= value != 0;
        }
        return nonzero;
    }
    static XrFrameStatus endEmpty(IXrFrameBackend& backend,
                                  XrFrameStatus status) noexcept {
        return backend.endFrame(false) ? status : XrFrameStatus::EndFailed;
    }
    std::uint64_t _lastFrameId = 0;
    std::uint64_t _lastPredictedTimeNs = 0;
};

} // namespace ayt::device
