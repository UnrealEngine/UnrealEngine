---
name: TakeSequencer
purpose: 'The Sequencer UI for take tracks - track editor and section interface - and the FBX custom-property import that rebuilds a take section from exported timecode and slate attributes.'
status: production
---

## Usage Notes

- The track editor adds nothing to Sequencer's add-track menus, deliberately. A take track exists only because a recorder or an FBX import created one; there is no supported way to make an empty one by hand, and adding one is not wanted.
- The FBX importer is registered with the process-wide importer list in `MovieSceneTools`, once per open Sequencer, and an import is serviced by whichever registered instance claims the property name first. Import code must write only to the movie scene it is handed; using the track editor's own Sequencer instead would write to whichever sequence is open.

## Testing

- No in-tree tests, and the EngineTest record passes under `VirtualProduction.TakeRecorder` do not assert on take tracks.
- Curve and slate import is the branch nothing exercises: it needs an FBX carrying the take attribute names, imported onto a binding. Validating a change there is an export-then-reimport round trip, not a record pass.

## Dependencies

- Nothing depends on this module and it publishes no headers beyond its module interface, so a new dependency belongs in `PrivateDependencyModuleNames`.

## Adding new code

- Adding section UI - a context menu, key area, custom paint? It goes on the section interface here. The section class itself lives in `TakeMovieScene`, which must stay free of Sequencer, Slate and `UnrealEd`.
- Importing another attribute from FBX? Route it through the existing comparison against the names on `UMovieSceneTakeSettings`. A literal string here matches nothing a recorder wrote.
- Does it need to run in a cooked target, or be included by another module? Then it does not belong here; types serialized into a recorded sequence and the accessors that read them back go in `TakeMovieScene`.
- There is no `Internal/`, and `Public/` holds the module interface alone. The track editor and section interface are `Private/` because Sequencer and `MovieSceneTools` reach them through registration rather than through headers; a new `Public/` header is a sign the code belongs in `TakeMovieScene`.

## Deviations

- Module `Type` is `Editor` in `Takes.uplugin`, where the plugin's other editor-side modules are `UncookedOnly`. Reason: Sequencer is editor-only, and this must not load into `-game` runs.

## See also

- `../TakeMovieScene` - owns the track, section and settings names this module gives a UI to.
- `Engine/Source/Editor/MovieSceneTools` - owns the track-importer interface and the FBX property import that calls into it.
- `../TakeRecorderEditor` - the plugin's other editor module extending Sequencer, for the recorder UI and hitch visualization rather than track editing.
