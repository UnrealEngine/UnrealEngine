---
name: TakeRecorderNamingTokens
purpose: 'Supplies the Take Recorder `tr` naming-token namespace: slate, take number, take name, take date and time, map, and per-evaluation actor and audio channel.'
status: production
---

## Usage Notes

- The token provider is a `Private/` class discovered from its class-default object by the naming-tokens subsystem. The module exports only the namespace string, so a consumer addresses these tokens by namespace and never links against anything here.
- `tr` is not a global namespace. An unprefixed `{slate}` resolves only when the caller adds `tr` to the namespace filter of its evaluation; `UTakeMetaData::ProcessTokens` in `TakesCore` does that, and take-related text should be evaluated through it rather than through the subsystem directly.
- The date and time tokens report the take's timestamp rather than the evaluation time whenever the resolved take meta-data carries one. `{tr.year}` and the global namespace's `{g.yyyy}` therefore disagree when text is re-evaluated against an already-recorded take.
- `{tr.actor}` and `{tr.channel}` need a `UTakeRecorderNamingTokensContext` supplied to the evaluation. Without one they evaluate to empty text and log at `Verbose`.

## Testing

- No in-tree tests, and nothing in the wider tree exercises the `tr` namespace. `VirtualProduction.NamingTokens` in `EngineTest/Source/EngineTestEditor/NamingTokens/` covers the naming-tokens framework against its own test namespace only.
- That spec is `EditorContext` only, so the editor-only branches of the `take`, `map` and `actor` tokens have no non-editor coverage; a change to one needs validating in a cooked or `-game` run.

## Dependencies

- This module depends publicly on `TakeRecorder` and `TakesCore`, and both list it in `PublicIncludePathModuleNames` rather than a dependency list. Only the header-only namespace accessor may be used from that direction; promoting it to a hard dependency creates a circular dependency.
- `UnrealEd` and `MovieSceneTools` are conditional on `Target.bBuildEditor`. This is a `Runtime` module, allow-listed for `LiveLinkHub` and loaded in cooked targets, so a new unconditional dependency has to be available there.

## Adding new code

- Adding a token? It belongs in the default-token list as a delegate that reads the per-evaluation members. The provider object is cached and reused by the subsystem, so a token that resolves its value at construction time returns a stale one on every later evaluation.
- Does the token need data only the caller has? Add a field to `UTakeRecorderNamingTokensContext` in `TakesCore` and read it from the cached context, rather than taking a new dependency here to reach the data.
- Does it need the editor? Guard it with `WITH_EDITOR` and make the other branch produce a usable name, not a stub - the existing editor-only tokens already produce empty or default text in a cooked recording.
- There is no `Internal/`, and `Public/` holds only what a consumer needs in order to address this namespace without linking. The provider class stays in `Private/`; everything reaches it through the naming-tokens subsystem.

## See also

- `../TakesCore` - owns the take meta-data these tokens read and the context object callers pass in.
- `../TakeRecorder` - the recording lifecycle that populates that meta-data.
- `Engine/Plugins/Developer/NamingTokens/Source/NamingTokens` - the framework this module plugs into: namespace discovery, evaluation and filtering.
