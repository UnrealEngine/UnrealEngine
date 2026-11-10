---
name: 'NavigationSystem'
purpose: 'The navigation system for NPC movement: navmesh generation, path-finding queries through ANavigationData / ARecastNavMesh, nav-relevant object tracking in the navigation octree, and dirty-area accumulation.'
status: production
status_remark: 'the registration types and the Engine-facing API live in Engine, not in this module; build flags select which tile-processing regime is compiled'
---

## Purpose

The navigation system for NPC movement. It answers "where can this agent walk, and how does it get there" by generating navmesh from the level's geometry and serving path-finding queries against it: `UNavigationSystemV1`, `ANavigationData` and its Recast implementation `ARecastNavMesh`, the navigation octree, dirty-area accumulation, and the generator that drives `../Navmesh` - everything that makes a navmesh a UE feature rather than a standalone library. Gameplay code belongs here or one layer up, never in `Navmesh`. Moving an NPC along the resulting path is not this module's job.

**`Engine` does not depend on this module, and the boundary is a delegate table, not an API.** Engine calls navigation through the `FNavigationSystem::` free functions in `Engine/Classes/AI/NavigationSystemBase.h`, and defaults most of those delegates to no-ops itself (`NavigationSystemBase.cpp`). This module overwrites them from `FDelegatesInitializer`, a function-local static in `UNavigationSystemV1`'s constructor (`NavigationSystem.cpp`), so the rebind happens when that class's CDO is built, at module init. Two consequences worth knowing: a hook nobody bound fails silently rather than loudly, so navigation not reacting to an object looks like nothing happening at all; and the bindings are `UNavigationSystemV1` statics, so they run for that class no matter which nav system subclass a world actually uses.

The currency of registration also lives in Engine, not in this module's `Public/`: `FNavigationElement`, `FNavigationElementHandle`, `FNavigationRelevantData` and `FNavigationDirtyElement` are all in `Engine/Classes/AI/Navigation/`. Path *following*, crowds, EQS and `AIController` are `AIModule`'s; `UCrowdManagerBase` here is only the abstract hook, and the concrete class is reached by the soft path `/Script/AIModule.CrowdManager` so this module never links it.

## Status

Production, but two build-flag decisions change which code exists:

- **`WITH_RECAST` is a `PublicDefinitions` entry on purpose** - `Engine` and `AIModule` public headers test it, so it has to reach every module that takes `Engine`, even though `Navmesh` itself is a private dependency here. With `bCompileRecast=0`, `ARecastNavMesh` still exists as a `UCLASS` but most of its body is compiled out and nothing rebinds `GetDefaultNavDataClassDelegate`, so Engine's fallback (`AActor::StaticClass()`) stands and a project gets no navmesh unless it supplies its own `ANavigationData` per supported agent.
- **Both tile-processing regimes are live; a default build only compiles one.** `TIME_SLICE_NAV_REGEN` is `ALLOW_TIME_SLICE_NAV_REGEN && !RECAST_ASYNC_REBUILDING` (`RecastNavMesh.h`), and the defaults (1 and 0) leave it 0, so a default build runs only `ProcessTileTasksAsyncAndGetUpdatedTiles`. Projects that set `RECAST_ASYNC_REBUILDING=0` with `ALLOW_TIME_SLICE_NAV_REGEN=1` do run the whole `SyncTimeSlicedData` / `NavRegenTimeSliceManager` branch, so keep both working. `RECAST_ASYNC_REBUILDING` in particular gates the `BatchQueryCounter` member of `ARecastNavMesh` in that same public header, so it must be set globally from `Target.cs`; a per-module define gives you two incompatible layouts.

## Usage Notes

- **One nav data instance per agent config per world, and the loser is destroyed.** A second instance claiming an agent already in `AgentToNavDataMap` gets `RegistrationFailed_AgentAlreadySupported`; outside the editor `ProcessRegistrationCandidates` then calls `Destroy()` on it, in the editor it is queued for removal (`NavigationSystem.cpp`).
- **Registration overwrites the actor's own agent config.** Matching is `FNavDataConfig::IsEquivalent`, not equality, and on a match the nav system writes the project's `SupportedAgents[i]` back over the instance (`NavData->SetConfig`). Edit agent dimensions in Project Settings; editing them on the navmesh actor silently loses them.
- **Nav-relevant objects register with `UNavigationObjectRepository`, not with the nav system.** It is a `UWorldSubsystem` in `Private/`, and the nav system replays `ForEachNavigationElement` into a fresh octree during setup, so registration works before any nav system exists and survives its re-creation. Register through `INavRelevantInterface` and the `FNavigationSystem::` helpers rather than reaching for the subsystem.
- **No lock guards the navigation octree; it is game-thread by convention only.** Worker-thread generation never reads it: `FRecastTileGenerator::PrepareGeometrySources` snapshots `TSharedRef<FNavigationRelevantData, ESPMode::ThreadSafe>` on the game thread and the worker touches only those copies. The one structure the async pathfinding task really does share is `ANavigationData::ActivePaths`, guarded by `ActivePathsLock` because paths are registered off-thread while the game thread purges them (`NavigationData.cpp`).
- **`UNavigationSystemV1` has two registration locks with nearly the same name.** `NavDataRegistration` (a `FTransactionallySafeCriticalSection`, taken in `RegisterNavData`/`UnregisterNavData`) and `NavDataRegistrationSection` (a plain `FCriticalSection`, taken around the registration *queue*) are different mutexes, declared next to each other in `NavigationSystem.h`. Check which one a call site holds before adding a third.
- **An async path request is dispatched on a later tick than the one that queued it.** `Tick` swaps out the previously finished queries and dispatches those, then hands the new batch to a background task, so results arrive on the following tick at the earliest - and never at all in a world whose nav system does not tick.
- **With editor auto-update off, dirty areas are dropped rather than queued.** `bCanAccumulateDirtyAreas` goes false in editor run modes when auto-update is disabled, making `AddArea` a no-op; `HadDirtyAreasReportedWhileAccumulationLocked()` exists only to put that on screen. Re-enabling runs a full `RebuildAll`, not a replay of what was missed.

## Testing

- Coverage lives in `Engine/Source/Developer/NavigationTestSuite`, force-loaded from `StartupModule` under `WITH_UNREAL_DEVELOPER_TOOLS`. Its `System.Navigation.NavMesh.*` tests build a real navmesh in a temporary world (`NavMeshTestWorld`); the `Agent`/`Area`/`Filter`/`Path`/`Query` tiers are worldless.
- Content-driven coverage is `Project.Functional Tests.Tests.AI.*` in EngineTest.
- **Run both with `Group:AI`.** `Group:System` explicitly excludes `.Navigation.`, and there is no `Group:Navigation` (`EngineTest/Config/DefaultEngine.ini`).
- **Do not add tests in this module** - there is no harness here. New coverage goes in NavigationTestSuite.
- `ANavigationTestingActor` is an editor authoring tool - place two, see the path between them - and has no automation call sites despite being public.

## Dependencies

- `Engine` is public and the direction is one-way: Engine must never link this module. A new engine-side entry point means a new delegate in `NavigationSystemBase.h`, bound here.
- `Navmesh` is private and gated on `bCompileRecast`; `WITH_RECAST` is public anyway (see *Status*).
- `AIModule` must stay downstream. The crowd manager is deliberately reached by soft class path rather than by a link, so nothing here may include it.
- `TargetPlatform` is include-path-only. `DerivedDataCache` is include-path-only except in targets with editor-only data, which link it because `UNavCollision` fetches cooked nav collision from `UE::DerivedData::GetCache()` (`NavCollision.cpp`) when the target can load uncooked data.
- Most consumers take this module as a *public* dependency, and for `AIModule` that is genuinely required: `ARecastNavMesh` and `FNavigationPath` both appear in its public headers. Others take it publicly without naming a navigation type in any public header of their own, so check whether yours actually needs it before copying the pattern - unlike `Navmesh`, where private is always the right answer.

## Adding new code

- **Adding a nav-relevant object?** Implement `INavRelevantInterface` and let `FNavigationElement::CreateFromNavRelevantInterface` snapshot it. The `UObject`-keyed registration APIs are `UE_DEPRECATED(5.5)` in favour of `FNavigationElement` / `FNavigationElementHandle`, which also cover one `UObject` owning several sub-elements.
- **Minting a nav link id? Pick the right overload - the short one is not deterministic.** Argless `FNavLinkId::GenerateUniqueId()` hashes a fresh `FGuid::NewGuid()`, so an id that gets saved or cooked has to come from the two-step path `UNavLinkCustomComponent` uses instead: `FNavLinkAuxiliaryId::GenerateUniqueAuxiliaryId(PathName)`, then `FNavLinkId::GenerateUniqueId(AuxiliaryId, Owner->GetActorInstanceGuid())` (`NavLinkCustomComponent.cpp`). The argless `GenerateUniqueAuxiliaryId()` is `UE_DEPRECATED(5.4)` for the same reason.
- Never construct an `FNavLinkId` by hand. Both generators OR in `NavLinkIdBitMask` (bit 63), and a cleared top bit means "legacy incremental id" (`IsLegacyId()`), which collides with saved data.
- **Adding an engine-side hook?** Declare the delegate on `UNavigationSystemBase` in Engine and bind it in `FDelegatesInitializer`. Anything else ends in Engine linking this module.
- **Writing a nav filter, area cost function or path-observer callback? Do not issue a nav query from it.** Game-thread queries all share the `mutable SharedNavQuery` that `INITIALIZE_NAVQUERY` re-`init()`s per call (`PImplRecastNavMesh.cpp`); off-thread callers get a stack-local. Nothing in the module nests queries today, and nothing stops you from being the first.
- **Touching the generator?** Keep both `RECAST_ASYNC_REBUILDING` branches compiling and correct (see *Status*), and remember the tick order `../Navmesh` depends on: `TickAsyncBuild` (game-thread `addTile`/`removeTile`) runs before `TriggerAsyncQueries` in the same `Tick`.
- **Adding an `ANavigationData` subclass?** Register it as the nav data class on a `SupportedAgents` entry in Project Settings and let the nav system spawn it via `CreateNavigationDataInstanceInLevel`. Hand-placed duplicates are rejected and destroyed.
- Editor-only code is gated with `WITH_EDITOR` in place, and `Build.cs` pulls `EditorFramework` and `SourceControl` for it. There is no sibling editor module to move it to.

## Deviations

- `AAbstractNavData` is spawned automatically as an `RF_Transient` actor during setup (`UpdateAbstractNavData`) and registered by a special case that keeps it out of `NavDataSet`. Reason: agents with no real nav data still need a non-null `ANavigationData` to path-follow against. Nobody opts in, so its presence in a world is not a misconfiguration.
- `GeometryCollectionEngine` is a public dependency used only from `Private/NavModifierComponent.cpp`, where a `UGeometryCollectionComponent`'s root proxy mesh contributes nav modifier bounds. Reason: not established. The cost is that every consumer links it transitively; it looks narrowable to private. (`Chaos` is also listed publicly, but that entry is redundant rather than wrong - `SetupModulePhysicsSupport` adds it publicly anyway, and `Public/NavMesh/RecastGeometryExport.h` does use `Chaos::` types in its API.)
- `Public/NavMesh/RecastInternalDebugData.cpp` is the module's only `.cpp` outside `Private/`. Reason: not established - nothing outside the module includes it. Treat it as misplaced rather than as a pattern to copy.

## Performance Expectations

- Generation is the cost centre and belongs on worker threads. `MaxTileGeneratorTasks` is `min(2 x worker threads, MaxSimultaneousTileGenerationJobsCount)` (`RecastNavMeshGenerator.cpp`); the budgets and time-slicing knobs are here, not in `Navmesh`.
- **`bDoFullyAsyncNavDataGathering` moves geometry gathering off the game thread but drops the generator to a single concurrent tile task** - `FRecastNavMeshGenerator::TickAsyncBuild` calls that "a temp solution ... due to missing safety features". It is a usable trade, not a free one; measure before enabling it.
- Dirty-area accumulation sits on the move path of every registered element and flushes at `DirtyAreasUpdateFreq` (60 Hz default). Treat `FNavigationDirtyAreasController::AddArea` as allocation-free. Before adding instrumentation to diagnose over-dirtying, check the `DirtyArea*` warning thresholds on `UNavigationSystemV1` and the `NavTasks` CSV category - both already exist and default to off.

## See also

- `../Navmesh` - the Recast/Detour fork this module drives, and the owner of the link build flags. Its README covers the pathfinding algorithms and the fork's rules.
- `../../Runtime/Engine/Classes/AI/NavigationSystemBase.h` - the delegate table that is the real Engine-to-navigation boundary.
- `../../Runtime/Engine/Classes/AI/Navigation/NavigationElement.h` - `FNavigationElement` and `FNavigationElementHandle`, the registration currency.
- `../AIModule/Classes/Navigation/CrowdManager.h` - `UCrowdManager`, the only concrete `UCrowdManagerBase`.
- `../../Developer/NavigationTestSuite` - the automation tests for this module.
- `DevDocs/How To Optimize Navmesh Generation.md` - which generation parameters drive build cost, and the `bInitialBuildingLocked` / `ReleaseInitialBuildingLock()` batching pattern.
