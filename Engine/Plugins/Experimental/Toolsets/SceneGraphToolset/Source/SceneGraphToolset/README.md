---
name: SceneGraphToolset
purpose: 'Editor-only, read-only inspection of Scene Graph assets, loaded entities, components, overrides and archetype relationships.'
status: experimental
status_remark: 'Enabled per project; all six tools declare AIAccessMode=Read.'
---

## Tools and return shapes

`USceneGraphToolset` registers six AI-callable functions through `ToolsetRegistry`. Prefab inputs accept an exact asset object path or a unique bare name. Bare-name resolution fails on ambiguity or while the registry is still scanning; use an exact path in that case. `USceneGraphEditorSubsystem` (EntityEditor) holds the rest of the read surface: `ListPrefabs` lists the assets and their paths without loading them, and `DescribePrefab` and `DescribeWorld` return the prefab and world entity trees, the former with the prefab's base-prefab chain.

| Tool | Result and scope |
| --- | --- |
| `ListPrefabInstances` | `Coverage`, `Instances`: loaded placements of the exact prefab class, including nested placements, with identity, root/component override counts and position. |
| `ListInstancedMeshPopulations` | Loaded editor ISM/HISM populations, meshes/materials, instance counts, collision/bounds and an explicit entity-cost projection. |
| `GetObjectArchetypeChain` | One already-loaded object's exact archetype chain, including intermediate templates. |
| `GetWorldArchetypeGraph` | Exact archetype chains for loaded editor entities and requested components/subobjects. |
| `GetPrefabArchetypeGraph` | The same graph for a prefab CDO tree; may load the requested prefab. |
| `GetPrefabPackingContext` | Registry inheritance/dependencies, package metadata and loaded placements of the candidate or derived classes. |

**Schema change:** `ListPrefabInstances` returns a named result structure instead of a bare array. Consumers must read `Instances` and check `Coverage`. MCP JSON uses lower-camel-case field names (for example `returnValue.coverage.status`, `returnValue.instances`), while reflected boolean names retain their `b` prefix.

## Coverage contract

Every result includes `FSceneGraphCoverage`:

- `Status=Complete`: the inspection completed within `Scope` and the data projection described by `IncludedData`.
- `Status=Partial`: useful data was returned, but `Reasons` identifies omitted rows, an incomplete traversal or unavailable requested metadata.
- `Status=Unavailable`: the requested source could not be inspected, for example an invalid root or missing editor scene. An empty collection here is not evidence of absence.
- `Scope`: describes the requested population, including the selected root, prefab or name filter. Loaded editor scopes exclude unloaded cells, PIE, previews and inactive worlds.
- `IncludedData`: requested categories such as `Entities`, `Components`, `Properties`, `Overrides` and `Subobjects`. An unrequested category is not an empty population.

Reason codes include `MaxResults`, `MaxEntities`, `MaxObjects`, `MaxChainDepth`, `RegistryLoading`, `NotFullyLoaded` and `InvalidOwnership`. Treat unfamiliar reason codes as incomplete coverage. Legacy `bTruncated` fields retain their narrower output-limit meaning; they are not the completion contract.

A positive existence answer needs an inspected matching row. A negative answer needs complete population coverage, the required category in `IncludedData`, and available predicate values on every relevant row. Per-value guards still apply on complete reports: untracked override state and missing package sizes remain explicit unknown/not-applicable values. `Complete` does not claim all live state was exported.

Optional properties, override lists and subobject rows are deliberately omitted when disabled.

## Identity

Entity, component and subobject rows carry exact object paths (`EntityPath`, `ComponentPath`, `ObjectPath`, with `ClassPath` and `OuterPath`). Pass a returned path directly to `GetObjectArchetypeChain` for drill-down. Object paths are exact for the current loaded objects, including externally packaged objects; they are not persistent IDs across renames or reloads. UObject outer relationships and Scene Graph parent relationships are distinct.

`GetWorldArchetypeGraph` validates an explicit root by its ancestry to a loaded editor level root. Asset CDOs, detached entities, PIE objects and preview entities are outside that scope.

## Overrides and properties

Override entries are `FSceneGraphOverrideEntry`, the one shape shared with EntityEditor's tree and prefab tools, documented on the struct in EntityEditor's `SceneGraphEditorTypes.h`. `RootOverrideOperation` records whole-object operations. Per-property `OverrideOperation` queries the effective operation through the override system, including root `Replace` even without child markers. `bOverridden` follows that operation. `bOverrideStateKnown=false` with `OverrideOperation=NotTracked` means tracking was unavailable; false is not a known unchanged value. Optional override lists contain recorded child operations, with `bIntermediate` distinguishing ancestor bookkeeping from leaf entries. Counts of those entries are not a count of all properties covered by a root replacement.

Property export text is diagnostic live data, not a typed query format or serialized-byte diff. Transient/duplicate-transient properties are omitted; native static arrays currently export element zero.

## Limits and archetype graphs

Negative entity/object/result limits mean unlimited; zero returns no corresponding rows. `MaxChainDepth` includes the source and must be positive. The defaults are intended for initial inspection, not full-scene absence queries. Limits bound output, not total work: ISM surveys inspect all instance positions even when no transform rows are requested. There is no pagination, stable snapshot ID, scan-time budget or cancellation contract yet.

Archetype reports keep separate `Sources` and deduplicated `Objects`. Each source carries an ordered chain of report-local IDs, `bComplete` and `Termination`; shared templates keep their identities. Records include exact archetype/CDO/prefab paths, relative CDO paths, outer/parent and storage/logical package information, tracking and property operations. `NumSourceChains` counts returned dependencies, not all project instances. `ArchetypeId=-1` can mean a record was omitted: check `ArchetypePath` and coverage.

The bulk graph is useful for locating shared template dependencies; request a single chain with properties for detailed overrides. Equal values do not imply interchangeable objects or safe shared mutable state.

## Instanced meshes and packing context

ISM/HISM populations cover geometry outside the entity tree. `MaxInstanceTransforms=0` omits transform rows; positive caps make coverage partial when rows are omitted, and negative means unlimited. `MaxPopulations` limits component rows. Distinct positions are rounded to centimeters and are not a full duplicate-placement predicate.

`AsEntities` projects one entity, transform/mesh/replication components, one mesh value object and mesh/material reference wrappers per instance. It is a stated model, not measured memory or a universal conversion policy. Per-instance custom data is not modeled.

Packing context returns direct package dependencies/referencers, transitive derived-prefab metadata and loaded placements of the candidate or derived classes. Each list has an independent `MaxResults` cap. Missing registry data, inferred class paths, unloaded roots and list caps affect coverage. Disk size is package metadata, not an object cost or predicted saving. Registry references are discovery candidates, not exhaustive object-level reference safety evidence. Inspect the candidate/derived CDO graphs and loaded consumer chains, then measure saved/cooked bytes before choosing a packing representation.

## Read behavior and validation

Every tool declares read access and runs through the game-thread toolset registry. Inspection does not author edits, enable override tracking or save packages. Prefab APIs may load the requested asset. Transform getters evaluate current state and can refresh caches or notify dependents; this is not a promise of zero in-memory effects. Unloaded cells are never included in a loaded-world result.

Automation tests:

- `AIAssistant.Toolsets.SceneGraph.ArchetypeChains`: distinct source identities, shared records, observed dependency counts, limits/cycles and preserved archetype/tracking/package state.
- `AIAssistant.Toolsets.SceneGraph.InspectionSemantics`: inherited access, root replacement, metadata failure stages, entity and component handles, subobject paths, transform presence, selected-root membership/counts and depth/nested/entity-budget coverage using transient fixtures. It exercises the shared EntityEditor walk and lint helpers through this module.

Further useful work: typed component/property predicates with unknown results; stable snapshot pagination and scan budgets; depth/fan-out/subtree hotspot summaries; effective-value and redundant-override comparisons; transform-origin/reference dependency graphs; saved audit rules and snapshot diffs. These are suggestions, not tools exposed by this change.

## Implementation and dependencies

New tools should use `AICallable`, `AIAccessMode="Read"`, reflected result structures and the common coverage contract.

Dependencies include `ToolsetRegistry`, `AssetRegistry`, `UnrealEd`, `BlueprintGraph`, `CoreUObject`, `Engine`, and Scene Graph `Entity`, `EntityEditor`, `EntityLevel`, `Component` and `VerseNative`. `EntityEditor` supplies the result structs and the shared inspection helpers (`UE::SceneGraphInspection`): coverage bookkeeping, level roots, the entity tree walk, override and property description. `VerseNative` supplies interop statics referenced by mesh-component headers. `BlueprintGraph` owns `FKismetEditorUtilities` in this stream and is only exercised by the automation tests' transient prefab fixtures. The module is editor-only because prefab and override inspection require editor data. Existing editor navigation/mutation tools can consume exact paths; shared read/query behavior should be coordinated with `ValkyrieToolset`'s entity tools.
