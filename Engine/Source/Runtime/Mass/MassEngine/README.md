---
name: MassEngine
purpose: 'Bridges Mass entities to heavyweight engine subsystems - static-mesh/ISM rendering, Chaos rigid bodies, and navigation relevance - driven from fragments with no per-entity actor or component.'
status: experimental
---

## Purpose

Three independent fragment/processor surfaces, each letting an entity participate in an engine subsystem that normally needs a `UPrimitiveComponent`/`AActor`:

- **Mesh** (`Public/Mesh/`) - drives the renderer from public fragments (`FMassStaticMeshFragment`, `FMassRenderStaticMeshFragment`, `FMassRenderISMFragment`, `FMassRenderPrimitiveFragment`); the render-state machinery (`FMassRenderStateFragment` and the `FMassRenderStateHelper` hierarchy) is private.
- **Physics** (`Public/Physics/`) - batched `FBodyInstance` creation/teardown for Chaos.
- **AI** (`Public/AI/`) - registers entities as `FNavigationElement`s so they affect navmesh generation.

The surfaces share only the module's signal/group-name vocabulary in `MassEngineTypes.h`; they are otherwise decoupled and adopted independently.

## Status

Experimental: the entity-driven render-state representation (the `FMassRenderStateHelper` storage and casting scheme) is expected to change. Do not build external code on the render-state helper being held as a `TSharedPtr` or reached via `static_cast`.

## Usage Notes

- State changes reach these processors by raising named signals in `UE::Mass::Signals` (`TransformChanged`, `MeshChanged`, `MeshVisualPropertyChanged`, `RenderStateDirty`), not by mutating processor state. Move an entity without signalling `TransformChanged` and its render/navigation footprint will not update. Each processor header lists the signals it consumes.
- Navigation updates are throttled by default: a moving entity is pulled from the navmesh and re-added once it settles, tuned by the `mass.navigation.*` cvars. Consumers expecting per-frame navmesh under moving entities must account for this or disable `mass.navigation.ThrottleDirtyUpdates`.
- `FMassISMGroupingFragment` is an optional const shared fragment whose `GroupId` is folded into the ISM identity hash, so entities with different `GroupId`s partition into separate ISM entities (per-cell/per-level scoping); otherwise-identical entities sharing a `GroupId` still share an ISM.
- Render-state create/update/destroy processors set `bRequiresGameThreadExecution = true` (scene-proxy and component register/unregister are GT-only). Proxy creation can be deferred pending PSO precaching, so a proxy may not exist the same frame setup runs.
- Physics body initialization is deferred and batched (`UMassPhysicsBodyInstancesBatcher` -> batch initializer); a body is not live in the Chaos scene the frame its fragment is added. Shared `FBodyInstance` pointers can outlive their owning `UObject` - validate before dereferencing as the fragment comments require.

## Testing

No in-tree automation tests. The render, navigation, and physics paths are validated end-to-end by consuming projects; the editor (`WITH_EDITOR` hit-proxy/visualization) and cooked paths are structurally different and need separate validation.

## Dependencies

- Public dependency on `Engine`, `RenderCore`, `RHI`, and `Chaos` is the intended boundary: MassEngine is where Mass is allowed to reach rendering and physics. Lower Mass modules (`MassEntity`, `MassCore`, `MassSignals`) must not gain these dependencies to absorb code that belongs here.
- `UnrealEd` is a private, editor-only dependency (`bBuildEditor`). Editor-only code (hit proxies, selection/visualization) is gated with `WITH_EDITOR` inline, not split into a sibling editor module.

## Adding new code

- Does the feature need `Engine`, rendering, physics, or navigation? If not, it belongs lower in the Mass stack, not here - this module exists to localize those dependencies.
- Adding a new renderable representation? Extend the appropriate level of the render-state helper hierarchy (e.g. `FMassBaseStaticMeshRenderStateHelper` for a static-mesh-shaped renderable), which is private under `Private/Mesh/`, and add setup/dirty/destroy processors mirroring the static-mesh/ISM trio. The public surface is the mesh fragments plus the processors; the helpers and `FMassRenderStateFragment` are private.
- Does a property affect rendering or navigation after spawn? Wire it to a signal in `UE::Mass::Signals` and have the relevant dirty/update processor listen - do not add per-frame polling.
- Touching scene proxies, component registration, or render state? It must run on the game thread, and must respect the PSO-precache deferral rather than assuming an immediate proxy.
- Editor-only? Gate with `WITH_EDITOR`/`WITH_EDITORONLY_DATA` inline; this ships a single binary across configurations.

## Deviations

- `FMassRenderStateHelper` subclasses stand in for a `UPrimitiveComponent` that is never created, as plain (non-`UObject`) types implementing `IPrimitiveComponent`/`IStaticMeshComponent`. Reason: per-entity scene-component objects are exactly the cost this module exists to avoid.
- `FMassRenderStateFragment` holds a `TSharedPtr<FMassRenderStateHelper>` retrieved via unchecked `static_cast` rather than `FInstancedStruct`. Reason (in-code @Todo): the helper hierarchy carries `std::atomic` members (in `FMassPrimitiveRenderStateHelper`) that instanced structs cannot hold.
- Fragments wrapping renderer/physics handles opt out of trivial-copyability via `TMassFragmentTraits<T>::AuthorAcceptsItsNotTriviallyCopyable`. Reason: they cannot be relocated with a raw memcpy.
