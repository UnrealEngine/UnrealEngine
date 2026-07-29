---
name: GameFeatures
purpose: 'Runtime lifecycle for Game Feature Plugins - the per-plugin state machine and the ref-counted state handles that drive it.'
status: production
---

## Purpose

Every Game Feature Plugin state change runs through this module's subsystem and per-plugin state machine. The sibling GameFeaturesEditor module is authoring and validation UI driving the same public entry points, and it depends on this module, never the reverse. Consumers extend through `UGameFeatureAction` (per-feature behavior), `UGameFeaturesProjectPolicies` (project-wide policy and boot), `IGameFeatureStateChangeObserver` (game-wide reactions), and `UGameFeaturesSubsystemSettings` (hotfix enable/disable lists, load-state bundles). The state machine itself is not an extension point; new Game Feature Plugins start from the bundled templates.

## Status

- `FPluginString` is mid-migration to UTF-8: `FString` by default unless `UE_GAME_FEATURE_PLUGIN_DETAILS_USE_UTF8_STRING` is defined to 1; non-editor uses of the `FString` form are deprecated.
- Batch processing (`bBatchProcess`) only functions with `GameFeaturePlugin.UseNewExecutor=0`; the new executor is the default.
- Do not build public API on the state-handle completion-delegate aliases; that shape may still change.

## Usage Notes

- The public target states (`EGameFeatureTargetState`) are an ordered ladder: `Installed` (content present on disk, not mounted), `Registered` (mounted, its GameFeatureData loaded and asset-registry information known, gameplay assets not loaded), `Loaded` (the policy-declared preload set is in memory, feature not on), `Active` (its actions have run - the feature is live). Request the lowest state that serves the need.
- Boot starts in the project policy: the default policy's `InitGameFeatureManager` scans for built-in Game Feature Plugins and drives each to the initial state its `.uplugin` declares (`BuiltInInitialFeatureState`) - that declared state is also the floor a built-in is never downgraded below. Startup loads are synchronous by default policy (`GameFeaturePlugin.AsyncLoad` governs later loads only), and the amortized load path spreads built-ins across frames. `Activate=true` dependency edges are resolved before boot transitions begin.
- The default policy is shipping-usable: it selects client or server data by runtime type. Subclass `UGameFeaturesProjectPolicies` when you need plugin filtering, a preload list, custom boot behavior, or non-file plugin URLs.
- After boot, drive lifetime with `FGameFeatureStateHandle`: the direct `UnloadGameFeaturePlugin`/`DeactivateGameFeaturePlugin` entry points are not ref-counted, so releasing one dependent downgrades shared dependencies even while another still requires them. The direct calls remain supported.
- Handle references are per plugin name and only ever raise a plugin's required state (`AddOrUpdateReference` cannot lower one, despite the name). Releasing the last reference downgrades a built-in to its declared floor and terminates a non-built-in; `KeepRegistered` caps the downgrade at `Registered`. Release during engine exit deliberately no-ops.
- Choosing an extension surface: per-feature behavior goes in a `UGameFeatureAction` on the feature's GameFeatureData - prefer this, especially when data is involved. Use `IGameFeatureStateChangeObserver` for game-wide reactions to any plugin's transitions - it also surfaces download, mount, and pause events actions never see.
- Actions must consult `ShouldApplyToWorldContext` in multi-world and PIE. Observers are created in your `UGameFeaturesProjectPolicies` subclass and registered via `AddObserver` with an update mode; `CurrentAndFuture` replays existing plugin states and is expensive with many plugins.
- State transitions are game-thread only. The per-method THREAD SAFETY comments in `GameFeaturesSubsystem.h` and `GameFeaturesProjectPolicies.h` are the contract. A derived policy reports `None` from `GetThreadSafetyVersion()` unless it overrides it, and the declaration is unenforced: claim a version only if every method it covers is actually thread-safe.
- Plugin identity is the URL's identifying subset, not the full URL: two URLs differing only in options are the same plugin. Transient data belongs in `FGameFeatureProtocolOptions`, never in the URL. Build URLs with the `GetPluginURL_*` helpers, never by hand.
- `PauseDeactivationUntilComplete`/`PauseUntilComplete` return a delegate that must be invoked on the game thread; a dropped delegate wedges the machine permanently.

## Testing

- Latent automation tests live in `Private/Tests/` (compiled only under `WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR`); they synthesize throwaway `.uplugin` fixtures under the project Plugins directory, so they require a writable project.
- They exercise the `file:` protocol only; the subsystem suite registers under `GameFeaturePlugin.Subsystem.`, the device-profile end-to-end test under `System.Engine.DeviceProfiles.`.

## Dependencies

- The public dependency set is minimal by policy; new dependencies default to PrivateDependencyModuleNames, and promoting one is an API decision.
- The delivery/streaming stack (install bundles, pak mounting, asset registry appends) is a private dependency; consumers should not inherit the download/mount stack. `GameFeatureOptionalContentInstaller.h` is the carve-out: it exposes install-bundle types publicly, so consumers of that header take their own InstallBundleManager dependency.
- Builds as an engine module: no game or project dependencies, ever. Justify a new non-obvious private dependency with an inline reason comment (RenderCore is the precedent).
- Editor-only dependencies stay inside `if (Target.bBuildEditor)`.

## Adding new code

- New `UGameFeatureAction` subclasses go in the plugin that owns the system they configure - the ability-system action set is the precedent.
- Adding a state? One line in `GAME_FEATURE_PLUGIN_STATE_LIST`, placed in enum order - every range and ordering query is a raw comparison, so position is meaning. Add its row to each constexpr transition table; the per-state static_asserts cover the terminal- and active-direction tables only, so verify the error and type tables by hand. Update the ASCII state chart atop `GameFeaturePluginStateMachine.h`.
- New public subsystem entry point? Ship the plural overload alongside it and a THREAD SAFETY comment.
- Overriding policy plugin filtering? Implement `IsPluginAllowed(PluginURL, OutReason)`; the single-argument form is deprecated and loses the reason string.
- New shared state on the subsystem or a policy? Use `UE::FTransactionallySafeRWLock`/`UE::FTransactionallySafeRecursiveMutex` like the existing members, not `FRWLock`/`FCriticalSection` (AutoRTFM correctness).
- New async work in a state? No `FlushAsyncLoading`; complete asynchronously, re-enter through the deferred state-machine update, and override `TryCancelState` to cancel the in-flight request - an unmount during load otherwise pins imported packages and trips the asset-leak detector.

## Deviations

- `EGameFeaturePluginState` is a namespaced unscoped enum, not a UENUM. Reason: ordering queries are raw comparisons across the internal states; the reflected, user-facing surface is `EGameFeatureTargetState`.
- Transition topology is hand-written constexpr tables plus per-state static_asserts rather than a data-driven graph. Reason: zero runtime cost, and ordering mistakes become compile errors.
- `FGameFeatureStateHandleReferenceController` is a function-local static singleton, not a subsystem. Reason: it must outlive `UGameFeaturesSubsystem` so handles destroyed late in shutdown have somewhere safe to unregister; the `IsEngineExitRequested()` guards are a consequence.
- `GameFeaturePlugin.UseNewExecutor` is `ECVF_ReadOnly | ECVF_SaveForNextBoot`. Reason: swapping scheduling implementations mid-run is unsafe.

## Performance Expectations

- Boot-sensitive: built-in plugin load times are logged against `GameFeaturePlugin.BuiltInPluginLoadTimeReportThreshold` in non-shipping builds; a single plugin taking multiple seconds at startup is anomalous. The amortized boot path's rate is milliseconds, not plugins per frame.
- The executor's realtime mode budgets between machines only; one state's `UpdateState` must stay short because overshoot inside a state is unbounded.
- Plugin unload is batched so garbage collection runs once per batch; the per-plugin GC toggles are development-only.

## See also

- `../GameFeaturesEditor` - validation rules and the plugin-creation wizard.
- `../../Templates` - the content-only and with-code plugin templates the editor wizard instantiates.
- `../../../ModularGameplay` - `UGameFrameworkComponentManager`, the receiver of the AddComponents action.
- `../../../../Experimental/AbilitySystemGameFeatureActions` - the canonical example of an action set extending this module from outside.
- `../../../../Editor/AssetReferenceRestrictions` - editor-time enforcement of the cross-plugin reference rules Game Feature Plugins rely on.
- "Game Features and Modular Gameplay" in the official Unreal Engine documentation - concept-level introduction.
