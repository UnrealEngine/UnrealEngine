---
name: TakeRecorderSources
purpose: 'The recording sources shipped with Take Recorder, and the actor-recording pipeline other modules subclass and drive.'
status: production
---

## Purpose

Four public surfaces with different audiences:

- The stock sources a user adds from the Take Recorder panel: actors, the world, the player, nearby spawned actors, camera cuts, level visibility, level sequence playback and microphone audio.
- `UTakeRecorderActorSource` - the actor recording pipeline, and the class other plugins subclass or spawn programmatically.
- `TakeRecorderSourceHelpers` - the supported way to add and remove actor sources on a sources list, used by this module's own menus and drag/drop as well as by other plugins.
- `ITakeRecorderSourcesModule` - lets another module veto objects and components from being recorded.

## Usage Notes

- A `DoNotRecord` tag on a component excludes it from every actor source with no code change, and for a scene component excludes its children too.
- Delegates registered through `ITakeRecorderSourcesModule` must all return true for an object to be recorded, and are re-run per object and per component as recording proceeds - not only when a source builds its property map. A delegate must be cheap, free of side effects, and must not assume it is called once per object.
- Microphone audio records nothing outside the editor: it logs a warning and returns. In an editor build launched with `-game` it also needs `UseAudioThread=false` in `DefaultEngine.ini`, or it refuses to start.
- The panel offers every non-abstract `UTakeRecorderSource` subclass it finds by reflection, so a new source needs no registration. A source that may exist only once, or only in certain contexts, must enforce that in `CanAddSource`, and a class that exists only to carry config defaults must be `Abstract` or it shows up in the Add Source menu.

## Testing

- No in-tree tests. Record-pass coverage is CQTest classes under `VirtualProduction.TakeRecorder` in `EngineTest/Source/EngineTestEditor/TakeRecorder/`, covering actor references, binding resolution and Sequencer-spawnable targets.
- Those tests compile only under `WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS`, and only the actor source is covered. The other stock sources and the non-editor record path have no automated coverage; changes there need a manual record pass, and a cooked or `-game` run for the non-editor branches.

## Dependencies

- This module depends on `TakeRecorder`, never the reverse. Anything the recorder needs from a source goes through `ITakeRecorderModule`'s extension points or a virtual on `UTakeRecorderSource`; a dependency in the other direction is circular.
- Editor modules are reachable only inside `Target.bBuildEditor` and `WITH_EDITOR`. This is a `Runtime` module and runtime plugins outside this one subclass `UTakeRecorderActorSource`, so a new unconditional dependency must exist in a cooked build, and a new editor-only path needs a working non-editor branch rather than a stub.

## Adding new code

- Adding a new kind of source? Only if it is generic enough to ship with the plugin. A source tied to one system belongs in that system's module, which can subclass `UTakeRecorderActorSource` or derive from `UTakeRecorderSource` directly; neither needs registering here.
- Recording a new kind of data off an actor or component? That is a track recorder in `TakeTrackRecorders`. The actor source finds recorder factories by reflection and drives them, so a source should not create tracks itself.
- Adding a widget, details customization or menu? It belongs in `TakeRecorderEditor`. The editor code here exists only to register into the extension points `TakeRecorder` exposes, and is `WITH_EDITOR`-guarded for that reason.
- Adding settings that should appear in Project Settings? Put them on an `Abstract` settings base class that the source derives from, and register its CDO in `StartupModule`. The abstract base is what keeps it out of the Add Source menu.
- There is no `Internal/`. `Public/` is for what a consumer outside the module calls: sources they add or subclass, the helpers for building actor sources, and the extension interfaces. A source reachable only through a function library stays in `Private/`.

## Deviations

- `UTakeRecorderCVarsSource` is the only stock source kept in `Private/`. Reason: `UTakeRecorderCVarRecordingFunctionLibrary` is the only supported API for CVar recording, so callers cannot reach the recorded CVar set or its track recorders directly.

## See also

- `../TakesCore` - owns `UTakeRecorderSource` and the sources list these implementations plug into.
- `../TakeRecorder` - drives the recording and owns the extension points this module registers into; most consumers should depend on it instead.
- `../TakeTrackRecorders` - the track recorder layer the actor source instantiates and drives.
