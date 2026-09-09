---
name: TakeRecorderEditor
purpose: 'Implements the Take Recorder UI - the panel and its tab, the Take Preset asset editor, source and settings details customizations - and the timecode hitch protection and visualization systems'
status: production
---

## Purpose

Two unrelated concerns share this module: the Take Recorder UI, and hitch protection and hitch visualization under `Private/Timecode/`. The latter are driven by `UTakeRecorderSubsystem` delegates and Sequencer creation hooks rather than by the UI, and are the part of this module reaching a user who never opens the Take Recorder panel.

## Usage Notes

- One Take Recorder panel exists process-wide: the tab is a nomad tab, and the panel installs itself as the global `UTakeRecorderPanel` that scripting talks to. Opening a Take Preset asset takes that tab over instead of opening an editor window of its own, so editing a preset replaces whatever the tab was showing.
- Sequencer extension from this module is editor-wide. View options and a time-slider context menu entry are added to every `ISequencer` created, not only to sequences Take Recorder produced; the hitch command binding is added only to sequencers whose sequence carries hitch data.
- The hitch visualization panel is added to a Sequencer when that Sequencer is created, and only if the sequence already carries hitch data. A sequence open while it gains that data shows no hitch overlay until it is closed and reopened.

## Testing

- No in-tree tests. The EngineTest record passes under `VirtualProduction.TakeRecorder` run in the editor and so exercise hitch protection incidentally; no test targets a widget, a customization, the preset asset editor or hitch visualization, which are covered by interactive use alone.
- Hitch protection and its visualization are the branch that automation cannot reach at all: exercising them needs a real timecode provider plus an induced engine hitch, so a change there must be validated by recording against genlocked timecode and forcing a stall.

## Dependencies

- Nothing depends on this module and it publishes no headers. Code another module needs does not belong here - extension interfaces go in `TakeRecorder`, data types in `TakesCore`, both of which this module consumes.
- Module type is `UncookedOnly`, so it also loads in uncooked `-game` runs and never in a cooked build.
- `TakeRecorderSources` is deliberately not a dependency. This module knows no concrete source type; sources arrive as `UTakeRecorderSource` through `ITakeRecorderModule`, and their recorded-property types come from `TakesCore`.

## Adding new code

- Adding a details customization? Editor-wide ones - project and user settings, struct types usable outside the panel - register in the module's customization registration and must unregister in its counterpart. Anything meant only for the Take Recorder panel registers instanced on the details view in `SLevelSequenceTakeEditor`, so it cannot leak into unrelated property grids.
- Adding UI for a recorder source? A source-level `IDetailCustomization` will not work - the panel already registers one against `UTakeRecorderSource` for every source in order to rewrite category names. Customize the source's own property types instead.
- Registering a tab, menu or command? It has to work whether it runs during module startup or at post-engine-init, because `UToolMenus` may not exist yet at startup and the module re-runs menu registration later when it did not.
- Changing engine state for the duration of a recording? It goes through an RAII guard owned by the timecode record-setup object, not a `GEngine` setter at the call site, so a cancelled recording restores it too.
- There is no `Public/` or `Internal/`. Everything lives in `Private/`; an interface a consumer outside the module needs belongs in `TakeRecorder`, not in a new `Public/` folder here.

## Deviations

- The `Construct` of the three main panel widgets is wrapped in `UE_DISABLE_OPTIMIZATION_SHIP`, which disables optimization in every configuration, Shipping included. Reason: the deeply nested Slate declarative syntax in these bodies is prohibitively slow to compile optimized.

## Performance Expectations

- `STakeRecorderCockpit` ticks every frame the panel is open and refreshes record and take error state unconditionally from there; naming token refresh is already deferred behind a dirty flag. New per-frame work belongs behind that flag, not on the tick.

## See also

- `../TakeRecorder` - declares the panel and tab interfaces this module implements and owns the extension points it broadcasts; a module wanting to affect the Take Recorder UI should depend on that instead of this one.
- `../TakeMovieScene` - owns the hitch decoration and timecode channel types the timecode subtree writes during a recording and reads back for visualization.
- `../TakeSequencer` - the plugin's other Sequencer-side editor module, for take track and section editors rather than the recorder UI.
