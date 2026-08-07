---
name: AIModule
purpose: 'Runtime AI framework: Behavior Trees and Blackboard, Environment Query System, AI Perception, path following, and the AAIController/UAISystem foundations for AI-controlled pawns.'
status: production
---

## Status

Features in AIModule are not being actively developed, but are supported on a per-case basis.

Pawn sensing is deprecated as a whole surface: `UPawnSensingComponent` is `UE_DEPRECATED_FORGAME(5.5)` in favour of `UAIPerceptionComponent`, the supported listener surface for new work.

## Usage Notes

- EQS "async" means time-sliced, not threaded. `UEnvQueryManager::RunQuery` only enqueues; the manager's `Tick` spreads each query's tests across frames under one per-frame budget. Nothing in this module runs a generator or test off the game thread; a node opting in through `IsCurrentlyRunningAsync` is deferred whole to the next frame rather than time-sliced. `RunInstantQuery` bypasses the budget and runs to completion in-frame; its own declaration restricts it to tests and to callers who know exactly what they are doing.
- The testing budget, breadth-vs-depth stepping, and query-count warning are declared `UPROPERTY(config)` twice - on `UEnvQueryManager` itself, which is what the ini binds, and on `FEnvQueryManagerConfig`, which reaches the manager only through an explicit `Configure()` call. The two sets of initialisers differ, so read the effective values from config rather than from either set of literals.
- `UAISubsystem` is a `UObject` + `FTickableGameObject`, not a `UWorldSubsystem`; instances are outered to the per-world `UAISystem` rather than registered as subsystems.
- Path following lives on the controller rather than the pawn, and is optional: `AAIController` creates it through `CreateOptionalDefaultSubobject`, so it can legitimately be absent and every access needs the null guard `AAIController` itself uses.
- Two arbitration paths sit over movement and do not talk to each other. `UPathFollowingComponent` implements `IAIResourceInterface`, and `RequestMove` refuses outright while that lock is held - animation and script take it at `EAIRequestPriority::HardScript` through `UAIBlueprintHelperLibrary`. Separately, `UAITask_MoveTo` claims the `UAIResource_Movement` gameplay-task resource, which only orders competing tasks: `AAIController::OnGameplayTaskResourcesClaimed` bridges `UAIResource_Logic` to `BrainComponent` and has no movement branch, so claiming the movement resource does not pause path following.
- Perception is opt-in at both ends. A sense is only instantiated once something registers a listener or a source for it - `RegisterSenseClass` assigns its `FAISenseID` at runtime - and an actor is only perceivable if it is a registered stimuli source for that sense, through `UAIPerceptionStimuliSourceComponent` or `RegisterPerceptionStimuliSource`, unless the sense sets `bAutoRegisterAllPawnsAsSources`, as sight does - every pawn is a sight source for free, so the unregistered-source diagnosis applies to senses that do not set it, and to non-pawn targets.
- Projects replace the perception system, hot-spot manager, or EQS manager by pointing `UAISystem`'s `globalconfig` `FSoftClassPath` class-name properties at a subclass, which is loaded once in `PostInitProperties`. This is the supported extension point; there is no runtime registration API for these managers.
- Consumers that only need path queries should depend on `NavigationSystem` directly; this module adds the controller and decision layers over it.

## Testing

- This module carries no test code. Coverage lives in `Engine/Source/Developer/AITestSuite` as UE Automation cases (not Catch2/LLT) registered under `System.AI.*`; run them from the editor Automation window or with an automation filter on that prefix. The `Tests/` directories under `EnvironmentQuery/` hold EQS test *nodes*, not tests of this module.
- Coverage is almost entirely Behavior Trees, plus resource locking and gameplay-task arbitration under `System.AI.Resource ID.*` and `System.AI.Gameplay Tasks.*`. The query engine, the blackboard, AI Perception and path following are effectively untested, so changes there have to be validated against a game or by hand.

## Adding new code

- Adding a Behavior Tree node? Node objects are shared by every user of a tree, so per-instance state belongs in the node's memory block (`GetInstanceMemorySize` / `InitializeMemory` / `CastInstanceNodeMemory`), never in members. Set `bCreateNodeInstance` only when you genuinely need a per-instance object, as Blueprint-implemented nodes do.
- Adding a manager-like object? Derive from `UAISubsystem` for the `FTickableGameObject` wiring and the cached `UAISystem` back-pointer; the plain-`UObject` managers in this module get the same outer but no tick, and are not a precedent unless the manager genuinely has no per-frame work. Name it per the postfix rule in `AICodingStandard.md`, which hinges on this module's classes not being `UWorldSubsystem`s - so a `Manager` postfix, and `UAISubsystem`'s own name is the exception rather than the pattern. If projects need to swap it, it also needs an `FSoftClassPath` entry on `UAISystem`.
- Adding an EQS test or generator? It must tolerate being suspended and resumed on a later frame, and must honour its `EEnvTestPurpose` (filter, score, or both) rather than assuming it scores. Work that genuinely cannot be resumed belongs behind `IsCurrentlyRunningAsync`, which defers the whole query instead of slicing it; a generator must also set `bCanRunAsync`. Composite generators do not accept async members: `UEnvQueryGenerator_Composite` `checkf`s on any child with `bCanRunAsync` set when the EQS asset editor rebuilds the graph - skipped if the composite sets `bAllowDifferentItemTypes` - and separately `ensureMsgf`s mid-query on any child that reports `IsCurrentlyRunningAsync()`.
- Adding a path-following strategy? Extend `UPathFollowingComponent`. `UCrowdFollowingComponent` is itself a subclass of it that adds the `ICrowdAgentInterface` role, so extend that one only when the agent must be driven by the crowd manager. Either way you install it by name from a controller constructor - `ObjectInitializer.SetDefaultSubobjectClass<T>(TEXT("PathFollowingComponent"))`, as `ADetourCrowdAIController` does - not by registering the class anywhere.
- Adding a perception sense? Subclass `UAISense` with a paired `UAISenseConfig` so listeners can configure it, and pick an `EAISenseNotifyType`. It does not have to live here: the `FAISenseID` is assigned at registration, so a game module - or a Blueprint, via `UAISense_Blueprint` - can add one.
- Adding a public reflected header? Put it in `Classes/` - see Deviations. The reflected headers under `Public/` (`IndexedHandle.h`, `SequentialID.h`) are not a precedent. There is no `Internal/` surface in this module.

## Deviations

- Reflected gameplay headers live in `Classes/` rather than `Public/`, which holds unreflected utility headers and the Gameplay Debugger categories. Reason (historical): the layout predates the `Public`/`Private` convention. Both directories are public API, so the split carries no visibility meaning.
- `EAIFocusPriority` is a namespace of `inline const uint8` values with a `typedef uint8 Type` rather than an `enum class`. Reason (per the in-file note): games extend the priority set with their own values, which an enum would prevent.

## Performance Expectations

- Behavior Tree execution is event-driven by design: re-evaluate a branch through blackboard observers or `RequestBranchEvaluation` rather than by polling. Making a node tick buys back the per-frame cost the design exists to avoid, so opt into it deliberately.
- An expensive or non-resumable EQS step delays every other query in flight; cost belongs per-step.
- Perception pacing is each sense's own responsibility: `UAISense` carries no budget, and a sense throttles itself through the interval it returns from `Update()`. `UAISense_Sight` is the pattern to copy for anything expensive - it caps traces and wall-clock per tick and prioritises queries by age and distance, all from `config` - and a new sense that queries the world on every update inherits none of that protection.

## See also

- `AICodingStandard.md` - AI team's coding-standard extension, in this directory.
- `Engine/Source/Editor/BehaviorTreeEditor` and `Engine/Source/Editor/AIGraph` - BT graph tooling; editor-visible BT changes usually land there, not here.
- `Engine/Plugins/AI/EnvironmentQueryEditor` - EQS graph tooling, shipped as a plugin.
- `Engine/Plugins/AI/MassAI` - sibling AI domain, driving Mass entities from StateTree instead of actor-based Behavior Trees.
- `Engine/Plugins/Runtime/MassGameplay/Source/MassEQS` - dispatches EQS generators and tests as async Mass requests, exercising the `IsCurrentlyRunningAsync` hook.
