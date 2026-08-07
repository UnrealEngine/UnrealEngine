---
name: GameplayBehaviorSmartObjectsModule
purpose: 'Supplies GameplayBehaviors as a SmartObjects behavior definition, with the Behavior Tree task that finds and claims a slot and the AI task that runs the behavior and releases it.'
status: experimental
---

## Status

`IsExperimentalVersion=true` here and `IsBetaVersion=true` on the required `GameplayBehaviors` plugin are Plugin-Browser maturity labels; neither affects enablement, which is a per-project opt-in either way. Enabling this bridge also opts a project into `GameplayBehaviors`.

The non-handle entry points are `UE_DEPRECATED(5.3)` and are the surface to be removed.

## Usage Notes

- New callers claim the slot themselves and pass the handle in, through `UseSmartObjectWithGameplayBehavior` / `MoveToAndUseSmartObjectWithGameplayBehavior` - so set the priority at your own `MarkSlotAsClaimed`, because that pair takes a `ClaimPriority` argument and ignores it, the slot being already claimed by the time it runs. The deprecated entry points claim on the caller's behalf instead, at a hard-coded `ESmartObjectClaimPriority::Normal`.
- This is a bridge module: it owns no smart object state and no behavior logic. `SmartObjectsModule` owns registration, slots and claiming, `GameplayBehaviorsModule` owns behavior execution, and this module is only the glue between them.
- The types here were extracted from `SmartObjectsModule`; `Config/DefaultGameplayBehaviorSmartObjects.ini` is nothing but the `[CoreRedirects]` that keep pre-split assets and Blueprints loading. Treat it as load-bearing, and add a redirect there when renaming a reflected public type, a Blueprint-exposed function, or a Blueprint-exposed property.
- Work is split across the two agent-side classes asymmetrically. The Behavior Tree node does the finding and the claiming: it runs a parameterised EQS query, falls back to a radius query, then calls `MarkSlotAsClaimed` itself. The AI task takes ownership of that handle and guarantees its release, and a consumer must know it will free a claim it did not take.
- The claim cannot be leaked by a mishandled abort. Because the node creates the task through `NewBTAITask`, which sets its own `bOwnsGameplayTasks`, the Behavior Tree tears it down on any finish, aborted included, and release happens through `OnDestroy` regardless. But `OnTaskFinished` runs before that teardown, and an in-flight EQS request and a running AI task each have their own assert there, so an `AbortTask` override has to handle both states - only one is ever live at a time.
- This plugin only drives smart objects whose definition carries a `UGameplayBehaviorSmartObjectBehaviorDefinition`, but the guarantee comes from the type check at `MarkSlotAsOccupied`, not from selection: the radius fallback filters by definition class while an EQS query authored without that filter will happily claim a slot the AI task then cannot run - and because the node always sets `SetShouldReachSlotLocation(true)`, that only surfaces after the agent has walked all the way to the slot.

## Testing

No tests in this module, and no automation test in the tree references its types - `SmartObjectsTestSuite` covers `SmartObjectsModule` through a test definition type of its own. No C++ caller drives the Behavior Tree and AI task pair either; the definition type is consumed without it, and the node is reachable only from Behavior Tree assets - so the claim-ownership split and the abort path have no test coverage.

Validate a change to either of those in PIE: run a Behavior Tree containing the node against a slot whose `UGameplayBehaviorSmartObjectBehaviorDefinition` carries a `UGameplayBehaviorConfig` for a behavior that stays active, then interrupt the branch mid-behavior and watch the slot return to free in the SmartObject gameplay-debugger category, or in the output log after `log LogSmartObject Log`, where `MarkSlotAsFree` emits `Released using handle`. Interrupting during the EQS query instead exercises the other guard. Validating in a packaged build needs Development: the AI-task guard in the node's `OnTaskFinished` is a `check()` and compiles out in Test and Shipping.

## Dependencies

Both sides of the bridge are public dependencies, so linking this module propagates their include and link graph; and both required plugins are `Enabled` rather than optional, so enabling this one enables theirs - `GameplayAbilities` among them. A consumer that needs only one side of the bridge should depend on that side's module directly.

## Adding new code

- Adding behavior that a smart object should run? It is a `UGameplayBehavior` configured through `UGameplayBehaviorConfig`, in `GameplayBehaviorsModule` or a game module - not a class here.
- Adding another agent-side entry point? Extend `UAITask_UseGameplayBehaviorSmartObject` under `Public/AI/` so claim ownership and release stay in one place, rather than driving `USmartObjectSubsystem` from a new node. A consumer replacing the agent side wholesale reuses only the definition type and owns its own claim lifetime.
- Needs per-use state? Not on the definition - `MarkSlotAsOccupied` hands back a `const` pointer to shared authored data. Per-use state belongs on the AI task, or in slot data owned by `SmartObjectsModule`.
- There is no `Internal/`: the module's entire value is the public bridge, so there is no consumer-restricted surface to gate.

## See also

- `Engine/Plugins/Runtime/SmartObjects/Source/SmartObjectsModule` - the registry, slots, claiming and query surface this module plugs into.
- `Engine/Plugins/Experimental/GameplayBehaviors/Source/GameplayBehaviorsModule` - owns `UGameplayBehavior` and `UGameplayBehaviorConfig`, the behavior this module dispatches.
- `Engine/Plugins/Runtime/MassGameplay/Source/MassSmartObjects` - sibling definition type, for Mass entities rather than actors.
- `Engine/Plugins/Runtime/GameplayInteractions/Source/GameplayInteractionsModule` - sibling definition type, useful when deciding which fits an agent.
