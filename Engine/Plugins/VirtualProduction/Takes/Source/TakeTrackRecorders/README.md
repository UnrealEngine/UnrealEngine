---
name: TakeTrackRecorders
purpose: 'The track recorder layer of Take Recorder: the factory extension point a recording source discovers recorders through, and the recorders that write MovieScene tracks and sections for a recorded object.'
status: production
---

## Purpose

Three public surfaces with different audiences:

- `IMovieSceneTrackRecorderFactory` - the extension point a module outside this plugin implements to get its own data into a take. Most consumers need only this.
- `UMovieSceneTrackRecorder` - the recording lifecycle a source drives, and the base class every recorder derives from. The stock recorders shipped with Take Recorder are implementations of it.
- `IMovieSceneTrackRecorderHost` - what a recorder may ask of the source driving it, and the only part of this module `TakesCore` sees.

## Usage Notes

- Factories are discovered under the `MovieSceneTrackRecorderFactory` modular feature. This module does not export that name; each consumer writes the string literal itself, and a mismatch is silent - registration succeeds and the factory is never asked to record anything.
- Recording skeletal animation outside the editor needs a `UE::RecordFeatures::IRecorderFeature` registered before the take starts. Without one, the track, section and `UAnimSequence` asset are still created during pre-record, so the result is a take that looks recorded and holds no animation.
- Root motion stripped from the recorded `UAnimSequence` is transferred onto the transform track in editor builds only. A cooked host gets neither, and the recorded actor stays where it started; transferring that motion is the runtime recording host's job.

## Testing

- No in-tree tests. The nearest coverage is the CQTest record passes under `VirtualProduction.TakeRecorder` in `EngineTest/Source/EngineTestEditor/TakeRecorder/`, which assert on recorded actor reference tracks and drive the other stock recorders only as a side effect.
- That coverage is editor-only. The non-editor animation path and the serialized-manifest load path have no coverage at all; changes to either need a cooked or `-game` record pass, and the manifest path additionally needs the recording replayed back from disk.

## Dependencies

- `TakesCore` reaches this module through `PublicIncludePathModuleNames` rather than a dependency list, because this module depends on `TakesCore`. `IMovieSceneTrackRecorderHost.h` is the header it includes and must stay header-only: an exported symbol added there fails to link in `TakesCore`, and the fix is a virtual hook on the interface, not promoting the include-path entry to a dependency.
- Editor modules are reachable only inside `Target.bBuildEditor` and `WITH_EDITOR`. This is a `Runtime` module with live cooked consumers, so a new unconditional dependency has to exist in a cooked build, and a new editor-only path needs a working non-editor branch rather than a stub.

## Adding new code

- Recording a new kind of data? If it belongs to a system outside this plugin, the recorder belongs in that system's module as a factory registered under the modular feature, and nothing is added here. Only recorders for types the engine ships broadly belong in this module.
- Does a recorder need something about the recording it cannot see from the object it was given? Add a virtual with a default implementation to `IMovieSceneTrackRecorderHost`. It is the only channel between a recorder and its source, and every source, in this plugin and outside it, implements it.
- Adding a property type to the generic property recorder? It has to be accepted by the factory's property check, added to both construction paths, and given a full set of template specializations in `MovieSceneTrackPropertyRecorder.cpp`; a serialized type also needs an `ESerializedPropertyType` entry in `SerializedRecorderInterface`. Missing one of these compiles and fails at link.
- Adding settings a user will set per recorder? They go on a `UMovieSceneTrackRecorderSettings` subclass named by the factory. Settings describing the recording as a whole belong on `TakeRecorder`'s parameters instead.
- There is no `Internal/`. `Public/TrackRecorders/` carries what a source or an external factory needs: the two interfaces, the recorder and settings base classes, and the stock recorders a source constructs directly. Helpers used only by the recorders here stay in `Private/`.

## Deviations

- `UMovieSceneCVarTrackRecorder` has no factory, and `FMovieScenePropertyTrackRecorderFactory` is never registered under the modular feature; both are constructed explicitly by the source that wants them. Reason: neither should be reached by the automatic discovery a source runs over an object, so they are kept off it deliberately.
- `FMovieSceneTrackPropertyRecorder` is a public class template whose helpers are specialized only in `Private/`, closing the set of recordable property types to consumers. Reason: it is not currently intended as an extension point.
- Reflected settings types that `TakeRecorder` and `TakeRecorderSources` own are declared in `IMovieSceneTrackRecorderHost.h`. Reason: avoids a circular dependency; `TakesCore` reads recorder settings but can only see this module through an include path, so the declarations sit on the one header it can already reach.

## See also

- `../TakeRecorderSources` - the actor source that discovers factories and drives these recorders; the reference implementation of the host interface.
- `../TakesCore` - owns the source model these recorders record for, and the module coupled to this one as described in `## Dependencies`.
- `../CacheTrackRecorder` - the plugin's other driver of `UMovieSceneTrackRecorder`, re-recording cache tracks into an open sequence.
- `../../../../FX/NiagaraSimCaching/Source/NiagaraSimCachingEditor` - a factory implemented outside this plugin, and the reference for adding one.
