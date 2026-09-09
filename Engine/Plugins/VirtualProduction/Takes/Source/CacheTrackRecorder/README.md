---
name: CacheTrackRecorder
purpose: 'Regenerates the data behind Sequencer cache tracks in place, by driving playback of the sequence open in Sequencer and feeding each frame to a track recorder.'
status: production
---

## Usage Notes

- This is not the Take Recorder. `UTakeRecorder` records sources into a new take asset; this re-records selected cache tracks back into the sequence a user already has open, leaving bindings and every other track alone.
- The active recorder is process-wide. Starting a second recording while one is live fails and reports the error back to the caller.
- A recording takes over global editor and engine state for its duration: fixed-timestep tick, cinematic time dilation, editor CPU and Slate throttling, scalability quality, and the sequence's own playback range and Sequencer loop mode.
- Starting or ending PIE during a recording stops it and closes every open asset editor for the recorded sequence.

## Testing

- No automated coverage. Validating a change means a real record pass in Sequencer against a track implementing `IMovieSceneCachedTrack`.

## Dependencies

- Module type is `UncookedOnly`: it loads in the editor and uncooked `-game` runs, never in a cooked build, so editor dependencies need no `Target.bBuildEditor` guard.
- Consumers are the editor modules that own cache track types, all of which live outside the Takes plugin. No module in the plugin depends on this one.

## Adding new code

- Adding a recordable track type? It goes in the module owning that track, as an `IMovieSceneTrackRecorderFactory` registered under the `MovieSceneTrackRecorderFactory` modular feature. This module must stay independent of concrete track types.
- Changing editor, engine or sequence state as part of a recording? Register the matching restore on `OnStopCleanup` at the site that makes the change, so a cancelled recording undoes it too.
- Adding UI? The only widget here is the recording notification. Menu entries, buttons and details customizations belong with the track editor that offers them.
- There is no `Internal/`. `Public/` carries what a track editor needs to start a recording and observe its state; everything else goes in `Private/`.

## See also

- `../TakeRecorder` - the plugin's other recorder, which records new takes rather than re-recording tracks in an open sequence.
- `../TakeTrackRecorders` - owns the factory modular feature and the `UMovieSceneTrackRecorder` base this module drives.
- `../../../../FX/NiagaraSimCaching/Source/NiagaraSimCachingEditor` - the only in-tree consumer, and the reference for wiring a new cache track type to this module.
</content>
