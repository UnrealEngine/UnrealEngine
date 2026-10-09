---
name: SceneGraphToolset
purpose: 'Editor-only, read-only inspection of Scene Graph assets, loaded entities, components, overrides and archetype relationships.'
status: experimental
status_remark: 'Enabled per project; all ten tools declare AIAccessMode=Read.'
---

## Tools and return shapes

`USceneGraphToolset` registers ten AI-callable functions through `ToolsetRegistry`. Prefab inputs accept an exact asset object path or a unique bare name. Bare-name resolution fails on ambiguity or while the registry is still scanning; use an exact path in that case.

| Tool | Result and scope |
| --- | --- |
| `ListPrefabs` | `Coverage`, `Prefabs`, `NumMatchingPrefabs`: matching registry assets, including unsaved assets, without loading them. Count is before the row cap. |
| `GetPrefabParentChain` | `Coverage`, `ParentChain`, `NativeBaseClassName`: base prefabs nearest first, stopping at the native class. May load the requested prefab. |
| `DescribePrefab` | Prefab CDO tree, inheritance/origins, components, local transforms, overrides, optional properties/subobjects, saved Verse metadata and access lint. May load the requested prefab. |
| `GetWorldEntityTree` | Loaded editor entity trees, components, origins, local transforms, global positions, overrides and object counts. |
| `ListPrefabInstances` | `Coverage`, `Instances`: loaded placements of the exact prefab class, including nested placements, with identity, root/component override counts and position. |
| `ListInstancedMeshPopulations` | Loaded editor ISM/HISM populations, meshes/materials, instance counts, collision/bounds and an explicit entity-cost projection. |
| `GetObjectArchetypeChain` | One already-loaded object's exact archetype chain, including intermediate templates. |
| `GetWorldArchetypeGraph` | Exact archetype chains for loaded editor entities and requested components/subobjects. |
| `GetPrefabArchetypeGraph` | The same graph for a prefab CDO tree; may load the requested prefab. |
| `GetPrefabPackingContext` | Registry inheritance/dependencies, package metadata and loaded placements of the candidate or derived classes. |

**Schema change:** the four list/chain APIs above return named result structures instead of bare arrays. Consumers must read `Prefabs`, `ParentChain`, `Levels` or `Instances` and check `Coverage`. MCP JSON uses lower-camel-case field names (for example `returnValue.coverage.status`, `returnValue.nodes`), while reflected boolean names retain their `b` prefix.

## Coverage contract

Every result includes `FSceneGraphCoverage`:

- `Status=Complete`: the inspection completed within `Scope` and the data projection described by `IncludedData`.
- `Status=Partial`: useful data was returned, but `Reasons` identifies omitted rows, an incomplete traversal or unavailable requested metadata.
- `Status=Unavailable`: the requested source could not be inspected, for example an invalid root or missing editor scene. An empty collection here is not evidence of absence.
- `Scope`: describes the requested population, including the selected root, prefab or name filter. Loaded editor scopes exclude unloaded cells, PIE, previews and inactive worlds.
- `IncludedData`: requested categories such as `Entities`, `Components`, `LocalTransforms`, `Properties`, `Overrides` and `Subobjects`. An unrequested category is not an empty population.

Reason codes include `MaxNodes`, `MaxDepth`, `NestedInstancesExcluded`, `MaxResults`, `MaxEntities`, `MaxObjects`, `MaxChainDepth`, `RegistryLoading`, `NotFullyLoaded`, `InvalidOwnership` and metadata-specific failures. Treat unfamiliar reason codes as incomplete coverage. Legacy `bTruncated` fields retain their narrower output-limit meaning; they are not the completion contract. In particular, depth and nested-instance exclusions can be partial with `bTruncated=false`.

A positive existence answer needs an inspected matching row. A negative answer needs complete population coverage, the required category in `IncludedData`, and available predicate values on every relevant row. Per-value guards still apply on complete reports: untracked override state, absent transform components and missing package sizes remain explicit unknown/not-applicable values. `Complete` does not claim all live state was exported.

Optional properties, override lists and subobject rows are deliberately omitted when disabled. Depth and nested-instance exclusions always make tree coverage partial, even when explicitly requested. Summary-only `MaxNodes=0` similarly means the entity rows were not inspected. `ListPrefabs.NumMatchingPrefabs` counts the current registry snapshot before limiting rows; it is not a project-wide total while discovery is incomplete.

## Identity and tree structure

Trees are flat, depth-first arrays with `Id`, `ParentId` and `Depth`. IDs are local to a single report. Each root has `ParentId=-1`, including a selected subtree whose actual parent is outside the report.

Entity rows carry `EntityPath`, `ClassPath`, `OuterPath` and `ParentEntityPath`. Component rows carry `ComponentPath`, `ClassPath`, `EntityPath` and `OuterPath`. Requested subobject rows include nested objects with `ObjectPath`, `ClassPath` and `OuterPath`. Findings identify their affected `ObjectPath`. Class tallies use full class paths, so equally named classes stay separate. Short names remain display labels.

Pass a returned entity/component/subobject path directly to `GetObjectArchetypeChain` for drill-down. Object paths are exact for the current loaded objects, including externally packaged objects; they are not persistent IDs across renames or reloads. UObject outer relationships and Scene Graph parent relationships are distinct.

Both world-tree APIs validate an explicit root by its ancestry to a loaded editor level root before reading transforms. Asset CDOs, detached entities, PIE objects and preview entities are outside that scope.

## Values, overrides and access

`Translation`, `Rotation` and `Scale` are evaluated local transform values; translation uses centimeters, rotation uses degrees. Check both `bHasTransformComponent` and `bHasLocalTransform` before using them. Entities without a transform component retain default identity values, which are not a transform-component match. World-tree `GlobalTranslation` is a position only, gated by `bHasGlobalTransform`; it cannot establish full global-transform identity. Transform origin can differ from the entity parent, and the tree's `Origin` enum describes prefab provenance, not transform origin.

Property export text is diagnostic live data, not a typed query format or serialized-byte diff. Ordinary trees omit base entity/component plumbing and transient/duplicate-transient properties; native static arrays currently export element zero. Use the dedicated numeric transform fields for numeric predicates. Replication-enabled state is effective and can include ancestor state.

`RootOverrideOperation` records whole-object operations. Per-property `OverrideOperation` queries the effective operation through the override system, including root `Replace` even without child markers. `bOverridden` follows that operation. `bOverrideStateKnown=false` with `OverrideOperation=NotTracked` means tracking was unavailable; false is not a known unchanged value. Optional override lists contain recorded child operations, with `bIntermediate` distinguishing ancestor bookkeeping from leaf entries. Counts of those entries are not a count of all properties covered by a root replacement.

`FieldReadAccess` is the stored specifier. `FieldAccess` separately exposes effective inherited read access, declaring object/owner paths, resolution availability and an invalid-local-edit flag. An inherited copy of the declaration's access is valid. A changed local value or an explicit `VerseAccessibility` override on inherited presence is diagnosed; a whole-object replacement alone is not proof of an access edit. The field fallback is Public. These tools do not read unsaved TEDS-only field edits or write-access columns.

`DescribePrefab` reads class Verse metadata from the on-disk asset-registry entry. `bVerseRegistryEntryAvailable`, `bVerseMetadataTagAvailable` and `bVerseMetadataParsed` distinguish failure stages. `bVerseDataFromLastSave` becomes true only after a successful complete parse. Otherwise access/concrete fields are defaults, coverage is partial and lint reports `VerseDataUnavailable`. `VerseClassStub` is an approximate reconstruction, identified by `bVerseClassStubIsApproximate`, not a guarantee of the emitted digest.

Access lint also reports inconsistent access halves, exposure conflicts and disabled reflection CVars. Depth, nested-instance and failed traversal coverage produce `FindingsPartialDueToTruncation`; an empty findings array on a partial inspection does not establish a clean prefab.

## Example: identity transform components

Request `GetWorldEntityTree` with nested descent enabled, enough nodes/depth for the intended scope, and properties disabled. This Python example operates on the decoded MCP `returnValue`. It tests exact identity in the exported local T/R/S representation, not approximate quaternion equivalence:

```python
import math

def identity_components(tree):
    coverage = tree.get("coverage", {})
    complete = (coverage.get("status") == "Complete"
                and "LocalTransforms" in coverage.get("includedData", []))
    matches = []
    for node in tree.get("nodes", []):
        if node.get("bHasTransformComponent") is False:
            continue
        if (node.get("bHasTransformComponent") is not True
                or node.get("bHasLocalTransform") is not True):
            complete = False
            continue
        try:
            t = [node["translation"][k] for k in ("x", "y", "z")]
            r = [node["rotation"][k] for k in ("pitch", "yaw", "roll")]
            s = [node["scale"][k] for k in ("x", "y", "z")]
            if not all(math.isfinite(v) for v in t + r + s):
                complete = False
                continue
        except (KeyError, TypeError, ValueError):
            complete = False
            continue
        if t == [0, 0, 0] and r == [0, 0, 0] and s == [1, 1, 1]:
            matches.append(node["entityPath"])
    return {"exists": True if matches else (False if complete else None),
            "entityPaths": matches, "matchesComplete": complete}
```

For tolerant identity, choose explicit translation, quaternion-angle and scale tolerances with units. Finite-value validation, quaternion sign equivalence and the distinction between local/global transforms belong in a future native predicate API. Identity does not establish that a transform component is removable: origins, references, descendants, replication or runtime behavior may depend on it.

## Counts, limits and archetype graphs

`NumEntitiesExpanded`, per-level expanded counts and world `NumDistinctPrefabs` use a separate full traversal. A selected placed prefab root counts as a placement; a prefab asset CDO itself does not. Other tree counters, override counts and `ObjectClassCounts` describe returned nodes. Object totals include entities, components and owned subobjects; ownership traversal stops at entity/component boundaries to avoid double counting.

Negative node/entity/object/result limits mean unlimited; zero returns no corresponding rows. Tree depth zero includes only the root. `MaxChainDepth` includes the source and must be positive. The defaults are intended for initial inspection, not full-scene absence queries. Limits bound output, not total work: tree summaries scan the expanded population, and ISM surveys inspect all instance positions even when no transform rows are requested. There is no pagination, stable snapshot ID, scan-time budget or cancellation contract yet.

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
- `AIAssistant.Toolsets.SceneGraph.InspectionSemantics`: inherited access, root replacement, metadata failure stages, exact object/subobject paths, transform presence, selected-root membership/counts and depth/nested/node-budget coverage using transient fixtures.

Further useful work: typed component/property predicates with unknown results; stable snapshot pagination and scan budgets; depth/fan-out/subtree hotspot summaries; effective-value and redundant-override comparisons; transform-origin/reference dependency graphs; saved audit rules and snapshot diffs. These are suggestions, not tools exposed by this change.

## Implementation and dependencies

Both tree APIs share `WalkEntityTree`. Prefab provenance uses archetype ownership plus nested-instance ancestry to distinguish inherited contents from independently placed instances of the same base prefab. New tools should use `AICallable`, `AIAccessMode="Read"`, reflected result structures and the common coverage contract.

Dependencies include `ToolsetRegistry`, `AssetRegistry`, `UnrealEd`, `BlueprintGraph`, `CoreUObject`, `Engine`, and Scene Graph `Entity`, `EntityEditor`, `EntityLevel`, `Component` and `VerseNative`. `EntityEditor` supplies the coverage result structs and the shared inspection helpers (`UE::SceneGraphInspection`). `VerseNative` supplies interop statics referenced by mesh-component headers. `BlueprintGraph` owns `FKismetEditorUtilities` in this stream and is only exercised by the automation tests' transient prefab fixtures. The module is editor-only because prefab and override inspection require editor data. Existing editor navigation/mutation tools can consume exact paths; shared read/query behavior should be coordinated with `ValkyrieToolset`'s entity tools.
