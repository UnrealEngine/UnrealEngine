---
name: TakesCore
purpose: 'Shared vocabulary for the Take Recorder plugin: the recordable-source model, take meta-data and preset assets, and the level-sequence and asset helpers built on them.'
status: production
status_remark: 'the UE::RecordFeatures modular-feature surface is experimental'
---

## Purpose

Four public surfaces, consumed by different callers:

- `UTakeRecorderSource` - the base class anyone implementing a new recordable source derives from.
- `UTakeMetaData` / `UTakePreset` - take identity (slate, take number, timecode, origin) persisted on recorded `ULevelSequence` assets, and the preset assets those recordings are seeded from.
- `ITakeRecorderSourcesManager` / `UTakeRecorderSources` - association and recording lifecycle of a sequence's source list.
- `TakesUtils` / `UE::TakesCore` - asset creation and saving, actor binding resolution, and timecode extraction shared across the plugin.

## Status

`UE::RecordFeatures::IRecorderFeature` and `FRecordingFeatures` are `UE_EXPERIMENTAL(5.8)` and internal-only. They exist so a non-editor host can supply animation recording and asset saving that would otherwise require `UnrealEd`. Expect that interface to change or move; do not build licensee-facing behaviour on it.

## Usage Notes

- Code that *drives* a recording should depend on `TakeRecorder` (`UTakeRecorderSubsystem`, `UTakeRecorder`) rather than driving `UTakeRecorderSources` directly. This module is for implementing a source, and for reading take meta-data back off a sequence.
- Reach a sequence's sources through `ITakeRecorderSourcesManager`, never `ULevelSequence::FindMetaData<UTakeRecorderSources>()`. Sequence meta-data exists only in editor builds; at runtime the manager keeps sources in a transient engine-subsystem map keyed by sequence. The direct `FindMetaData` call compiles everywhere and silently returns null in a cooked build.
- `UTakeRecorderSources::RecordedTimes` is process-wide static state, emptied in `PreRecording` and appended once per `TickRecording`. It admits only one recording at a time, and consumers must read it before the next `PreRecording` clears it.
- `TakesUtils::SaveAsset` writes through `UPackage::SavePackage` in editor builds. In non-editor builds it delegates to the registered `IRecorderFeature` and does nothing at all if none is registered, so runtime callers must not assume the asset reached disk.

## Testing

- Currently no in-tree tests.
- Coverage lives in `EngineTest/Source/EngineTestEditor/TakeRecorder/`, as CQTest `TEST_CLASS`es under `VirtualProduction.TakeRecorder` that drive real record passes.
- That coverage compiles only under `WITH_EDITOR`. The non-editor branches of `UTakeRecorderSourcesManagerImpl` and `TakesUtils::SaveAsset` are separate code paths and are not covered; changes there need validating in a cooked runtime.

## Dependencies

- `TakeTrackRecorders` and `TakeRecorderNamingTokens` are listed in `PublicIncludePathModuleNames` rather than a dependency list, and must never be promoted to one: both depend on `TakesCore`, so a hard dependency in this direction creates a circular dependency. Only their header-only surfaces may be used (`IMovieSceneTrackRecorderHost`, `ITakeRecorderNamingTokensModule::GetTakeRecorderNamespace`); anything requiring linkage must be inverted into a virtual hook on `UTakeRecorderSource` instead, as `AsTrackRecorderHost()` does.
- `UnrealEd`, `EditorFramework`, `MovieSceneTools` and `LevelSequenceEditor` are conditional on `Target.bBuildEditor`. This is a `Runtime` module with live non-editor consumers, so new unconditional dependencies must be available in a cooked build.

## Adding new code

- Used by only one other Takes module? Put it directly in that module. Everything added here is loaded by every consumer of the plugin.
- Editor code? Guard it with `WITH_EDITOR` only when it cannot live in an editor module; prefer `TakeRecorderEditor`.
- Adding a new virtual function to `UTakeRecorderSource`? Multiple downstream modules and `UTakeRecorderSource` types are affected. Where possible add a sensible default implementation.
- Adding or exposing new functionality to Blueprints or Python? Static helpers belong on `UTakesCoreBlueprintLibrary`; per-take state belongs on `UTakeMetaData`, which is already `BlueprintType` and so reachable from Python.
- Exposing publicly? There is no `Internal/`, only `Public/`, which is for widely reused types and core functionality. A type needed by exactly one downstream module and not intended as an extension point belongs in that module instead.

## Deviations

- `UTakeRecorderSources::RecordedTimes` is a static array shared by every instance rather than per-recording state. Reason: readers compare recorded time against app frame time after the recording without holding the `UTakeRecorderSources` that produced them.

## Performance Expectations

- The per-frame recording tick runs every frame for the whole take, once per enabled source: no allocations, no heavy logic, and hoist whatever can be hoisted into the pre- and post-recording phases.

## See also

- `../TakeRecorder` - owns the recording lifecycle and the panel/subsystem entry points; most consumers should depend on it rather than on this module.
- `../TakeRecorderSources` - the concrete `UTakeRecorderSource` subclasses shipped with the plugin, and the reference for writing a new one.
- `../TakeTrackRecorders` - the track-recorder layer a source drives, coupled to this module as described in `## Dependencies`.
