---
name: TakeMovieScene
purpose: 'The Movie Scene data a take recording leaves behind in a Level Sequence: the take track carrying per-frame timecode and slate, and the movie-scene decoration carrying frame-hitch data.'
status: production
---

## Purpose

Two unrelated public surfaces:

- `UMovieSceneTakeTrack` / `UMovieSceneTakeSection` - written during a recording by `TakesCore`, and read back by anything that needs the timecode and slate a recorded frame carried.
- `UFrameHitchSceneDecoration` - target-versus-actual timecode per recorded frame. Written and read only by `TakeRecorderEditor`.

## Usage Notes

- Sequencer playback does not evaluate these types. The take track and section carry no evaluation template and no entity provider, so a consumer that wants the timecode at a time calls `Evaluate` itself.
- Where the take track lives depends on who recorded it, and can be either added one per binding or one at the movie scene root. Code reading take timecode back has to look in both places.
- The seven names on `UMovieSceneTakeSettings` are lookup keys, not display text. Recorders name anim-sequence attributes with them and curve import routes by string-comparing them, so renaming one orphans the curves in already-exported data.
- Those names come from the `EditorSettings` ini, which is editor-only and lives in a per-machine, project-agnostic location. A cooked target never loads it, so runtime recording always uses the constructor defaults whatever an artist configured.

## Testing

- No existing automated coverage.
- The recorded data is validated by eye, through the Sequencer viewport overlay and the hitch visualization in `TakeRecorderEditor`. A change to the channel layout or to either `Evaluate` needs a real record pass to confirm.

## Dependencies

- This module loads at `Default`; the plugin's recording modules load at `PostDefault`. A new dependency has to be loadable at `Default`, which rules out every other Takes module (`TakeSequencer` is editor-only and already depends on this one); a need in that direction belongs in the consuming module instead.

## Adding new code

- Adding a channel to the take section? It needs a matching name property on `UMovieSceneTakeSettings`, and every site that routes curves by string-comparing those names has to learn about it.
- Does it need Sequencer, Slate or `UnrealEd`? It does not belong here. Track editing and section painting live in `TakeSequencer`; recording UI and hitch analysis live in `TakeRecorderEditor`.
- Is only the module that records it going to use it? Put it in that module. Everything added here is loaded by every target that loads the plugin.
- There is no `Internal/`. `Public/` is for types serialized into a recorded `ULevelSequence` and the accessors that read them back; anything else goes in `Private/` or in a consuming module.

## Deviations

- `UFrameHitchSceneDecoration` and its channels live in this Runtime module although the only writer and the only reader are both in `TakeRecorderEditor`. Reason: the decoration is serialized into the recorded movie scene, so the class must resolve when that asset is loaded in a non-editor target.

## See also

- `../TakesCore` - writes the take section from a recording's sampled times, and owns the timecode extraction those writes go through.
- `../TakeSequencer` - the track editor, section painter and curve import that give these types a Sequencer UI.
- `../TakeRecorderEditor` - sole producer and consumer of the frame-hitch decoration.
