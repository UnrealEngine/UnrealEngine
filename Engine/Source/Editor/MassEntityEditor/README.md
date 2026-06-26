---
name: MassEntityEditor
purpose: 'Editor-process Mass runtime (a UEngineSubsystem that ticks a standalone FMassEntityManager outside any UWorld), the MassEntity message-log page, and RewindDebugger per-entity tracks.'
status: production
---

## Purpose

Three largely independent editor-only surfaces share the module:

- `UMassEntityEditorSubsystem` - a `UEngineSubsystem` that owns and ticks a full Mass simulation (`FMassEntityManager` + `FMassProcessingPhaseManager`) for the editor *process itself*, not for any loaded `UWorld`.
- The `MassEntity` message-log page (`UE::Mass::Editor::MessageLogPageName`) and `FMassEditorNotification`, the sanctioned way for editor-side Mass code to surface diagnostics.
- RewindDebugger integration (`Private/Trace/`) adding per-entity lifecycle tracks built from Mass trace data.

## Usage Notes

- The subsystem runs Mass for the editor application, distinct from any PIE/editor world. It configures `FMassProcessingPhaseManager` with `EProcessorExecutionFlags::Editor` explicitly because there is no owning `UWorld` to infer context from; ticking is driven by an `FTickableEditorObject`, not world tick. Reach it via `UMassEntityEditorSubsystem::Get()`.
- `RegisterDynamicProcessor`/`UnregisterDynamicProcessor` assert if called mid-tick (`IsProcessing`); register outside the tick.
- The message-log page, the `MassEntityDebugger` load, and the per-world page reset are gated on `WITH_UNREAL_DEVELOPER_TOOLS`. Code relying on the `MassEntity` log page must tolerate its absence in non-developer-tools editor builds; route notifications through `FMassEditorNotification` rather than registering a private page.
- The RewindDebugger track classes live entirely under `Private/Trace/` and are registered as the `IRewindDebuggerTrackCreator` modular feature; they read `IMassTraceProvider` data and are inert unless Mass tracing was recorded. They are not an extension surface.

## Testing

No in-tree automation tests. The editor-tick simulation path and RewindDebugger tracks are validated interactively; changes to phase-tick plumbing or the trace event cache should be exercised in an editor session, including a world-cleanup (map change) to hit the page/cache reset paths.

## Dependencies

- `[SupportedTargetTypes(Editor, Program)]` in `.Build.cs`; this is editor-only and must not be referenced by runtime/game modules. `MassEntity` is the only Mass module in `PublicDependencyModuleNames`; keep editor-only and debug-only modules private.
- `MessageLog` (private) and `MassEntityDebugger` (`DynamicallyLoadedModuleNames`) are pulled in only under `Target.bBuildDeveloperTools`, with call sites guarded by `WITH_UNREAL_DEVELOPER_TOOLS`. New developer-only integration must follow the same gating so non-developer editor builds still link.

## Adding new code

- Is it Mass simulation state the editor process needs outside any world? It belongs on `UMassEntityEditorSubsystem`; do not spin up a second tickable phase manager. Per-world editor Mass state follows the normal world-subsystem path in the gameplay modules instead.
- Does it visualize Mass trace data in RewindDebugger? Add it under `Private/Trace/` through the existing track creator; it needs no public header.
- Does it depend on developer-tools-only systems (message log, debugger)? Gate the dependency on `Target.bBuildDeveloperTools` and the code on `WITH_UNREAL_DEVELOPER_TOOLS`.
- Public vs private: the public surface is `UMassEntityEditorSubsystem` plus `FMassEditorNotification`/`MessageLogPageName`; the Trace tracks, the message-log internals, and the editor style stay in `Private/`. There is no `Internal/` tier. Pure Mass runtime logic with no editor dependency belongs in `MassEntity`/`MassCore`, not here.

## See also

- `Engine/Source/Runtime/MassEntity` - the runtime module whose `FMassEntityManager`/`FMassProcessingPhaseManager` this module instantiates for the editor process.
- `Engine/Source/Editor/MassEntityDebugger` - developer-tools module dynamically loaded at startup; the Mass debugger UI this module's tracks complement.
