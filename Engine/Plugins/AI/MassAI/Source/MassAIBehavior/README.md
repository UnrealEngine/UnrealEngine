---
name: MassAIBehavior
purpose: 'Runs StateTree as the decision layer for Mass entities, plus the Mass-native behaviors (LookAt, component-hit sensing, ZoneGraph annotation reaction) and the StateTree tasks/evaluators/conditions that drive Mass navigation and SmartObject use.'
status: experimental
status_remark: 'lives in the experimental MassAI plugin (IsExperimentalVersion=true, EnabledByDefault=false)'
---

## Purpose

Two public surfaces:

- The StateTree<->Mass bridge: `UMassStateTreeTrait` attaches a tree to an agent, `UMassStateTreeSchema` ("Mass Behavior") gates which nodes and external data a Mass tree may use, and `UMassStateTreeSubsystem` owns per-entity instance data and the processors that tick trees.
- Concrete behaviors usable from those trees: LookAt (`UMassLookAtSubsystem` + tasks), component-hit sensing, ZoneGraph annotation reaction, and the navigation/SmartObject `FMassStateTreeTaskBase` tasks under `Public/Tasks/`.

## Usage Notes

- A Mass behavior tree must use `UMassStateTreeSchema`; the schema rejects any node not derived from the `FMassStateTree{Task,Evaluator,Condition,PropertyFunction}Base` (or common) bases, and external data that is not a `UWorldSubsystem` or a Mass fragment. `UMassStateTreeTrait`'s asset picker filters on that schema; a tree authored against another schema will not bind.
- Every Mass node must override `GetDependencies()` to declare the fragments and subsystems it touches (`FStateTreeDependencyBuilder::AddReadOnly/AddReadWrite`). These declarations are what place the entity's tree on the correct processor with correct read/write access; an undeclared access is a data race, not a compile error.
- Tree execution is signal-driven, not per-frame: `UMassStateTreeProcessor` derives from `UMassSignalProcessorBase` and only wakes entities for the signals it subscribes to (in `UE::Mass::Signals`). A node that needs the tree to re-tick must raise one of those signals.
- Processors are not authored statically: `UMassStateTreeSubsystem` synthesizes one `UMassStateTreeProcessor` per distinct set of tree requirements (keyed by a requirements hash, shared across assets with identical access), sized from the declared dependencies. Projects customize it via `UMassBehaviorSettings::DynamicStateTreeProcessorClass`; the path is gated by the read-only cvar `ai.mass.DynamicSTProcessorsEnabled`. Do not add a `UMassStateTreeProcessor` to the schedule by hand.
- The `Behavior` processor group is server/standalone only (`UE::MassStateTree::ExecutionFlags`); behavior does not evaluate on clients. Keep client-relevant work in the `Tasks` group, which does run on clients.
- `UMassLookAtSubsystem`'s target hash grid is not write-safe (`TMassExternalSubsystemTraits::ThreadSafeWrite = false`); nodes declaring it `ReadWrite` must run where writes are serialized.

## Testing

No in-tree automation tests; the sibling `MassAITestSuite` is a stub that does not exercise this module. Behavior is validated end-to-end through MassAI/crowd sample content; the dynamic-processor requirement-hashing and the dependency builder are the highest-risk areas and need in-editor validation.

## Dependencies

- The public dependency surface is broad by design: this is the integration seam wiring StateTree to most of the Mass gameplay/AI stack (navigation, SmartObjects, representation, signals, LOD). Foundational, reusable primitives belong in the module that owns the domain, not here.
- `AIModule` is a private *include-path* dependency only (`PrivateIncludePathModuleNames`), not linked; do not promote it to a hard link and pull legacy AI runtime into every Mass agent build.
- `UnrealEd`/`EditorFramework` are editor-only private deps; keep editor-only code behind `Target.bBuildEditor`.

## Adding new code

- Adding agent behavior? It is a StateTree node: subclass the matching `FMassStateTree*Base` and place it under `Public/Tasks/`, `Public/Evaluators/`, or `Public/Conditions/`, and implement `GetDependencies()`. Do not add a bespoke processor; the subsystem synthesizes one from declared requirements.
- Does it need state shared across entities? A `UWorldSubsystem` (the schema allows these as external data), not statics on the node - see `UMassLookAtSubsystem`/`UMassComponentHitSubsystem`.
- Does it need the tree to re-tick? Raise a signal in `UE::Mass::Signals` (so the name is shared, not a local literal) and subscribe the processor to it.
- Is it project-specific gameplay? It probably belongs in a game plugin depending on this module, not here.
- Public vs Private: a type goes in `Public/` only if a tree node, a game module, or another Mass module references it. There is no `Internal/`.

## Deviations

- `UMassStateTreeProcessor` instances are created at runtime by `UMassStateTreeSubsystem`, not declared statically like ordinary `UMassProcessor`s. Reason: the set of fragment/subsystem requirements is data-driven by the trees a project authored, so the processor graph cannot be known at compile time.
- `UMassStateTreeSchema::AllowQueuedCompilation()` returns false. Reason: queued compilation can run on a Mass worker thread via `CompileIfNeededSynchronously`, which is unsafe here.

## See also

- `Engine/Plugins/Runtime/StateTree/Source/StateTreeModule` - the StateTree runtime this module specializes; node bases and `FStateTreeExecutionContext` originate there.
- `../MassNavigation`, `../MassZoneGraphNavigation`, `../MassNavMeshNavigation` - sibling modules supplying the steering/path data the navigation tasks here drive.
