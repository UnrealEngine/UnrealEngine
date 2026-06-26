---
name: MassSmartObjects
purpose: 'Bridges Mass entities to the SmartObjects subsystem: lets Mass agents find, claim, use, and release SmartObject slots, and registers actor-instance-backed entities as SmartObjects.'
status: experimental
status_remark: 'lives in the experimental MassGameplay plugin (IsExperimentalVersion=true, EnabledByDefault=false)'
---

## Purpose

Two distinct surfaces share this module:

- User side: an entity with `FMassSmartObjectUserFragment` (via `UMassSmartObjectUserTrait`) finds candidate slots, claims one, runs a `USmartObjectMassBehaviorDefinition`, and releases it. `FMassSmartObjectHandler` is the entry point.
- Provider side: an entity carrying `FSmartObjectRegistrationFragment` + `FMassActorInstanceFragment` gets a runtime SmartObject created/destroyed as it moves in and out of range (`MassSmartObjectRegistration.*`). Signal-driven and independent of the user side.

## Usage Notes

- `FMassSmartObjectHandler` is a stack-only mediator over the execution context, `USmartObjectSubsystem`, and `UMassSignalSubsystem`. Construct it in method scope inside a processor's `Execute` and discard it; it caches subsystem references valid only for that scope. The same lifetime rule applies to `FMassBehaviorEntityContext` (holds an `FMassEntityView`).
- Candidate finding is asynchronous: `FindCandidatesAsync` returns an `FMassSmartObjectRequestID` (1:1 with the requesting `FMassEntityHandle`), and the caller polls `GetRequestCandidates` (filled by `UMassSmartObjectCandidatesFinderProcessor`) before `ClaimCandidate`. A same-frame answer is not guaranteed.
- This module is the mechanism, not the decision logic. The StateTree tasks that drive an agent through find/claim/use (`MassFindSmartObjectTask`, `MassClaimSmartObjectTask`, `MassUseSmartObjectTask`) live in `MassAIBehavior`; new gameplay-facing behavior usually belongs there.
- New callers should use the `FindCandidatesAsync` overload taking `FFindCandidatesParameters`; the world-location and lane-location overloads are `UE_DEPRECATED(5.7)`, and the `FMassEntityManager`-taking handler constructor is `UE_DEPRECATED(5.6)`.
- The most-recently-used-slot anti-reuse filter is off by default: `UMassSmartObjectSettings::MRUSlotsMaxCount` defaults to 0, which disables the filter, and the `UMRUSlotsProcessor` cooldown pass separately idles unless `bUseCooldownForMRUSlots` is set. The slot cap must stay in sync with `FMRUSlots::MaxNumSlots` (4).
- Lane-based queries need a `USmartObjectZoneAnnotations` component on the ZoneGraph and the configured `SmartObjectTag`; without baked annotation only the world-location path works.

## Testing

No in-tree automation tests. Coverage is end-to-end through the `MassAIBehavior` SmartObject StateTree tasks and AI sample content; changes to the claim/use/release or registration state machine should be validated in a running AI scene.

## Dependencies

- This is the integration seam between Mass and `SmartObjectsModule`; depending on both is intrinsic. `SmartObjectsModule`, `ZoneGraph`, `ZoneGraphAnnotations` are public (their types appear in public fragments/handler signatures). `MassActors` is private - used only by the provider/registration side; the user side must not gain a hard dependency on actor-backed entities.
- Keep this the only place Mass and SmartObjects knowledge meet. Consumers (`MassAIBehavior`, `MassAIDebug`, InstancedActors, crowd) should depend on the handler/fragment types here rather than re-deriving the bridging.

## Adding new code

- Is it agent decision/behavior logic (when to seek, which object)? It belongs in `MassAIBehavior`'s StateTree tasks, not here.
- A new SmartObject behavior agents run on arrival? Subclass `USmartObjectMassBehaviorDefinition` and override `Activate`/`Deactivate`, mutating the entity via the supplied `FMassCommandBuffer`; do not mutate entities directly from behavior code.
- A new way to find candidates? Extend `FFindCandidatesParameters` and the finder processor rather than adding bespoke `FindCandidatesAsync` overloads (that pattern is being deprecated away).
- Does it require actor-backed entities (`FMassActorInstanceFragment`)? It belongs on the provider/registration side and may use the private `MassActors` dependency; user-side code must not. There is no `Internal/` surface - keep cross-plugin `Public/` intentional.

## Deviations

- `FMassSmartObjectHandler` and `FMassBehaviorEntityContext` are non-copyable stack-scoped structs holding bare references rather than the usual subsystem-pointer pattern. Reason: they exist only to batch SmartObject calls within one processor/task execution, where subsystem lifetime is the caller's guarantee.
- Several public fragments (`FMassSmartObjectUserFragment`, the request fragments) opt into `TMassFragmentTraits<...>::AuthorAcceptsItsNotTriviallyCopyable` because they hold `FGameplayTagContainer`/`FGameplayTagQuery`; intentional, not an oversight to "fix" by trimming the tag members.

## See also

- `Engine/Plugins/AI/MassAI/Source/MassAIBehavior` - the StateTree tasks that drive the find/claim/use lifecycle through this module's handler.
- `Engine/Plugins/Runtime/SmartObjects` - the non-Mass SmartObjects subsystem this module integrates; its claim/slot/definition semantics are authoritative.
