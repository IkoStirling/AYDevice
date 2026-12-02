#include "AYDevice/InputProfile.h"

#include "AYDevice/InputNames.h"
#include "AYDevice/InputMapping.h"

#include <charconv>
#include <cmath>

namespace ayt::device {

namespace {

constexpr std::string_view kMousePrefix = "Mouse:";
constexpr std::string_view kPadPrefix = "Pad:";
constexpr std::string_view kPadAxisPrefix = "PadAxis:";

bool startsWith(std::string_view text, std::string_view prefix)
{
    return text.size() >= prefix.size() && text.compare(0, prefix.size(), prefix) == 0;
}

// Parse an optional "*scale" suffix; returns the token without the suffix.
std::string_view splitScale(std::string_view token, float& scale)
{
    scale = 1.0f;
    const size_t star = token.find('*');
    if (star == std::string_view::npos) {
        return token;
    }
    const std::string_view scaleText = token.substr(star + 1);
    float parsed = 1.0f;
    const auto* begin = scaleText.data();
    const auto* end = begin + scaleText.size();
    const auto result = std::from_chars(begin, end, parsed);
    if (result.ec != std::errc{} || result.ptr != end || !std::isfinite(parsed)) return {};
    scale = parsed;
    return token.substr(0, star);
}

} // namespace

void InputProfile::setAction(std::string_view action, std::vector<std::string> tokens)
{
    _actions[std::string(action)] = std::move(tokens);
}

void InputProfile::addActionToken(std::string_view action, std::string token)
{
    _actions[std::string(action)].push_back(std::move(token));
}

void InputProfile::clearAction(std::string_view action)
{
    _actions.erase(std::string(action));
}

const std::vector<std::string>* InputProfile::actionTokens(std::string_view action) const
{
    auto it = _actions.find(std::string(action));
    return it != _actions.end() ? &it->second : nullptr;
}

void InputProfile::setAxis(std::string_view axis, std::vector<std::string> tokens, float scale)
{
    AxisEntry& entry = _axes[std::string(axis)];
    entry.tokens = std::move(tokens);
    entry.scale = scale;
}

void InputProfile::clearAxis(std::string_view axis)
{
    _axes.erase(std::string(axis));
}

const std::vector<std::string>* InputProfile::axisTokens(std::string_view axis) const
{
    auto it = _axes.find(std::string(axis));
    return it != _axes.end() ? &it->second.tokens : nullptr;
}

float InputProfile::axisScale(std::string_view axis) const
{
    auto it = _axes.find(std::string(axis));
    return it != _axes.end() ? it->second.scale : 1.0f;
}

std::vector<std::string> InputProfile::actionNames() const
{
    std::vector<std::string> names;
    names.reserve(_actions.size());
    for (const auto& [actionName, _] : _actions) {
        names.push_back(actionName);
    }
    return names;
}

std::vector<std::string> InputProfile::axisNames() const
{
    std::vector<std::string> names;
    names.reserve(_axes.size());
    for (const auto& [axisName, _] : _axes) {
        names.push_back(axisName);
    }
    return names;
}

void InputProfile::clear()
{
    _actions.clear();
    _axes.clear();
}

int InputProfile::applyTo(InputMapping& mapping) const
{
    // Discard-failure overload. Implemented by delegating to the
    // diagnostic overload with a thread-local sink so we don't have
    // to duplicate the apply logic. The sink is discarded on return.
    ApplyFailures sink;
    return applyTo(mapping, sink);
}

int InputProfile::applyTo(InputMapping& mapping,
                          ApplyFailures& failures) const
{
    int failed = 0;
    failures.clear();  // L18 (2026-08-26): always reset, even on no-op.

    auto record = [&](const std::string& binding,
                      const std::string& token,
                      std::string_view reason) {
        failures.push_back(ApplyFailure{binding, token, std::string(reason)});
    };

    for (const auto& [action, tokens] : _actions) {
        std::vector<KeyCode>       keys;
        std::vector<MouseButton>   mouseButtons;
        std::vector<GamepadButton> padButtons;

        for (const std::string& token : tokens) {
            const std::string_view view = token;
            if (startsWith(view, kMousePrefix)) {
                MouseButton button;
                if (mouseButtonFromName(view.substr(kMousePrefix.size()), button)) {
                    mouseButtons.push_back(button);
                } else {
                    record(action, token, "unknown mouse button");
                    ++failed;
                }
            } else if (startsWith(view, kPadPrefix)) {
                GamepadButton button;
                if (gamepadButtonFromName(view.substr(kPadPrefix.size()), button)) {
                    padButtons.push_back(button);
                } else {
                    record(action, token, "unknown gamepad button");
                    ++failed;
                }
            } else {
                const KeyCode key = keyCodeFromName(view);
                if (key != KeyCode::Unknown) {
                    keys.push_back(key);
                } else {
                    record(action, token, "unknown key");
                    ++failed;
                }
            }
        }

        mapping.clearAction(action);
        if (!keys.empty()) {
            mapping.bindAction(action, keys);
        }
        if (!mouseButtons.empty()) {
            mapping.bindActionMouse(action, mouseButtons);
        }
        if (!padButtons.empty()) {
            mapping.bindActionGamepad(action, padButtons);
        }
    }

    for (const auto& [axis, entry] : _axes) {
        mapping.clearAxis(axis);
        std::vector<InputMapping::KeyPair> pairs;

        for (const std::string& token : entry.tokens) {
            const std::string_view view = token;
            if (startsWith(view, kPadAxisPrefix)) {
                float scale = 1.0f;
                const std::string_view axisPart =
                    splitScale(view.substr(kPadAxisPrefix.size()), scale);
                GamepadAxis gamepadAxis;
                if (axisPart.empty()) {
                    record(axis, token, "invalid gamepad axis or scale");
                    ++failed;
                    continue;
                }
                if (gamepadAxisFromName(axisPart, gamepadAxis)) {
                    mapping.bindAxisGamepad(axis, gamepadAxis, scale);
                } else {
                    record(axis, token, "unknown gamepad axis");
                    ++failed;
                }
                continue;
            }

            // Key pair "neg/pos"; either side may be empty.
            // L21 (2026-08-26): a token that is a bare "/" has both
            // sides empty and yields nothing useful — record it as a
            // failure rather than silently skipping.
            InputMapping::KeyPair pair{};
            const size_t slash = view.find('/');
            const std::string_view negName = slash == std::string_view::npos
                ? std::string_view{}
                : view.substr(0, slash);
            const std::string_view posName = slash == std::string_view::npos
                ? view
                : view.substr(slash + 1);

            if (negName.empty() && posName.empty()) {
                record(axis, token, "empty key pair (bare '/')");
                ++failed;
                continue;
            }

            bool ok = false;
            std::string failReason;
            if (!negName.empty()) {
                pair.negative = keyCodeFromName(negName);
                if (pair.negative != KeyCode::Unknown) {
                    ok = true;
                } else {
                    failReason = "unknown negative key '" + std::string(negName) + "'";
                }
            }
            if (!posName.empty()) {
                pair.positive = keyCodeFromName(posName);
                if (pair.positive != KeyCode::Unknown) {
                    ok = true;
                } else if (!failReason.empty()) {
                    failReason += "; unknown positive key '" + std::string(posName) + "'";
                } else {
                    failReason = "unknown positive key '" + std::string(posName) + "'";
                }
            }
            if (ok && failReason.empty()) {
                pairs.push_back(pair);
            } else {
                record(axis, token, failReason);
                ++failed;
            }
        }

        if (!pairs.empty()) {
            mapping.bindAxis(axis, pairs, entry.scale);
        }
    }

    return failed;
}

InputProfile InputProfile::makeDefault()
{
    InputProfile profile;
    profile.name = "Default";
    profile.setAction("Jump", {"Space", "Pad:A"});
    profile.setAction("Fire", {"Mouse:Left", "Pad:RightBumper"});
    profile.setAxis("MoveX", {"A/D", "PadAxis:LeftX"});
    profile.setAxis("MoveY", {"S/W", "PadAxis:LeftY"});
    return profile;
}

} // namespace ayt::device
