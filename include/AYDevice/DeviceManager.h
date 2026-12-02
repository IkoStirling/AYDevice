#pragma once

#include "AYDevice/WindowManager.h"
#include "AYDevice/WindowTypes.h"
#include "AYDevice/KeyboardDevice.h"
#include "AYDevice/MouseDevice.h"
#include "AYDevice/GamepadDevice.h"
#include "AYDevice/TouchDevice.h"
#include "AYDevice/TextInput.h"
#include "AYDevice/InputMapping.h"
#include "AYDevice/DeviceInputEvent.h"

#include <array>
#include <memory>
#include <utility>
#include <vector>

namespace ayt::device {

struct DeviceConfig {
    WindowCreateInfo window;
    bool enableKeyboard = true;
    bool enableMouse = true;
    bool enableGamepad = true;
    bool enableTouch = false;
    bool enableXR = false;
};

// Phase-2: keyboard/mouse + action/axis mapping.
// Phase-3: gamepads (XInput), touch (WM_TOUCH), and text/IME (WM_CHAR / IME).
class DeviceManager {
public:
    DeviceManager();
    ~DeviceManager();

    DeviceManager(const DeviceManager&) = delete;
    DeviceManager& operator=(const DeviceManager&) = delete;

    bool initialize(const DeviceConfig& config);
    void shutdown();
    bool isInitialized() const { return _initialized; }

    WindowManager& window() { return _windowManager; }
    const WindowManager& window() const { return _windowManager; }

    // Input devices (null when disabled in DeviceConfig).
    KeyboardDevice* keyboard() { return _keyboardEnabled ? &_keyboard : nullptr; }
    const KeyboardDevice* keyboard() const { return _keyboardEnabled ? &_keyboard : nullptr; }
    MouseDevice* mouse() { return _mouseEnabled ? &_mouse : nullptr; }
    const MouseDevice* mouse() const { return _mouseEnabled ? &_mouse : nullptr; }

    // Gamepad by slot (0..kMaxGamepads-1). Returns the slot even when
    // disconnected; check isConnected(). Null when gamepads are disabled or
    // the slot is out of range.
    GamepadDevice* gamepad(int slot = 0);
    const GamepadDevice* gamepad(int slot = 0) const;

    // Touch device (null when enableTouch was false).
    TouchDevice* touch() { return _touchEnabled ? &_touch : nullptr; }
    const TouchDevice* touch() const { return _touchEnabled ? &_touch : nullptr; }

    // Text/IME input. Always present; disabled by default — call
    // textInput().setEnabled(true) when a text field takes focus.
    TextInput& textInput() { return _textInput; }
    const TextInput& textInput() const { return _textInput; }

    InputMapping& mapping() { return _mapping; }
    const InputMapping& mapping() const { return _mapping; }

    // Advance per-frame edge state, drain the platform message pump, then poll
    // gamepads. Call once per frame (edges are relative to the previous call).
    void pollEvents();

    // Ordered input listener seam. Listeners are notified during pollEvents,
    // after AYDevice has translated the native event. Wheel events are
    // delivered at the end of the same poll after duplicate Win32 sources are
    // coalesced. The frame-local history is useful for tests/recording.
    DeviceInputListenerId addInputListener(DeviceInputEventCallback callback);
    void removeInputListener(DeviceInputListenerId id);
    /// Ordered decoded events for the current poll, with steady-clock
    /// timestampNs retained from platform decode or synthetic dispatch.
    const std::vector<DeviceInputEvent>& inputEvents() const { return _inputEvents; }

    // Convenience action/axis queries (forward to the mapping).
    bool isActionPressed(const char* action) const { return _mapping.isActionPressed(action); }
    float getAxisValue(const char* axis) const { return _mapping.getAxisValue(axis); }

private:
    void wireInputCallbacks();
    void handleInputEvent(const DeviceInputEvent& event);
    void dispatchInputEvent(const DeviceInputEvent& event);
    void flushPendingWheelEvents();
    void initializePlatformGamepads();
    void shutdownPlatformGamepads();
    void openPlatformGamepad(int deviceIndex);
    void closePlatformGamepad(int32_t instanceId);

    bool _initialized = false;
    bool _keyboardEnabled = false;
    bool _mouseEnabled = false;
    bool _gamepadEnabled = false;
    bool _touchEnabled = false;

    WindowManager  _windowManager;
    KeyboardDevice _keyboard;
    MouseDevice    _mouse;
    std::array<GamepadDevice, kMaxGamepads> _gamepads{
        GamepadDevice{0}, GamepadDevice{1}, GamepadDevice{2}, GamepadDevice{3}};
    std::array<void*, kMaxGamepads> _platformGamepads{};
    std::array<int32_t, kMaxGamepads> _platformGamepadIds{-1, -1, -1, -1};
    TouchDevice    _touch;
    TextInput      _textInput;
    InputMapping   _mapping;

    DeviceInputListenerId _nextInputListenerId = 1;
    std::vector<std::pair<DeviceInputListenerId, std::shared_ptr<DeviceInputEventCallback>>>
        _inputListeners;
    std::vector<DeviceInputEvent> _inputEvents;
    std::vector<DeviceInputEvent> _pendingWheelEvents;
    int _pendingWheelPriority = -1;
};

} // namespace ayt::device
