---
name: 'EnhancedInput'
purpose: 'Runtime input framework that turns raw key input into data-asset-driven Input Actions via per-player mapping contexts, triggers, and modifiers'
status: 'production'
status_remark: 'several surfaces (user settings, world subsystem, input modes) are config-gated off by default'
---

## Status

Core action/mapping-context processing is stable and on by default engine-wide. Newer surfaces stay dark until a project opts in via `UEnhancedInputDeveloperSettings`: `bEnableUserSettings` (persistent player key rebinding), `bEnableWorldSubsystem` (experimental; input outside player controllers), and `bEnableInputModeFiltering`. `UInputMappingContext` key storage has moved from the deprecated `Mappings` array (5.7) to `DefaultKeyMappings` plus per-profile overrides; new code reads mappings through `ForEachKeyMapping`/`GetMappingsForProfile`, not the old array.

## Usage Notes

- Nothing in this module runs unless the project's `UInputSettings` `DefaultPlayerInputClass`/`DefaultInputComponentClass` (in `DefaultInput.ini`) are `UEnhancedPlayerInput`/`UEnhancedInputComponent` or subclasses — all evaluation happens inside `UEnhancedPlayerInput`. A custom `UPlayerInput` subclass that does not derive from `UEnhancedPlayerInput` silently disables the whole system.
- Gameplay code talks to the system through `IEnhancedInputSubsystemInterface` implementations (`UEnhancedInputLocalPlayerSubsystem` per player), not by mutating `UEnhancedPlayerInput` directly.
- Triggers and modifiers configured on `UInputAction`/`UInputMappingContext` assets are duplicated into per-player instances when control mappings are rebuilt. Pointers into live mappings are invalidated by any rebuild, and runtime edits to the assets do nothing until `RequestRebuildControlMappings` — which is itself deferred, applying on the next input tick, not synchronously.
- For synthetic input (automation, accessibility) use the subsystem's `InjectInputForAction`/`InjectInputForPlayerMapping` rather than fabricating hardware key events upstream.
- `ShowDebug EnhancedInput` dumps the applied contexts and action states per player at runtime.

## Testing

- Tests live in the sibling `EnhancedInputTestSuite` module (UncookedOnly, never precompiled) and run under the automation framework as `Input.*`. `InputTestFramework.h` provides GIVEN/WHEN/THEN helpers and a controllable player that ticks input without hardware.
- Fixes to processing logic (trigger state machine, accumulation, consumption) are expected to land with a covering test and a run of the `Input.*` suite.

## Dependencies

- The only public dependency is `GameplayTags` (tag queries appear in public headers for input-mode filtering). Public headers do reference `Engine` and `InputCore` types while those remain private dependencies — the module assumes every consumer already depends on `Engine` itself; it is not usable from Core-only modules.
- Runtime module, loaded `PreDefault` so its classes exist before game modules load and before `DefaultInput.ini` class references resolve. Editor-only code cannot live here — it belongs in the sibling `InputEditor` module.

## Adding new code

- New trigger or modifier? Subclass `UInputTrigger`/`UInputModifier` in `InputTriggers.h`/`InputModifiers.h`. They are instanced, per-player-duplicated UObjects: keep all state on the instance and expect `UpdateState`/`ModifyRaw` to run every frame for every mapping they are attached to.
- Editor-only code (asset definitions, customizations, editor-time input)? `InputEditor`. Blueprint node? `InputBlueprintNodes` (UncookedOnly). Neither may be referenced from this module.
- New project-facing toggle? Config `UPROPERTY` on `UEnhancedInputDeveloperSettings` defaulting to the old behavior; mirror it to a CVar via the `ConsoleVariable` meta only if it must be flippable at runtime.
- Renaming or moving any reflected type, function, or property? Add a redirect in `Config/DefaultEnhancedInput.ini` (existing pattern there) — shipped assets and configs reference these names.

## Performance Expectations

- Trigger/modifier evaluation is per-mapping, per-player, per-frame; no allocations or asset loads in `UpdateState`/`ModifyRaw` implementations.
- Control-mapping rebuilds duplicate every instanced trigger and modifier; they are priced for context add/remove frequency. Never wire anything to request a rebuild per frame.

## See also

- `../InputEditor` — sibling editor module: asset definitions and customizations, editor-time input subsystem, auto-upgrade of projects still on the legacy input classes.
- `../InputBlueprintNodes` — UncookedOnly K2 event nodes for Input Actions.
- `../EnhancedInputTestSuite` — where this module's automation tests live.
- `Engine/Source/Runtime/Engine` (`GameFramework/PlayerInput.h`, `GameFramework/InputSettings.h`) — the legacy input system this replaces; `UEnhancedPlayerInput` derives from `UPlayerInput`, and legacy interop (`bConsumesActionAndAxisMappings`) sits on that boundary.
