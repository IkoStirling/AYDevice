# AYDevice

Device subsystem for AY Engine: **window + input** (single module). Input mapping and XR are phased in per [design.md](design.md).

`MediaCalibrationProfiles` keeps up to 64 accepted tap calibration profiles by
input device, output device and effective source-frame rate. `upsert`, `find`
and `erase` manage route changes; `encode` / `decode` exchange a versioned,
checksummed byte blob with game-owned save storage. A failed decode preserves
the previous collection. The game supplies device IDs, metronome presentation
and the save location; this does not measure hardware latency.

> **2026-07-11**：**`AYInput` 独立模块已废弃** — 键盘/鼠标/Action 映射均在 AYDevice。GameLoop 只注册 `DeviceSubSystem`。

## Phase-1 (E3 skeleton)

- `WindowManager` — primary and owned top-level native windows, create/destroy,
  activation/title updates, and typed resize/close/focus/input callbacks
- `createChildWindow()` — interim editor viewport child HWND (E2-interim path)
- `DeviceManager` — owns `WindowManager`, `initialize` / `shutdown` / `pollEvents`

Owned top-level windows receive physical key edges through
`TopLevelWindowCallbacks::onKey`. Set `onKeyRepeat` to receive automatic Win32
keydown messages for that window.

## Phase-2 (input)

- `KeyboardDevice` / `MouseDevice` — per-frame edge detection (pressed / just-pressed / just-released), mouse delta + wheel
- `InputMapping` — Action bindings (keyboard + mouse) and Axis bindings (keyboard key pairs) with query API
- `DeviceManager` — owns keyboard/mouse/mapping; `pollEvents()` advances frame edges then drains the platform pump
- Win32 message → `KeyCode` / `MouseButton` translation wired through `WindowManager` input callbacks

After polling, a key or button tapped within one frame can report both edges
with its final held state false. Action edges follow the combined held state of
all bound sources. A handoff that keeps any source held produces no Action edge.
Fixed-tick snapshots merge each edge flag across polls targeting the same tick
and expose those flags for that tick only.

## Phase-3 (gamepad)

- `GamepadDevice` — XInput backend, up to 4 slots; sticks (deadzoned, normalized -1..1), triggers (0..1), buttons with per-frame edges, and rumble (`setVibration` / `stopVibration`)
- `InputMapping` — Action bindings extended with gamepad buttons; Axis bindings extended with gamepad analog axes (summed with keyboard, gamepad portion clamped)
- `DeviceManager` — `gamepad(slot)` accessor; `pollEvents()` polls all slots each frame (XInput is polled, not event-driven)
- Event-feed API (`setConnected` / `onButtonDown` / `setAxis`) lets the devices and mapping be unit-tested without hardware

## Phase-3 (input profile / rebinding)

- `InputProfile` — serializable snapshot of Action/Axis bindings a player can customize. `applyTo(mapping)` replaces all sources for each named binding in the live `InputMapping`. An empty source list clears that binding. Bindings are neutral string **tokens** so saved configs survive enum reordering and are hand-editable.
- `AYInputNames` — stable enum↔string names for `KeyCode` / `MouseButton` / `GamepadButton` / `GamepadAxis`.
- **AYConfig bridge** (`AYInputProfileConfig`, separate `AYDeviceConfig` target) — persists a profile through AYConfig under `Input.*` dot-keys. Kept out of the core library so `AYDevice` stays free of the AYConfig / nlohmann_json dependency; only consumers that persist bindings link `AYDeviceConfig`.

### Token grammar

| Source | Token |
|--------|-------|
| Keyboard key | `Space`, `A`, `F1` |
| Mouse button | `Mouse:Left` |
| Gamepad button | `Pad:A`, `Pad:DpadUp` |
| Axis key pair (neg/pos) | `A/D` (either side may be empty) |
| Gamepad analog axis | `PadAxis:LeftX`, `PadAxis:RightX*0.5` (optional `*scale`) |

### Config keys (AYConfig)

```
Input.Profile.Name     = "Default"
Input.Actions.Jump     = "Space,Pad:A"
Input.Actions.Fire     = "Mouse:Left"
Input.Axes.MoveX       = "A/D,PadAxis:LeftX"
Input.AxesScale.MoveX  = 1.5
```

Values go through Config's string/float API — human-readable and layerable
(Engine default → User override) in both JSON and INI.

## Phase-3 (touch + text/IME)

- `TouchDevice` — multi-touch contacts with per-frame phases (`Began` / `Moved` / `Stationary` / `Ended` / `Cancelled`), accumulated deltas, and a primary-contact helper. Fed from Win32 `WM_TOUCH` (window registered via `RegisterTouchWindow`, gated on `DeviceConfig::enableTouch`).
- `TextInput` provides committed UTF-8 text (`WM_CHAR`, surrogate-pair aware) and in-progress IME composition (`WM_IME_COMPOSITION`, via `imm32`). The composition cursor is a UTF-8 byte offset at a code point boundary. `setEnabled()` gates delivery to `onCommit` and `onCompositionUpdate` while a text field has focus.
- `DeviceManager` — `touch()` accessor (null unless enabled) and always-present `textInput()`; `pollEvents()` advances their frame state alongside the other devices.

## GameLoop integration (DeviceSubSystem)

`DeviceSubSystem` (separate `AYDeviceSubSystem` target) wraps `DeviceManager` as
a GameLoop `ISubSystem`:

The optional `DeviceInputProvider` adapter is compiled only when
`AY_DEVICE_ENABLE_SCRIPT_BRIDGE` is enabled. The engine sets this switch from
`AY_ENABLE_SCRIPT`, so a client build without scripting still has input polling
and the Device subsystem without linking AYScript.

The default AYApplication Client host installs it through `DeviceRuntimeModule`
(`AYDevice.Runtime`). The explicit `registerSubSystem()` API below remains the
low-level compatibility path for standalone demos and tests.

- Registered as **"Device"** at **priority 0** (initializes and updates first, so
  input is polled before gameplay/physics/UI read it), **Unscaled** time so input
  and window events keep flowing while paused.
- `initialize()` creates the window + devices from a bootstrap `DeviceConfig`;
  `update()` calls `pollEvents()` once per frame; `shutdown()` tears down.
- Static-lib-safe explicit registration (mirrors `RendererSubSystem`), not the
  `REGISTER_SUBSYSTEM` auto-init macro.

```cpp
#include "AYDevice/DeviceSubSystem.h"
using namespace ayt::device;

DeviceConfig config{};
config.window.title = "Game";
DeviceSubSystem::setBootstrapConfig(config);   // before GameLoop::run()
DeviceSubSystem::registerSubSystem();

// Gameplay resolves the same service in standalone Client and Editor hosts:
#include "AYApplication/IEngineHost.h"
if (auto* host = ayt::app::currentEngineHost()) {
    if (auto* devices = ayt::app::deviceManager(*host);
        devices && devices->isInitialized()) {
        bool jump = devices->isActionPressed("Jump");
        void* hwnd = devices->window().getWindowHandle();
    }
}
```

`DeviceSubSystem::findRegistered()` remains available for low-level subsystem
bridges and compatibility tests. New gameplay code should use the Host service
so its acquisition path does not depend on whether Client or Editor owns the
device runtime.

Kept in a separate target so the core `AYDevice` library stays free of the
`AYGameLoop` dependency — the editor uses `DeviceManager` directly without the loop.

## EventBus producers (DeviceSubSystem)

| Event | When |
|-------|------|
| `WindowResizeEvent` | Window size delta after `pollEvents` |
| `WindowCloseEvent` | Close requested |
| `DeviceActionEvent` | Bound InputMapping **just-pressed** / **just-released** (`actionId` = FNV-1a of action name) |

Each poll publishes at most one event per edge kind for an Action. If both
kinds occur, the last event matches the Action's held state at the end of the poll.

**Not** posted: continuous axes / mouse deltas (`DeviceAxisEvent` catalog exists but stays off-bus by design). See [`../AYEventSystem/README.md`](../AYEventSystem/README.md).

### Handing the window to the renderer

`DeviceSubSystem::makeWindowProvider()` returns a `std::function<bool(void*&,
uint32_t&, uint32_t&)>` that reports the live window handle + size once the
subsystem is ready. The application passes it to
`RendererSubSystem::setWindowProvider(...)`, so the renderer fetches its native
surface from the device layer without either module depending on the other's
headers (they meet only through the `std::function` signature). Renderer declares
a `"Device"` subsystem dependency so it initializes after the window exists.

## Backend

Default backend is **Win32** on Windows. Optional SDL2 via CMake:

```cmake
-DAY_DEVICE_USE_SDL2=ON
```

Both backends feed the same keyboard, mouse, touch, UTF-8 text/IME and
InputMapping state. Win32 gamepads use XInput; SDL2 gamepads use
SDL_GameController with hot-plug slot assignment and rumble. Relative mouse
mode is available through `WindowManager::setRelativeMouseMode()` and is
automatically suspended on focus loss.

## Usage

```cpp
#include "AYDevice.h"

ayt::device::DeviceManager devices;
ayt::device::DeviceConfig config{};
config.window.title = "Editor";
config.window.width = 1280;
config.window.height = 720;

devices.initialize(config);
// devices.window().getWindowHandle() -> pass to bgfx / renderer bootstrap
// devices.window().setRelativeMouseMode(true); -> FPS/raw mouse look

// Input (Phase-2)
ayt::device::KeyCode jump[] = { ayt::device::KeyCode::Space };
devices.mapping().bindAction("Jump", jump);
ayt::device::InputMapping::KeyPair moveX[] = {{ ayt::device::KeyCode::A, ayt::device::KeyCode::D }};
devices.mapping().bindAxis("MoveX", moveX);

// Gamepad (Phase-3)
ayt::device::GamepadButton jumpPad[] = { ayt::device::GamepadButton::A };
devices.mapping().bindActionGamepad("Jump", jumpPad);
devices.mapping().bindAxisGamepad("MoveX", ayt::device::GamepadAxis::LeftX);

// per frame:
devices.pollEvents();
bool jumping = devices.isActionPressed("Jump");
float moveAmount = devices.getAxisValue("MoveX");
if (auto* pad = devices.gamepad(0); pad && pad->isConnected()) {
    pad->setVibration(0.5f, 0.5f);
}

devices.shutdown();
```

## Tests

Build and run `AYDevice_Test` after configuring the project. Backend work can
use the smaller `AYDevice_Core_Test`; SDL2 builds additionally provide
`AYDevice_SDL_Test` for native event translation.

## See also

- [design.md](design.md) — full architecture; §10.4 editor integration timeline

## Extended diagnostic observations (2026-10-15)

InputMapping::debugSnapshot is an owner-thread owned view of sorted bindings, Action held/pressed/released and Axis values for frame and fixed-tick scopes. It reports source counts and input simulation tick, caps256 Actions/256 Axes with dropped count, and never polls devices, begins a tick or consumes edges. Editor observation uses the initialized Host DeviceManager.

Regression sources are included. Runtime tests and interactive editor acceptance are deferred for this content task; untested changes remain uncommitted.

## Timestamped input and media frame alignment (2026-10-24)

`DeviceManager::inputEvents()` and input listeners receive each decoded event
with `timestampNs` on the process steady clock. Wheel events retain their
decode time through frame-end coalescing. Synthetic events without a timestamp
are stamped on dispatch. The timestamp measures software decode, so OS queue
delay and device latency still require calibration.

`InputMediaClock` accepts a recent media source-frame cursor observation on
the same steady clock, its effective source-frame rate, and estimated output
latency. `frameAt(event.timestampNs, inputLatencyNs)` estimates the audible
source frame when the physical input occurred. It rejects stale extrapolation
and invalid anchors. Re-anchor after transport or rate changes; games supply
their own notes, judgement windows and calibration acceptance. The core does not
depend on AYAudio, so any playback backend can supply the cursor observation.

`InputMediaCalibration` accepts manual taps paired with known beat source frames.
After five samples it reports a rolling median offset and median absolute
deviation over at most 31 samples; `correctedFrame` subtracts the offset from
later mapped input frames. A game accepts or rejects calibration quality and
provides the metronome/UI. The estimate includes player response bias and is
not a measurement of individual hardware input or output delay.

`MediaCalibrationSession` supplies the missing reusable round around that
estimator. The game provides 5..31 known beat frames, nonoverlapping match
windows, input/output route IDs and effective source rate. Each timestamped
tap is mapped through `InputMediaClock`, paired to one nearest unused beat,
and measured once. Only the configured tap count and jitter limit yield a
route-bound profile; applying it to another device route/rate is rejected.
Invalid setup leaves the previous round intact, and retry starts a fresh
round. The game still owns metronome playback, UI and profile persistence.

`MediaTargetMatcher` consumes those corrected source-frame values against a
game-supplied chart of unique IDs, lanes and frames. `consume` selects the
nearest unresolved target inside asymmetric early/late windows, with stable
ties; call it for timestamped inputs before `advance(playheadFrame)` expires
misses. The matcher is owner-thread state, has a 65,536-target chart cap, and
must be reloaded after a seek or loop. The game decides scoring, note types,
hold behavior, audio transport and presentation.

## XR frame contract foundation (2026-10-26)

`XrFrameCoordinator` enforces a runtime-provided predicted frame's
wait/begin/locate/acquire-both/render/release-both/end ordering. It checks
monotonic frame identity/time, required head/eye poses and projection data,
skips non-renderable frames, and ends begun frames without stereo submission
after callback, pose or image failures. Optional hand tracking is validated
when present. The snapshot also carries independent left/right trigger, grip,
thumbstick and button actions; disconnected hands must clear their controls,
and invalid ranges end the frame without image acquisition. Games map these
values to their own actions. Reset the coordinator when replacing an XR
session. `IXrFrameBackend` is a host adapter contract, not an OpenXR runtime:
native OpenXR loading, graphics binding and headset validation are pending.
