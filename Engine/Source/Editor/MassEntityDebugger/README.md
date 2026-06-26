---
name: MassEntityDebugger
purpose: 'Editor Slate tool (the "Mass Debugger" tab) for inspecting a live FMassEntityManager: archetypes, processors, processing graphs, queries, fragments/tags, entities, and breakpoints.'
status: production
---

## Usage Notes

- Open via the `mass.debug` console command or Window -> Developer Tools -> Debug -> Mass Debugger; it registers a nomad tab and an `IModularFeature` named `MassDebugger` so other tooling can discover the running instance. It attaches to a live `FMassEntityManager`; with no running Mass world there is nothing to inspect.
- When `WITH_MASSENTITY_DEBUG` is unset the module's startup collapses to an empty `IModuleInterface` so the tab never spawns and the tool is inert (it is off in shipping/test). The macro also gates the runtime `FMassDebugger` API the views call, so any code that accesses debug data must be guarded by it even though many widget translation units compile unconditionally.
- This is a view layer: all inspection data is read through the `FMassDebugger` static API in the `MassEntity` runtime module. It holds no privileged access of its own; state not exposed by `FMassDebugger` cannot be shown here, so new inspection capability starts by adding a `FMassDebugger` accessor in `MassEntity`.
- User-authored queries and breakpoints persist as JSON under `<ProjectSaved>/MassDebugger/` (`Queries.json`, `Breakpoints.json`), not in `.ini`; the same JSON is the copy/paste clipboard format, so the disk and clipboard serialize/deserialize paths must stay in sync. The only `.ini`-backed setting is `UMassDebuggerSettings` (`config = EditorPerProjectUserSettings`); read it via `GetDefault<UMassDebuggerSettings>()` (the `GET_MASSDEBUGGER_CONFIG_VALUE` macro is deprecated as of 5.8).

## Testing

No automation tests. The tool is validated interactively against a running Mass world; its correctness is bounded by the `FMassDebugger` API it consumes, which is exercised by `MassEntity`'s own tests.

## Dependencies

- Editor/Program only (`[SupportedTargetTypes(Editor, Program)]`); it must not be a dependency of any runtime/gameplay module. Consumers reach Mass introspection through `FMassDebugger` in `MassEntity`, never through this module.
- `UnrealEd` is depended on only under `Target.bBuildEditor`; keep editor-only references behind that path.

## Adding new code

- Adding a new inspector pane? It is a private `SMass*View` deriving from `SMassDebuggerViewBase`, registered as a tab in `SMassDebugger` and fed from `FMassDebuggerModel`; views observe the model's change delegates rather than polling the entity manager. Nothing about a new view belongs in `Public/`.
- Need a new piece of runtime data (a fragment stat, a processor property, a graph edge)? Add the accessor to `FMassDebugger` in `MassEntity` first, then cache it into the matching `FMassDebugger*Data` struct in `MassDebuggerModel.h`. Do not reach into Mass internals from a widget.
- Adding a user-facing setting? Put it on `UMassDebuggerSettings`. Adding persisted/clipboard-able state? Mirror both serialize and deserialize so save/load and copy/paste stay interchangeable.
- Public vs private: the only public surface is `IMassDebuggerModule` (a load/availability shim) and `UMassDebuggerSettings`. There is no `Internal/`; everything else is `Private/` UI.

## See also

- `Engine/Source/Runtime/MassEntity` - owns `FMassDebugger`, the runtime introspection API this tool is a view over.
- `Engine/Source/Runtime/Mass/MassCore` - defines the `WITH_MASSENTITY_DEBUG` macro that gates this tool.
