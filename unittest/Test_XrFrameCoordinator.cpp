#include <AYTest.h>
#include <AYDevice/XrFrameCoordinator.h>
#include <stdexcept>
#include <string>
#include <vector>

using namespace ayt::device;
namespace {
struct MockXrFrameBackend final : IXrFrameBackend {
    XrWaitResult next{1, 100, true};
    std::string fail;
    std::vector<std::string> calls;
    XrHandControls leftControls{}, rightControls{};
    bool halfTrackedHand = false;
    bool waitFrame(XrWaitResult& out) noexcept override {
        calls.push_back("wait");
        if (fail == "wait") return false;
        out = next;
        return true;
    }
    bool beginFrame() noexcept override {
        calls.push_back("begin");
        return fail != "begin";
    }
    bool locate(std::uint64_t predicted, XrFrameSnapshot& out) noexcept override {
        calls.push_back("locate");
        if (fail == "locate") return false;
        out.predictedDisplayTimeNs = predicted;
        const XrPose pose{{0, 1, 0}, {0, 0, 0, 1}, true, true};
        out.head = pose;
        out.controls = {leftControls, rightControls};
        if (halfTrackedHand) out.hands[0].positionValid = true;
        for (auto& eye : out.eyes) {
            eye.pose = pose;
            eye.projection[0] = eye.projection[5] =
                eye.projection[10] = eye.projection[15] = 1;
        }
        if (fail == "pose") out.eyes[1].pose.orientationValid = false;
        return true;
    }
    bool acquire(XrEye eye, XrEyeImage& image) noexcept override {
        calls.push_back(eye == XrEye::Left ? "acquire-left" : "acquire-right");
        if (fail == "right" && eye == XrEye::Right) return false;
        image.token = eye == XrEye::Left ? 11 : 22;
        return true;
    }
    bool release(XrEye eye, XrEyeImage) noexcept override {
        calls.push_back(eye == XrEye::Left ? "release-left" : "release-right");
        return fail != "release";
    }
    bool endFrame(bool submit) noexcept override {
        calls.push_back(submit ? "end-stereo" : "end-empty");
        return fail != "end";
    }
};
}
TEST_SUITE(XrFrameCoordinatorTests)
TEST_CASE(predicted_poses_and_two_images_submit_in_order) {
    XrFrameCoordinator coordinator;
    MockXrFrameBackend runtime;
    bool callback = false;
    const auto status = coordinator.run(runtime, [&](const auto& frame, const auto& images) {
        callback = true;
        CHECK_INT_EQ(frame.predictedDisplayTimeNs, 100);
        CHECK_INT_EQ(images[0].token, 11);
        CHECK_INT_EQ(images[1].token, 22);
        runtime.calls.push_back("render");
        return true;
    });
    CHECK(callback);
    CHECK_INT_EQ(status, XrFrameStatus::Submitted);
    CHECK_INT_EQ(runtime.calls.size(), 9);
    CHECK(runtime.calls[0] == "wait");
    CHECK(runtime.calls[3] == "acquire-left");
    CHECK(runtime.calls[5] == "render");
    CHECK(runtime.calls[6] == "release-right");
    CHECK(runtime.calls[7] == "release-left");
    CHECK(runtime.calls.back() == "end-stereo");
    CHECK_INT_EQ(coordinator.run(runtime, [](const auto&, const auto&) { return true; }),
                 XrFrameStatus::InvalidTiming);
}
TEST_CASE(acquire_failure_releases_left_and_ends_empty) {
    XrFrameCoordinator coordinator;
    MockXrFrameBackend runtime;
    runtime.fail = "right";
    CHECK_INT_EQ(coordinator.run(runtime, [](const auto&, const auto&) { return true; }),
                 XrFrameStatus::AcquireFailed);
    CHECK(runtime.calls[runtime.calls.size() - 2] == "release-left");
    CHECK(runtime.calls.back() == "end-empty");
}
TEST_CASE(render_exception_and_invalid_pose_do_not_submit_stereo) {
    XrFrameCoordinator coordinator;
    MockXrFrameBackend runtime;
    CHECK_INT_EQ(coordinator.run(runtime, [](const auto&, const auto&) -> bool {
        throw std::runtime_error("render failure");
    }), XrFrameStatus::RenderFailed);
    CHECK(runtime.calls.back() == "end-empty");
    runtime.calls.clear();
    runtime.next = {2, 200, true};
    runtime.fail = "pose";
    CHECK_INT_EQ(coordinator.run(runtime, [](const auto&, const auto&) { return true; }),
                 XrFrameStatus::InvalidPose);
    CHECK(runtime.calls.back() == "end-empty");
}
TEST_CASE(should_render_false_skips_acquire_and_session_reset_allows_new_ids) {
    XrFrameCoordinator coordinator;
    MockXrFrameBackend runtime;
    runtime.next.shouldRender = false;
    CHECK_INT_EQ(coordinator.run(runtime, [](const auto&, const auto&) { return true; }),
                 XrFrameStatus::Skipped);
    CHECK_INT_EQ(runtime.calls.size(), 3);
    coordinator.reset();
    runtime.calls.clear();
    runtime.next.shouldRender = true;
    CHECK_INT_EQ(coordinator.run(runtime, [](const auto&, const auto&) { return true; }),
                 XrFrameStatus::Submitted);
}
TEST_CASE(hand_actions_are_frame_bound_and_invalid_values_end_without_acquire) {
    XrFrameCoordinator coordinator;
    MockXrFrameBackend runtime;
    runtime.leftControls.active = true;
    runtime.leftControls.trigger = 0.75f;
    runtime.leftControls.grip = 0.25f;
    runtime.leftControls.thumbstick = {-0.5f, 1.0f};
    runtime.leftControls.buttons =
        static_cast<std::uint32_t>(XrControllerButton::Primary);
    CHECK_INT_EQ(coordinator.run(runtime, [&](const auto& frame, const auto&) {
        CHECK(frame.controls[0].active);
        CHECK_FLOAT_EQ(frame.controls[0].trigger, 0.75f, 0.0f);
        CHECK_INT_EQ(frame.controls[0].buttons, 1);
        CHECK(!frame.controls[1].active);
        return true;
    }), XrFrameStatus::Submitted);
    runtime.next = {2, 200, true};
    runtime.calls.clear();
    runtime.leftControls.active = false; // Stale press must be cleared.
    CHECK_INT_EQ(coordinator.run(runtime, [](const auto&, const auto&) { return true; }),
                 XrFrameStatus::InvalidAction);
    CHECK(runtime.calls.back() == "end-empty");
    CHECK_INT_EQ(runtime.calls.size(), 4);
    runtime.next = {3, 300, true};
    runtime.leftControls = {};
    runtime.leftControls.active = true;
    runtime.leftControls.thumbstick[0] = 1.1f;
    CHECK_INT_EQ(coordinator.run(runtime, [](const auto&, const auto&) { return true; }),
                 XrFrameStatus::InvalidAction);
}
TEST_CASE(partially_valid_hand_tracking_is_rejected_before_acquire) {
    XrFrameCoordinator coordinator;
    MockXrFrameBackend runtime;
    runtime.halfTrackedHand = true;
    CHECK_INT_EQ(coordinator.run(runtime, [](const auto&, const auto&) { return true; }),
                 XrFrameStatus::InvalidPose);
    CHECK(runtime.calls.back() == "end-empty");
    CHECK_INT_EQ(runtime.calls.size(), 4);
}
TEST_SUITE_END
