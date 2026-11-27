---
name: MassEntity
purpose: 'Engine/world-facing layer of the Mass ECS: hosts the per-UWorld FMassEntityManager, drives processing phases from world ticks, owns Mass settings and Engine-aware subsystem access, and binds the Engine-free MassCore runtime to worlds at module startup.'
status: production
status_remark: 'the ECS core moved to MassCore; most Public/ headers are deprecated forwarders'
---

## Status

The Mass runtime core - entity manager, archetype storage, queries, processors, observers, command buffers, relations, debugger core - now lives in the Engine-free `MassCore` module (`Engine/Source/Runtime/Mass/MassCore`) under `Mass/`-prefixed headers (e.g. `MassEntityManager.h` -> `Mass/EntityManager.h`). Nearly every header at this module's `Public/` root is a `UE_DEPRECATED_HEADER` forwarder (deprecated across 5.8-5.9); new code includes the `Mass/`-prefixed MassCore header and depends on `MassCore`, not the shim. What remains live is the Engine binding: per-world hosting of the entity manager, processing-phase ticking, Mass settings, Engine-aware subsystem access, and world-side utility and debug helpers.

## Usage Notes

- Gameplay code reaches the per-`UWorld` manager via `UMassEntitySubsystem::GetMutableEntityManager()` or the `MassWorldUtils.h` helpers; it does not construct `FMassEntityManager` (a MassCore type) directly.
- `StartupModule` is a load-order contract: it binds the hooks that make Engine-free MassCore facilities world-aware, registers the built-in relation and element bitsets, and publishes settings-driven defaults. An entity manager initialized before that runs on fallback defaults with unbound hooks; the fix belongs at the manager's creation site - load the `MassEntity` module first (see `UMassEntitySubsystem::Initialize`).
- New Mass-related world subsystems derive from `UMassSubsystemBase`: it gates creation (`AreRuntimeMassSubsystemsAllowed`, and `IsCoreCreationAllowed`, which in editor builds keeps an editor preview world's Mass core from being created with the world; its first core request then creates only the entry class and its dependencies, and `Mass.OnDemandCoreInPreviewWorlds` off at startup restores creation with the world), and registers threading traits via `UE::Mass::Subsystems::RegisterSubsystemType` - game-thread-only by default, so declare non-default traits explicitly or processors consuming the subsystem get serialized.
- Mass configuration is `UMassEntitySettings` / per-module `UMassModuleSettings` subclasses (`config=Mass`, so `DefaultMass.ini`), auto-registering under the "Mass" Project Settings section; the per-phase processor configs consumed by `FMassProcessingPhaseManager` live there.
- `Internal/MassEntityHooks.h` is module-startup plumbing, not an extension surface for other modules.

## Testing

- Tests live in the separate `MassEntityTestSuite` developer module (`Engine/Source/Developer/MassEntityTestSuite`), `DynamicallyLoadedModuleNames`-declared only under `Target.bBuildDeveloperTools`; shipping builds carry no test dependency. `StartupModule` loads the suite last (under `WITH_UNREAL_DEVELOPER_TOOLS`), deliberately after all hooks and settings are published.

## Dependencies

- This module sits between the Engine-free `MassCore` and the gameplay Mass stack. Consumers that only need entity/query/processor types should depend on `MassCore`; depend on `MassEntity` only for world hosting, phase ticking, settings, or subsystem access. Never depend on a gameplay/AI Mass module from here.
- Anything here that does not genuinely need `Engine` belongs in `MassCore` instead.
- `UnrealEd`/`EditorSubsystem` are private and gated on `bBuildEditor || bCompileAgainstEditor`; editor-only code stays behind that gate rather than splitting a sibling module.

## Adding new code

- Is it ECS mechanics or shared Mass vocabulary with no `Engine` dependency? -> `MassCore`, under `Public/Mass/`.
- Is it gameplay-facing (movement, LOD, representation, spawning)? -> a `MassGameplay`/`MassAI` module, never here.
- Does it bridge entities to heavyweight engine subsystems (ISM rendering, rigid bodies, navigation)? -> `Mass/MassEngine`, not here.
- Does MassCore need world/Engine behavior it cannot implement itself? Declare the hook on the MassCore side, implement it here, and bind/unbind it from module startup/shutdown via `Internal/MassEntityHooks.h` - do not make MassCore reach for `Engine` types.
- Do not add content to the deprecated forwarders in `Public/`; they exist only to be deleted.
- Debug-only instrumentation goes behind `WITH_MASSENTITY_DEBUG`; trace points behind the Mass trace macros.

## Performance Expectations

- The framework hot loops (chunk iteration, query matching, command flush) live in `MassCore`. This module's recurring cost is the per-phase tick dispatch in `FMassProcessingPhaseManager`; work added there runs every frame per world per phase and must stay O(processors), never per-entity.

## See also

- `Engine/Source/Runtime/Mass/MassCore` - the Engine-free Mass runtime this module fronts; destination of the headers extracted from here and the right dependency for most consumers.
- `Engine/Source/Runtime/Mass/MassEngine` - sibling bridging Mass entities to rendering, physics, and navigation.
- `Engine/Source/Developer/MassEntityTestSuite` - the automation/stress tests for this module and MassCore.
