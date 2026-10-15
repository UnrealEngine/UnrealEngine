---
name: EntityEditor
purpose: 'Editor integration for the Verse Scene Graph: the TEDS-backed outliner and details customizations, the prefab editor mode, placement and drag-drop operations, component visualizers, and the AI-callable USceneGraphEditorSubsystem that edits and inspects entities and prefabs.'
status: experimental
status_remark: 'Editor-only. This README documents only the USceneGraphEditorSubsystem tool surface.'
---

## Scope

This file covers `USceneGraphEditorSubsystem` (`Public/SceneGraph/`). The rest of the module (outliner, details, prefab editor mode, placement, visualizers) is not documented here; its absence below means undocumented, not nonexistent.

## Usage Notes

- The subsystem is one toolset for the AI toolset registry and one Python API. Every tool is a `UFUNCTION` with `meta = (AICallable, PythonCallable, AIAccessMode = "Read"|"Write")`. Registration goes through `UE::Toolset::FToolsetRegistration` in `EntityEditorModule.cpp` and is gated by the CVar `SceneGraphEditorSubsystem.EnableToolset`; when it is off, Python can still call the functions.
- Tools are reached by instance dispatch (`UsesInstanceDispatch` is true, `ResolveToolDispatchTarget` returns the live editor subsystem). Every tool is an instance method, `const` when it only reads.
- Entity and prefab arguments are typed handles, `UBaseEntity*` and `UEntityPrefab*`, because `verse::entity` is not yet usable in reflection. Over the toolset registry a handle may also be given as the object's path, which the registry loads on the way in; Python callers load the object themselves. Given entities from a prefab asset's contents, the edit tools edit the prefab rather than a placed hierarchy; those edits reach placed instances only once `ApplyPrefabEdits` recompiles the prefab.
- Failures raise through `UKismetSystemLibrary::RaiseScriptError` and return an empty result. The registry surfaces the raise as a tool exception. `RaiseScriptError` is silent without a script frame, so direct C++ and test callers see nothing unless they open one; the inspection helpers' `RaiseError` also logs for that reason.
- Writes transact so they participate in undo. Prefab creation and `ApplyPrefabEdits` compile a Blueprint and are deliberately not transacted: an undone compile leaves the class invalid.
- A result carries an `FSceneGraphCoverage` (`Public/SceneGraph/SceneGraphEditorTypes.h`) only when it can be partial: a row or depth cap, a traversal that can stop early, or a dependency on the asset registry still scanning. A result without one is complete whenever the call did not raise, so an empty collection there does mean none. With one, `Status=Complete` means the inspection covered its `Scope` and the categories in `IncludedData`; `Partial` means useful data with `Reasons` naming what was omitted; `Unavailable` means the source could not be inspected, so an empty collection is not evidence of absence. Treat an unfamiliar reason code as incomplete coverage.

## Tools

Every entity or prefab argument is a handle; `FindEntities`, `ListWorldRoots`, `ListPrefabs` and the prefab getters are how a caller obtains one.

### Read

| Tool | Result and scope |
| --- | --- |
| `ListWorldRoots` | `Coverage`, `Levels`: loaded editor level roots and expanded entity/component/placement counts. Each level's `Root` is an `FSceneGraphEntityInfo` to hand to `FindEntities`. |
| `FindEntities` | `FSceneGraphEntityInfo` per entity under a root entity, or under every loaded level root when none is given, whole subtree or direct children, filtered by a case-insensitive substring of the friendly name. A prefab's contents are reached by passing its root entity. Empty on a level with no Scene Graph, not an error. |
| `GetComponents` | `FSceneGraphEntityComponentInfo` per component attached to the entity. |
| `ListEntityClasses` | `Coverage`, `Classes`: an `FSceneGraphEntityClassInfo` per concrete `verse::entity` subclass the editor offers, loaded classes and unloaded prefab classes together, filtered by friendly name. `bIsPrefab` marks generated prefab classes. Partial with `RegistryLoading` while the asset registry scans. |
| `ListComponentClasses` | Same for `verse::component` subclasses. A mesh asset's component is the class Verse generates for that asset, found by the asset's name. |
| `GetEntityTransform` | The entity's world transform, or its transform relative to the prefab root inside a prefab. An entity without a transform component reports its parent's. |
| `ListPrefabs` | `Coverage`, `Prefabs`, `NumMatchingPrefabs`: entity prefab assets in the asset registry, unsaved ones included, matched by a case-insensitive substring of the asset name, without loading them. Each row carries the asset path, package, parent class path and whether that parent is another prefab. Count is before the row cap. Unlike `ListEntityClasses`, this lists assets rather than placeable classes. |
| `GetPrefab` | `FSceneGraphPrefabInfo` for a prefab asset: its root entity (the contents), generated class and parent class. |
| `GetPrefabForEntity` | `FSceneGraphPrefabInfo` of the prefab an entity comes from, whether a placed instance, an inherited member or part of a prefab's own contents. Nested prefabs resolve to the innermost. Raises when it comes from none. |
| `GetPrefabParentChain` | `ParentChain`, `NativeBaseClass`: the base prefabs a prefab derives from, nearest first, each as an `FSceneGraphPrefabInfo` with package, access specifier and Verse path, stopping at the native class. An empty chain means the prefab derives from a native class directly. |
| `GetPrefabOverrides` | `FSceneGraphPrefabOverride` per local change on a placed prefab instance: object, display property name, Modified/Replaced/Added/Removed, sub-object. Changes recorded on an outer prefab are not reported. Empty when the instance matches its prefab. |

### Write

Every write transacts and participates in undo, except `CreatePrefab`, `CreatePrefabFromEntities` and `ApplyPrefabEdits`, which compile a Blueprint.

| Tool | Effect and refusals |
| --- | --- |
| `CreateEntity` | Creates an entity of a class the editor offers at a world transform, at the persistent level root or under a parent. A parent is required inside a prefab, where the transform is relative to the prefab root and the name is a prefix. |
| `AddComponent` | Attaches a component class the editor offers. One component per type; raises when one already exists. |
| `DeleteEntity` | Destroys the entity with its children and components. Engine-owned roots, a prefab's own root and entities inherited from a prefab instance are refused. |
| `RemoveComponent` | Removes the component of the given class from the entity. |
| `SetEntityTransform` | Sets the world transform, or the prefab-relative one inside a prefab, adding a transform component when the entity has none. |
| `ReparentEntity` | Moves the entity under a new parent keeping identity and world transform; no parent means the hierarchy root. Same refusals as `DeleteEntity`, plus the prefab editor's drop rules. |
| `RenameEntity` | Renames the outliner label and keeps the entity's uniquifying suffix. Validates the name the way the rename widget does. |
| `CreatePrefab` | Creates an empty prefab asset, unsaved, in a folder under the open level's content root or at a given mounted path, deriving from the entity base, `simulation_entity` or another prefab's class. |
| `CreatePrefabFromEntities` | Moves sibling placed entities into a new unsaved prefab asset and replaces them in the scene by an instance of it. |
| `ApplyPrefabEdits` | Recompiles a prefab so edits to its contents reach placed instances. Not undoable, does not save. |
| `ResetPrefabInstance` | Discards a placed instance's local changes, removing added entities and components and restoring removed ones. |
| `BreakPrefabInstance` | Detaches a placed instance from its prefab, leaving a plain entity with the same contents. The returned `FSceneGraphEntityInfo` supersedes the passed handle, since the entity is recreated. |

## Testing

- Specs live in `Private/Tests/`, registered as `SceneGraph.Entity.EditorSubsystem` and `SceneGraph.Prefabs.EditorSubsystem` (EditorContext, `WITH_DEV_AUTOMATION_TESTS`). The `SceneGraph.` root is what the Fortnite Scene Graph presubmit runs (`FortniteGame/Build/SceneGraphBuild.xml`, substring filter). They run against the live editor subsystem and the open editor world, and create their scratch entities and prefabs through the tools themselves.
- `Tests/SceneGraphEditorSubsystemTestUtils.h` provides `FRaisedErrors`, which opens a script frame on the subsystem around a call so `RaiseScriptError` reports, and collects the raised descriptions. Assert tool failures through it; a direct call with no frame raises nothing and looks like success. Each spec wraps a call that must refuse in `ExpectRaise`, which registers the LogScript warning `ThrowScriptException` logs for every raise as an expected message before the call. Without that, each refusal leaves the spec "passed with warnings" on a project that does not set `bSuppressLogWarnings`, as the Verse presubmit's VersePrototypes project does not.

## Dependencies

- `UnrealEd`, `Slate`, `PropertyEditor`, `TypedElementFramework` and the TEDS modules are public because this module is the editor boundary for the Scene Graph. `ToolsetCore` is public for `IToolsetProvider`; the registry itself (`ToolsetRegistry`) is not a dependency, registration is reached through `ToolsetCore`.
- `SceneGraphToolset` depends on this module for the coverage structs and the shared inspection helpers (`Public/SceneGraph/SceneGraphInspectionUtil.h`, namespace `UE::SceneGraphInspection`). Keep that header free of anything the toolset cannot link.
- `USceneGraphEditorSubsystem` is not a C++ API. The class is `MinimalAPI` and none of its members are exported, so it is reached through Python, MCP and reflection only, and a direct call from another module fails to link. That is what lets its functions change without a deprecation cycle; export a member only as a deliberate decision for a named caller.

## Adding new code

- Is it a new AI-callable Scene Graph operation? Add it to `USceneGraphEditorSubsystem`. Validate every object argument up front through the `Resolve...` helpers so a bad call raises instead of crashing in the engine path, which `check()`s.
- Is it a traversal or coverage helper used by more than one report? It belongs in `SceneGraphInspectionUtil`, not in a tool body and not duplicated.
- The Pinball plugin's `USceneGraphScriptSubsystem` is a separate script API over the same utilities. It is not the model to extend; the operations it has that this subsystem lacks (duplicate, bounds, grouping, asset-path components, selection) are candidates to add here.

## Deviations

- This README documents one subsystem in a module that holds much more. The other areas are undocumented and should be filled in by whoever next changes them, not described from guesswork.
