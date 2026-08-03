---
name: 'InputDebugging'
purpose: 'Non-shipping input diagnostics: on-screen touch-point overlay, ShowDebug pages for input devices and device properties, device-listing console commands, and editor hot-plug notifications.'
status: 'production'
---

## Usage Notes

- Every runtime surface is opt-in:
  - `Input.Debug.ShowTouches 1` — draws a circle per active touch point, radius scaled by touch pressure.
  - `ShowDebug Devices` / `ShowDebug DeviceProperty` — platform-user-to-device mappings (hardware id, Slate user index, connection state) and active `UInputDeviceSubsystem` device properties. `Config/Input.ini` exists only to add console autocomplete for these two.
  - `Input.ListAllHardwareDevices` / `Input.LogAllConnectedDevices` — log-only, `ECVF_Cheat`, work without a viewport.
- Build-configuration matrix: the `.uplugin` deny-lists the runtime module in Shipping, and its debug functionality is additionally compiled under `SUPPORT_TOUCH_INPUT_DISPLAY` / `SUPPORT_INPUT_DEVICE_DEBUGGING` (default `!UE_BUILD_SHIPPING`, overridable by defining them externally) — both gates must change to ship any of it. In a cooked Test client the touch overlay and console commands work, but the `ShowDebug` pages are dead: the `AHUD::OnShowDebugInfo` hook is compiled out with `ENABLE_DRAW_DEBUG`, which is 0 in Test without editor.
- Do not link against this plugin: the runtime module has no `Public/` headers and does not exist in Shipping, so any hard module reference breaks Shipping links. Detect it via the `InputDebuggingInterface` modular feature; its header (`IInputDebuggingInterface.h`) lives in InputCore so callers can query availability in configurations where the plugin is absent.
- The touch overlay draws through `UDebugDrawService` under the `InputDebugVisualizer` show flag (on by default wherever this module exists); the Slate input preprocessor feeding it is not installed on dedicated servers or commandlets.
- In editor targets the runtime module also services PIE's "simulated device mapping policy": edits to that `ULevelEditorPlaySettings` field re-drive `IPlatformInputDeviceMapper::HandleInputDevicePolicyChanged`, falling back to `UInputPlatformSettings::DeviceMappingPolicy` when simulation is turned off.
- InputDebuggingEditor's device hot-plug toasts persist their "Don't show this again" choice as `SuppressInputDeviceConnectionChangeNotification` under `[InputDebuggingEditor]` in `EditorPerProjectUserSettings`; the module no-ops entirely when the process has no project name.

## Testing

- No automated tests; verification is manual (overlay/HUD inspection and log output). Draw-path changes should be checked in a Test-configuration client as well as Development — Test is the leanest configuration that still compiles this module, and it lacks several engine draw helpers.

## Dependencies

- All dependencies are Private except `UnrealEd`, added publicly to the runtime module when `Target.bBuildEditor` for the PIE policy hookup. Keep new dependencies Private; editor-only ones must sit behind `Target.bBuildEditor` plus `WITH_EDITOR`.
- No engine or game module lists `InputDebugging` in a `.Build.cs`, and none may (see the Shipping note above).

## Adding new code

- New input debug visualization or command? Runtime `InputDebugging` module, wrapped in one of the `SUPPORT_*` macros (or a new `#if !defined(...)`-defaulted macro following that pattern) so targets can force it on or off.
- Editor-only UX — notifications, Slate styles, settings? `InputDebuggingEditor`. Editor-only behavior of a runtime debug tool stays in the runtime module behind `WITH_EDITOR`, like the PIE policy hookup.
- New `ShowDebug` page? Hook `AHUD::OnShowDebugInfo` inside `#if ENABLE_DRAW_DEBUG` and add a matching autocomplete entry to `Config/Input.ini`; remember it will not exist in Test.
- API other modules should call? Extend `IInputDebuggingInterface` in InputCore instead of adding `Public/` headers here — the plugin must stay link-invisible.

## Deviations

- The runtime module's public contract (`IInputDebuggingInterface`) is declared in InputCore, and the module itself has no `Public/` folder. Reason: the module is deny-listed in Shipping, so anything referenceable from other modules must live in a module that always exists.
- A Runtime-type module takes a Public `UnrealEd` dependency in editor targets. Reason: it must observe `ULevelEditorPlaySettings::SimulatedDeviceMappingPolicyPostEditChange` for the PIE device-mapping simulation to retarget the real device mapper.
- Touch circles are hand-rolled `FCanvasLineItem` loops instead of `DrawDebugCanvas2DCircle`. Reason: that helper is an empty stub in Test, and the overlay must work in Test builds.

## See also

- `Engine/Source/Runtime/InputCore/Public/IInputDebuggingInterface.h` — the modular-feature contract this plugin implements and the supported way to detect it at runtime.
