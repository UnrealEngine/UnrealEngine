---
name: SmartObjectsModule
purpose: 'Runtime registry of smart objects and their slots: spatial queries, priority-based slot claiming, and hand-off of a behavior definition that a consumer plugin supplies.'
status: production
status_remark: 'plugin ships EnabledByDefault=false, so it is a per-project opt-in'
---

## Usage Notes

- `USmartObjectSubsystem` is the query and claiming surface, and `USmartObjectComponent` exists to register into it. Registration and claiming are authority-only: the subsystem is not created at all on a net client, and the component only self-registers on `ROLE_Authority` - the subsystem's own `RegisterSmartObject*` entry points do not gate. The component itself still exists on clients, and its `Replicated` members are disabled in the base class specifically so subclasses can opt into replicating smart object state.
- Registration captures the component's transform once, and nothing here tracks owner movement afterwards, so queries return stale locations for smart objects on moving actors. A consumer with movable smart objects owns that sync and calls `UpdateSmartObjectTransform` itself, which re-inserts the object into the spatial partition at its new bounds.
- This module declares `USmartObjectBehaviorDefinition` and ships no usable implementation - every real one lives in a consumer plugin, and what ships inside this plugin is test-only, in `SmartObjectsTestSuite`. Claiming a slot genuinely reserves it, but nothing runs until a definition instance is authored on the slot - or in the definition's object-level fallback list - and requested **by class** at `MarkSlotAsOccupied` time.
- Claiming is preemptive, not first-come. An enabled slot can be claimed when it is free, or when it is already claimed at a strictly lower `ESmartObjectClaimPriority` - never once it is occupied. So a claim is a reservation that can be lost to a higher-priority claimer right up until the slot is marked occupied. Marking it occupied ends preemption but not invalidation: removing the object from the simulation aborts every claim on it, occupied included, and fires the delegate installed by `RegisterSlotInvalidationCallback` - install one if you hold a handle across frames, as `UAITask_UseGameplayBehaviorSmartObject::Activate` does. The claim handle is the only public way to release a slot; there is no release-by-slot-handle.
- The subsystem is not thread-safe. `WITH_SMARTOBJECT_MT_INSTANCE_LOCK` (defaulted to 0 in the subsystem header, so enabling it is a target-level define) opts into a narrow subset documented in the block comment on `USmartObjectSubsystem`, which never covers instance lifetime or queries; off-thread consumers use an async request pattern, as `MassSmartObjects` does. The subsystem's Mass wrapper is nonetheless declared `ThreadSafeWrite=true`, which tells Mass to treat writes as reads and not serialise processors that write to it; trust the block comment, not the trait.
- The spatial structure is swappable through the subsystem's `SpacePartitionClassName` config path, with `USmartObjectOctree` shipped alongside the default hash grid. C++ falls back to `USmartObjectHashGrid` when that path fails to resolve, logging the failure rather than failing world init.

## Testing

- Automation cases live in the `UncookedOnly` `SmartObjectsTestSuite` module, on the `AITestSuite` harness (`IMPLEMENT_AI_INSTANT_TEST`, not Catch2) under `System.AI.SmartObjects.*`. Run them from the editor Automation window or with a filter on that prefix.
- They exercise a `USmartObjectTestSubsystem` subclass rather than the real subsystem, so a new test needs to go through that harness rather than fetching the world's subsystem.
- Nothing covers the editor-side collection tooling - the World Partition collection builder lives in `SmartObjectsEditorModule` - so changes there need a level to validate against: place an `ASmartObjectTestingActor`, add a `USmartObjectSimpleQueryTest` to its instanced `Tests` array, then use its `Initialize Runtime` and `Run Tests` buttons, which stand the runtime up in an editor world without a PIE session and draw the query box and its hits.

## Dependencies

- Depending on this module means adopting the plugin's required plugins, which are `Enabled` rather than optional, so a project that wants nothing but spatial slot claiming inherits all of them. `GameplayAbilities`, for instance, is pulled in only so tag-query world conditions can read tags off an ability system component.
- The public `AIModule` dependency is deliberate: this module carries the AI *query* integration itself, in an EQS generator, an EQS item type, and a blackboard key type for claim handles. Behavior integration is what belongs outside; query integration belongs here.
- `UnrealEd` and `BlueprintGraph` are **public** dependencies under `bBuildEditor` rather than private, so they propagate to every editor-build consumer even though no source file here includes a header from either. Treat them as private: do not add code that relies on their propagation.

## Adding new code

- Does the new code execute behavior, or only describe and locate a slot? Execution belongs in a consumer plugin supplying a `USmartObjectBehaviorDefinition`; data types and query integration - EQS nodes, blackboard key types - stay here. That line, not the framework involved, is what decides.
- Adding slot metadata or a selection rule? An `FSmartObjectSlotAnnotation` subclass goes under `Public/Annotations/`, a condition under `Public/WorldConditions/`.
- Adding editor tooling - asset editors, factories, details customisations, commandlets? `SmartObjectsEditorModule`, despite this module's editor dependency making it possible here.
- There is no `Internal/` surface: the module is consumed by gameplay and AI code across the engine, so anything shared here is public API.

## Deviations

- `UnsafeTypeCastWarningLevel = Warning` in `SmartObjectsModule.Build.cs`, stricter than the engine default of `Off`. Reason: a deliberate opt-in across the AI plugins - StateTree, Mass, SmartObjects, NavigationSystem and ZoneGraph.

## See also

- `Engine/Plugins/Runtime/GameplayBehaviorSmartObjects/Source/GameplayBehaviorSmartObjectsModule` - supplies the GameplayBehaviors behavior definition, plus the Behavior Tree and AI tasks that find, claim and run a slot.
- `Engine/Plugins/Runtime/MassGameplay/Source/MassSmartObjects` - the Mass-side behavior definition, and the async request pattern this module's threading notes point at.
- `Engine/Plugins/Runtime/GameplayInteractions/Source/GameplayInteractionsModule` - the StateTree-driven behavior definition.
- `../SmartObjectsEditorModule` - authoring, visualisation, and the World Partition collection builder.
