---
name: 'GameplayTasks'
purpose: 'Owner-scoped latent tasks for gameplay code, run by a per-actor UGameplayTasksComponent that ticks them, replicates simulated ones and optionally arbitrates them by priority and resource'
status: 'production'
---

## Purpose

- This is the shared substrate under `UAbilityTask` (GameplayAbilities), `UAITask` (AIModule) and every Blueprint latent node built from a `UGameplayTask` factory. It depends on neither system. A few virtual hooks exist for ability tasks, but ability and AI semantics live in their subclasses.
- Two layers share one component. Every task gets lifecycle, owner notification and optional ticking. Only tasks with required or claimed resources (or a subclass that sets `bCaresAboutPriority`) enter the priority queue, where they can wait, be paused or be cancelled. For every other task, `Priority` has no effect.

## Usage Notes

- A task must reach a `UGameplayTasksComponent` through its owner. If it cannot, `ReadyForActivation` ends the task at once without an error. `NewTask` on an actor that neither implements `IGameplayTaskOwnerInterface` nor has the component returns null.
- The static factory creates and initializes the task. `ReadyForActivation` starts it, and the Blueprint latent node calls that only after the output pins are bound. Start work in `Activate()`, not in the factory, or delegates fire before anyone listens. Actor-spawning tasks are the exception: the node calls `BeginSpawningActor`/`FinishSpawningActor` before activation.
- Tasks are single-use. Ending a task marks it as garbage, so create a new task instead of re-running a finished one.
- Nothing in this module holds a task before `ReadyForActivation`. C++ callers that defer activation must keep a strong reference.
- Owner notifications are not strictly paired. A task that ends inside `Activate()` never sends `OnGameplayTaskActivated`. `OnGameplayTaskDeactivated` fires on pause as well as on end, so owners that track tasks from these notifications (as `UGameplayAbility` does) lose sight of paused tasks.
- `Paused` means the task ran and then lost a required resource to a task ahead of it in the queue. That is a higher-priority task, or, under the default `StartOnTop` policy, a newer task of equal priority. A task that has not run yet stays `AwaitingActivation`, and a paused task's claimed resources still block tasks below it.
- `bIsPausable` is not read anywhere. The queue pauses any blocked task whatever its value, so a task that cannot tolerate pausing must not share required resources with tasks that can get ahead of it in the queue.
- The base `ExternalCancel` just calls `EndTask`. The `RequestCancel*` policies call it on same-or-lower-priority tasks with overlapping claimed resources. Override it only to broadcast a cancel; cleanup belongs in `OnDestroy`, which every end path reaches.
- `InitTask` copies required resources into claimed ones. A resource made required after `InitTask` is therefore required but not claimed, which `UAITask` relies on for `UAIResource_Logic`. To block other tasks, add it before `InitTask` or claim it explicitly, as `UGameplayTask_ClaimResource` does.
- Resource IDs come from a 16-bit mask that is global to the process. Each concrete `UGameplayTaskResource` class takes the next auto ID when its CDO is created, and the 17th logs an error. Projects that need more classes than that give non-overlapping sets the same `ManualResourceID`.
- A task can have only one child task. Initializing a second child ends the first, and ending the parent ends the child. `UGameplayTask_TimeLimitedExecution` is the reference for wrapping a child.
- Simulated tasks (`bSimulatedTask`) replicate to everyone except the owner. On simulated proxies only ticking simulated tasks are initialized, and `Activate()` never runs. Use them only for work that lives entirely in `TickTask`, such as movement.
- The component's active flag is its tick switch and follows `GetShouldTick()`; subclasses such as the ability system component add reasons of their own. An external `Deactivate` freezes ticking tasks without pausing them, until the next task deactivates.
- Game thread only.
- `ProcessTaskEvents` stops after 16 passes and drops the remaining events with an error in the visual log. Task chains that activate or end other tasks must settle well within that.
- Gameplay ability code uses `UAbilityTask::NewAbilityTask`; `UAbilityTask::NewTask` is a `static_assert`. AI code uses `UAITask`, whose default priority and `UAIResource_Logic` handling are defined in AIModule.

## Testing

- Tests live outside this module, in `Engine/Source/Developer/AITestSuite/Private/Tests/GameplayTasksTest.cpp`, with mocks in `MockGameplayTasks.h`. They run under `System.AI.Gameplay Tasks.*` and cover lifecycle, ticking, resource overlap, priorities and multiple owners.
- Simulated-task replication, child tasks, the built-in tasks in `Tasks/` and the Blueprint latent node are not covered by automation tests. Changes to those paths need a multi-client PIE run with a simulated proxy, plus a PIE run of an ability that uses latent ability tasks.

## Dependencies

- `GameplayTasks.Build.cs` is canonical. This section is policy only.
- The consumers sit above this module: AIModule, GameplayAbilities, UnrealEd, `GameplayTasksEditor`, and several gameplay and AI plugins. It must not reference any consumer or feature plugin. Ability-specific and AI-specific behavior belongs in their subclasses.
- `GameplayTags` is not a dependency (the `Build.cs` entry is commented out) and should stay that way. Resources are identified by class, and a tag type in a public header would push the dependency onto every consumer.
- Editor-only source is limited to `UGameplayTaskResource::PostEditChangeProperty`. Blueprint node tooling belongs in `GameplayTasksEditor`, not behind `WITH_EDITOR` here.

## Adding new code

- Is it a task that any owner could use, with no ability, AI controller or prediction knowledge? Add it to `Classes/Tasks/` and `Private/Tasks/`. Otherwise it belongs in the consuming system as a `UAbilityTask` or `UAITask` subclass.
- Is it a new `UGameplayTaskResource` class? Add it in the module that arbitrates over it, as AIModule does with `AIResources.h`. Each class uses up one of the 16 process-wide IDs.
- Does it change `UGameplayTask` or `UGameplayTasksComponent` lifecycle, queue or replication behavior? Add a case to `GameplayTasksTest.cpp` and do the multi-client check in `## Testing`.
- Is it a new `UGameplayTask` bitfield? Add it to the remote-object migration packing in `UGameplayTask::Serialize`, or it is lost when the task migrates.
- Is it a new owner type? Actors with a `UGameplayTasksComponent` already work without implementing anything. Other owners implement `GetGameplayTasksComponent` and `GetGameplayTaskOwner` in C++; the interface cannot be implemented in Blueprint.
- `Classes/` and `Public/` are both public include roots, and there is no `Internal/`. UObject types live in `Classes/` and plain types in `Public/`; new headers follow the same split so a header's location keeps telling readers whether it declares reflected types.

## Deviations

- `UGameplayTasksComponent::GetLifetimeReplicatedProps` does not call `Super` and disables every inherited replicated property. Reason: `bActive` is the tick switch, and clients sometimes have to tick tasks predictively, so the server must not overwrite it.
- Public UObject headers live in `Classes/` rather than `Public/`. Reason: historical layout; moving them is churn for every consumer with no behavioral benefit.

## Performance Expectations

- `TickComponent` runs every frame on each tasks component with a ticking task, which includes ability system components and AI controllers' components. It reuses a static scratch array so the steady-state tick does not allocate; do not add per-frame heap allocations there, and keep queue passes linear in the number of tasks.

## See also

- `../../../Plugins/Runtime/GameplayAbilities/Source/GameplayAbilities/README.md` - largest consumer; choosing `UAbilityTask` or `UAbilityAsync` by lifetime.
- `../AIModule/README.md` - how gameplay-task resources bridge to the brain component, and why they do not pause path following.
- `../../Editor/GameplayTasksEditor` - `UK2Node_LatentGameplayTaskCall`, the Blueprint latent node for task factories.
