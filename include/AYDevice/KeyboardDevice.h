#pragma once
// AYDevice/KeyboardDevice.h - Keyboard state with per-frame edge detection

#include "AYDevice/InputDevice.h"
#include "AYDevice/InputTypes.h"
#include "AYDevice/detail/ButtonFrame.h"

namespace ayt::device {

// Tracks pressed state for every KeyCode plus this-frame edges.
//
// Event flow per frame:
//   1. newFrame()            -> snapshot starting state and clear edges
//   2. onKeyDown/onKeyUp ... -> platform feeds this frame's key events
//   3. queries               -> isKeyPressed / isKeyJustPressed / ...
class KeyboardDevice final : public IInputDevice {
public:
    KeyboardDevice();

    // ===== IInputDevice =====
    void newFrame() override;
    bool isConnected() const override { return true; }
    const char* deviceType() const override { return "Keyboard"; }

    // ===== Event feed (called by the platform layer) =====
    void onKeyDown(KeyCode key);
    void onKeyUp(KeyCode key);
    // Release held keys, recording their release edges for this frame.
    void releaseAll();
    void reset();

    // ===== Queries =====
    bool isKeyPressed(KeyCode key) const;
    bool isKeyJustPressed(KeyCode key) const;   // down transition this frame
    bool isKeyJustReleased(KeyCode key) const;  // up transition this frame

private:
    friend class InputMapping;
    static int index(KeyCode key);
    static bool inRange(KeyCode key);  // L17 (2026-08-26)

    detail::ButtonFrame<kKeyCodeCount> _buttonFrame;
};

} // namespace ayt::device
