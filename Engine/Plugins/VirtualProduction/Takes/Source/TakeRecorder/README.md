---
name: TakeRecorder
purpose: 'Drives a take recording into a Level Sequence and hosts the extension points other modules register into'
status: production
---

## Purpose

Four public surfaces with different audiences:

- `UTakeRecorder` and `UTakeRecorderSubsystem` - start, stop and observe a recording from C++ or Blueprint. Most callers want the subsystem.
- `ITakeRecorderModule` - registration surface for other modules contributing to the recorder: sources menu entries, toolbar and record-button widgets, project settings objects, and record-time error checks.
- `ITakeRecorderDropHandler` - modular feature for adding drag/drop support to the sources panel.
- `ITakeRecorderTabContent` and `UTakeRecorderPanel` - the panel's abstract interface and its scripting object. The implementing widget is in `TakeRecorderEditor`.

## Usage Notes

- The same public recording API compiles and runs in a non-editor target but persists far less. Without the editor there is no `UTakeMetaData` on the sequence, so the recorder works against a transient instance and slate, take number, timecode in/out, level origin and shot metadata never reach the recorded asset. Auto-lock, Sequencer-driven save (and its thumbnail) and asset-registry cleanup on cancel are editor-only for the same reason. A non-editor recording produces tracks only, with no take metadata.
- A recording is bound to one world. Starting PIE stops a recording made in the editor world and ending PIE stops a recording made inside it. The active recorder is process-wide, so two worlds can never record concurrently.
- `UTakeRecorderSources` is keyed off the sequence by `ITakeRecorderSourcesManager`, not owned by the recorder, and is looked up again on each tick. Re-query the manager instead of caching the pointer across a sequence change.
- A consumer that expects its config on disk while a recording is running will not find it there, because the recorder suppresses config file I/O until it stops.
- Recording notifications are compiled out of non-editor targets, where the recorder logs instead, and are suppressed in editor targets for any unattended or headless run.
- The countdown overlay is loaded by path from this plugin's own `/Takes/UMG/` content. A target that strips the plugin content records with no overlay and no error.

## Testing

- No in-tree tests. Record passes live in `EngineTest/Source/EngineTestEditor/TakeRecorder/` as CQTest classes under `VirtualProduction.TakeRecorder`, and drive `UTakeRecorderSubsystem::StartRecording` end to end.
- Those tests compile only under `WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS`, so the non-editor record path is exercised by nothing. A change to it must be validated in a cooked or `-game` run; passing tests and interactive editor use both prove only the editor branch.

## Dependencies

- `TakeRecorderNamingTokens` is an include-path dependency only. It depends publicly on this module, so promoting it to a hard dependency creates a circular dependency. A new cross-module need in that direction goes through `ITakeRecorderModule` instead.
- Editor modules are reachable only inside `Target.bBuildEditor` and `WITH_EDITOR`. This module must keep building and recording in a cooked, non-editor target: runtime plugins outside this one take a dependency on it.

## Adding new code

- Slate widget, details customization, asset definition or toolkit? It belongs in `TakeRecorderEditor`. Only an abstract interface for a panel or tab earns a place in this module.
- Adding a subsystem function? It goes on `ITakeRecorderSubsystemInterface` and the private implementation. `UTakeRecorderSubsystem` forwards and holds no logic.
- Does it need the editor - `UnrealEd`, Sequencer, transactions, notifications? Guard it with `WITH_EDITOR` and make the other branch a working recording path rather than a stub. Never take the dependency unconditionally. Where possible, put editor code in `TakeRecorderEditor`.
- Scoping a console variable? `UE::TakeRecorder::FScopedCVars` for the duration of a recording, `TGuardCVar` for a single call site.
- There is no `Internal/`. `Public/` is for what a consumer outside the module calls: the recorder, the subsystem, the extension interfaces, and the parameter and settings types. Everything else goes in `Private/`.

## Deviations

- `ITakeRecorderTabContent`, an `SCompoundWidget` subclass, is declared in `Public/` of a Runtime module. Reason: Slate is a runtime-supported dependency, so a widget interface is legitimate here, and exposing only the interface keeps the implementing widget private.
- `Sequencer` and `EditorSubsystem` are public dependencies declared inside the `Target.bBuildEditor` block. Reason: editor code remains in this module rather than moving out with the UI, and it is guarded by `WITH_EDITOR`.
- `Private/Misc/GuardCVar.h` re-implements the engine's `FScopedCVar` as `TGuardCVar`, and the module uses both. Reason: `TGuardCVar` restores only the value for a single call site; `FScopedCVars` also restores the priority a record-scoped variable was set at.

## Performance Expectations

- The recorder ticks every frame with `ETickableTickType::Always` and the subsystem implementation re-caches take metadata on each tick. Nothing heavy belongs on either.

## See also

- `../TakesCore` - owns the sources, presets and take metadata this module records into and looks up by sequence.
- `../TakeRecorderEditor` - the Take Recorder UI: panel, cockpit, sources widgets, details customizations and hitch visualization.
- `../TakeRecorderSources` - the stock source implementations, registered through this module's extension points.
