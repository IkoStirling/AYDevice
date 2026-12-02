#pragma once

#include <bitset>
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace ayt::device::detail {

struct ButtonTransition {
    std::uint64_t order;
    int index;
    bool pressed;
};

inline std::uint64_t nextButtonTransitionOrder()
{
    // The platform pump and action queries run on the device owner thread.
    // Use the same order across keyboard, mouse and gamepad on that thread.
    static thread_local std::uint64_t order = 0;
    return ++order;
}

template<std::size_t Count>
class ButtonFrame {
public:
    void newFrame()
    {
        _start = _current;
        _pressed.reset();
        _released.reset();
        _transitions.clear();
    }

    void set(int index, bool pressed)
    {
        if (_current[index] == pressed) return;
        _transitions.push_back({nextButtonTransitionOrder(), index, pressed});
        _current[index] = pressed;
        (pressed ? _pressed : _released).set(index);
    }

    // A polled gamepad sample changes its buttons together. Record newly
    // pressed buttons first so a swap among held alternatives has no gap.
    void sample(const std::bitset<Count>& buttons)
    {
        for (int i = 0; i < static_cast<int>(Count); ++i) {
            if (buttons[i]) set(i, true);
        }
        for (int i = 0; i < static_cast<int>(Count); ++i) {
            if (!buttons[i]) set(i, false);
        }
    }

    void releaseAll()
    {
        for (int i = 0; i < static_cast<int>(Count); ++i) set(i, false);
    }

    void reset()
    {
        _current.reset();
        newFrame();
    }

    bool held(int index) const { return _current[index]; }
    bool heldAtStart(int index) const { return _start[index]; }
    bool justPressed(int index) const { return _pressed[index]; }
    bool justReleased(int index) const { return _released[index]; }
    std::span<const ButtonTransition> transitions() const { return _transitions; }

private:
    std::bitset<Count> _current;
    std::bitset<Count> _start;
    std::bitset<Count> _pressed;
    std::bitset<Count> _released;
    std::vector<ButtonTransition> _transitions;
};

} // namespace ayt::device::detail
