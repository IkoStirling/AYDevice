#include "AYDevice/MouseDevice.h"

namespace ayt::device {

MouseDevice::MouseDevice() = default;

int MouseDevice::index(MouseButton button)
{
    const int i = static_cast<int>(button);
    if (i < 0 || i >= kMouseButtonCount) {
        return -1;
    }
    return i;
}

void MouseDevice::newFrame()
{
    _buttonFrame.newFrame();
    _delta = Vector2{};
    _wheelDelta = 0.0f;
}

void MouseDevice::onMove(float x, float y)
{
    if (_hasLastPosition) {
        _delta.x += x - _position.x;
        _delta.y += y - _position.y;
    }
    _position = Vector2{x, y};
    _hasLastPosition = true;
}

void MouseDevice::onRelativeMove(float deltaX, float deltaY)
{
    _delta.x += deltaX;
    _delta.y += deltaY;
}

void MouseDevice::onButtonDown(MouseButton button)
{
    const int i = index(button);
    if (i >= 0) _buttonFrame.set(i, true);
}

void MouseDevice::onButtonUp(MouseButton button)
{
    const int i = index(button);
    if (i >= 0) _buttonFrame.set(i, false);
}

void MouseDevice::onWheel(float delta)
{
    _wheelDelta += delta;
}

void MouseDevice::releaseAllButtons()
{
    _buttonFrame.releaseAll();
    _delta = Vector2{};
    _wheelDelta = 0.0f;
    _hasLastPosition = false;
}

void MouseDevice::reset()
{
    _buttonFrame.reset();
    _position = Vector2{};
    _delta = Vector2{};
    _wheelDelta = 0.0f;
    _hasLastPosition = false;
}

bool MouseDevice::isButtonPressed(MouseButton button) const
{
    const int i = index(button);
    return i >= 0 && _buttonFrame.held(i);
}

bool MouseDevice::isButtonJustPressed(MouseButton button) const
{
    const int i = index(button);
    return i >= 0 && _buttonFrame.justPressed(i);
}

bool MouseDevice::isButtonJustReleased(MouseButton button) const
{
    const int i = index(button);
    return i >= 0 && _buttonFrame.justReleased(i);
}

} // namespace ayt::device
