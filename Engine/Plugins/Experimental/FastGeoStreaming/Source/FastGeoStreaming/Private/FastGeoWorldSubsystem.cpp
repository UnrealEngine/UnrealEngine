// Copyright Epic Games, Inc. All Rights Reserved.

#include "FastGeoWorldSubsystem.h"
#include "FastGeoContainer.h"
#include "FastGeoLog.h"
#include "FastGeoPrimitiveComponent.h"
#include "FastGeoStreamingModule.h"
#include "FastGeoSurrogateActor.h"
#include "Physics/Experimental/PhysScene_Chaos.h"
#include "Streaming/LevelStreamingDelegates.h"
#include "ComponentReregisterContext.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "Engine/Level.h"
#include "Engine/LevelStreaming.h"
#include "WorldPartition/HLOD/HLODRuntimeSubsystem.h"
#include "WorldPartition/WorldPartitionRuntimeCell.h"
#include "GameFramework/ActorPrimitiveColorHandler.h"
#include "Engine/GameViewportClient.h"
#include "ProfilingDebugging/CsvProfiler.h"
#include "Streaming/SimpleStreamableAssetManager.h"

#define LOCTEXT_NAMESPACE "FastGeoWorldSubsystem"

static FName NAME_FastGeoColorHandler(TEXT("FastGeo"));
bool UFastGeoWorldSubsystem::bEnableDebugView = false;

#if WITH_EDITOR
UFastGeoWorldSubsystem::FOnComponentsPreRecreate UFastGeoWorldSubsystem::ComponentsPreRecreateEvent;
#endif

namespace FastGeo
{
	static float GAsyncRenderStateTaskTimeBudgetMS = 0.0f;
	static FAutoConsoleVariableRef CVarAsyncRenderStateTaskTimeBudgetMS(
		TEXT("FastGeo.AsyncRenderStateTask.TimeBudgetMS"),
		GAsyncRenderStateTaskTimeBudgetMS,
		TEXT("Maximum time budget in milliseconds for the async render state tasks (0 = no time limit)"),
		ECVF_Default);

	static int32 GAsyncRenderStateTaskMaxNumComponentsToProcess = 0;
	static FAutoConsoleVariableRef CVarAsyncRenderStateTaskMaxNumComponentsToProcess(
		TEXT("FastGeo.AsyncRenderStateTask.MaxNumComponentsToProcess"),
		GAsyncRenderStateTaskMaxNumComponentsToProcess,
		TEXT("Maximum number of components to process (0 = no component limit)"),
		ECVF_Default);

	static bool GAllowSurrogateComponents = true;
	static FAutoConsoleVariableRef CVarAllowSurrogateComponents(
		TEXT("FastGeo.AllowSurrogateComponents"),
		GAllowSurrogateComponents,
		TEXT("Allows the use of generated FastGeo surrogate components.\n")
		TEXT("Must be set at startup; cannot be changed during runtime.\n")
		TEXT("Requires data transformed with 'bGenerateSurrogateComponents' enabled."),
		ECVF_ReadOnly);

#if !UE_BUILD_SHIPPING
	static bool GShowFastGeo = true;
	FAutoConsoleCommand GShowFastGeoCommand(
		TEXT("FastGeo.Show"),
		TEXT("Turn on/off rendering of FastGeo."),
		FConsoleCommandWithArgsDelegate::CreateLambda([](const TArray<FString>& Args)
		{
			GShowFastGeo = (Args.Num() != 1) || (Args[0] != TEXT("0"));
			for (TObjectIterator<UFastGeoContainer> It(RF_ClassDefaultObject, true, EInternalObjectFlags::Garbage); It; ++It)
			{
				UFastGeoContainer* FastGeo = *It;
				if (FastGeo->GetWorld())
				{
					FastGeo->ForEachComponentCluster([](FFastGeoComponentCluster& ComponentCluster)
					{
						ComponentCluster.UpdateVisibility();
					});
				}
			}
		})
	);
#endif

}

CSV_DEFINE_CATEGORY(FastGeo, true);

bool UFastGeoWorldSubsystem::IsEnableDebugView()
{
	return bEnableDebugView;
}

#if !UE_BUILD_SHIPPING
bool UFastGeoWorldSubsystem::IsFastGeoVisible()
{
	return FastGeo::GShowFastGeo;
}
#endif

bool UFastGeoWorldSubsystem::ShouldAllowSurrogateComponents()
{
	return FastGeo::GAllowSurrogateComponents;
}

UFastGeoWorldSubsystem::UFastGeoWorldSubsystem()
{
	if (!FFastGeoStreamingModule::IsFastGeoEnabled())
	{
		return;
	}

#if ENABLE_ACTOR_PRIMITIVE_COLOR_HANDLER

	auto UpdatePrimitivesColor = []()
	{
		for (TObjectIterator<UFastGeoContainer> It(RF_ClassDefaultObject, true, EInternalObjectFlags::Garbage); It; ++It)
		{
			UFastGeoContainer* FastGeo = *It;
			UWorld* World = FastGeo->GetWorld();
			if (World && World->IsGameWorld())
			{
				FastGeo->ForEachComponentCluster([](const FFastGeoComponentCluster& ComponentCluster)
				{
					ComponentCluster.ForEachComponent<FFastGeoPrimitiveComponent>([](const FFastGeoPrimitiveComponent& Component)
					{
						if (FPrimitiveSceneProxy* SceneProxy = Component.GetSceneProxy())
						{
							SceneProxy->SetPrimitiveColor_GameThread(Component.GetDebugColor());
						}
					});
				});
			}
		}
	};

	if (HasAnyFlags(RF_ClassDefaultObject) && ExactCast<UFastGeoWorldSubsystem>(this))
	{
		FActorPrimitiveColorHandler::FPrimitiveColorHandler FastGeoColorHandler;
		FastGeoColorHandler.HandlerName = NAME_FastGeoColorHandler;
		FastGeoColorHandler.HandlerText = LOCTEXT("FastGeo", "FastGeo");
		FastGeoColorHandler.HandlerToolTipText = LOCTEXT("FastGeoColor_ToopTip", "Colorize FastGeo primitives: FastGeo [Blue], Non-FastGeo [Red]");
		FastGeoColorHandler.bAvailalbleInEditor = false;
		FastGeoColorHandler.GetColorFunc = [](const UPrimitiveComponent* InPrimitiveComponent)
		{
			return FLinearColor::Red;
		};
		FastGeoColorHandler.ActivateFunc = [&UpdatePrimitivesColor]()
		{
			bEnableDebugView = true;
			UpdatePrimitivesColor();
		};
		FastGeoColorHandler.DeactivateFunc = [&UpdatePrimitivesColor]()
		{
			bEnableDebugView = false;
			UpdatePrimitivesColor();
		};
		FActorPrimitiveColorHandler::Get().RegisterPrimitiveColorHandler(FastGeoColorHandler);
	}
#endif
}

UFastGeoWorldSubsystem::~UFastGeoWorldSubsystem()
{
	if (!FFastGeoStreamingModule::IsFastGeoEnabled())
	{
		return;
	}

#if ENABLE_ACTOR_PRIMITIVE_COLOR_HANDLER
	if (HasAnyFlags(RF_ClassDefaultObject) && ExactCast<UFastGeoWorldSubsystem>(this))
	{
		FActorPrimitiveColorHandler::Get().UnregisterPrimitiveColorHandler(NAME_FastGeoColorHandler);
	}
#endif
}

bool UFastGeoWorldSubsystem::DoesSupportWorldType(const EWorldType::Type WorldType) const
{
	return FFastGeoStreamingModule::IsFastGeoEnabled() && Super::DoesSupportWorldType(WorldType);
}

void UFastGeoWorldSubsystem::PostInitialize()
{
	Super::PostInitialize();

	UWorld* World = GetWorld();

	FWorldDelegates::OnWorldCleanup.AddUObject(this, &UFastGeoWorldSubsystem::OnWorldCleanup);
	FGlobalComponentReregisterContext::OnGlobalComponentReregisterContextCreated().AddUObject(this, &UFastGeoWorldSubsystem::OnGlobalComponentReregisterContextCreated);
	FGlobalComponentReregisterContext::OnGlobalComponentReregisterContextDestroyed().AddUObject(this, &UFastGeoWorldSubsystem::OnGlobalComponentReregisterContextDestroyed);
#if WITH_EDITOR
	FWorldDelegates::OnPreRecreateScene.AddUObject(this, &UFastGeoWorldSubsystem::OnPreRecreateScene);
#endif

	// Register streaming delegates for all game worlds, not just partitioned ones.
	// A non-partitioned world can host Level Instances referencing partitioned maps
	// with FastGeo content. The streaming cells load into the outer world's level list.
	if (World->IsGameWorld())
	{
		World->OnAllLevelsChanged().AddUObject(this, &UFastGeoWorldSubsystem::OnUpdateLevelStreaming);
		World->OnAddLevelToWorldExtension().AddUObject(this, &UFastGeoWorldSubsystem::OnAddLevelToWorldExtension);
		World->OnRemoveLevelFromWorldExtension().AddUObject(this, &UFastGeoWorldSubsystem::OnRemoveLevelFromWorldExtension);
		FWorldDelegates::LevelComponentsUpdated.AddUObject(this, &UFastGeoWorldSubsystem::OnLevelComponentsUpdated);
		FWorldDelegates::LevelComponentsCleared.AddUObject(this, &UFastGeoWorldSubsystem::OnLevelComponentsCleared);
#if DO_CHECK
		FWorldDelegates::LevelAddedToWorld.AddUObject(this, &UFastGeoWorldSubsystem::OnLevelAddedToWorld);
		FWorldDelegates::LevelRemovedFromWorld.AddUObject(this, &UFastGeoWorldSubsystem::OnLevelRemovedFromWorld);
#endif
		Handle_OnLevelStreamingStateChanged = FLevelStreamingDelegates::OnLevelStreamingStateChanged.AddUObject(this, &UFastGeoWorldSubsystem::OnLevelStreamingStateChanged);
		Handle_OnLevelBeginAddToWorld = FLevelStreamingDelegates::OnLevelBeginMakingVisible.AddUObject(this, &UFastGeoWorldSubsystem::OnLevelStartedAddToWorld);
		Handle_OnLevelBeginRemoveFromWorld = FLevelStreamingDelegates::OnLevelBeginMakingInvisible.AddUObject(this, &UFastGeoWorldSubsystem::OnLevelStartedRemoveFromWorld);

		if (UWorldPartitionHLODRuntimeSubsystem* HLODSubsystem = World->GetSubsystem<UWorldPartitionHLODRuntimeSubsystem>())
		{
			Handle_OnForEachHLODObjectInCell = HLODSubsystem->GetForEachHLODObjectInCellEvent().AddUObject(this, &UFastGeoWorldSubsystem::ForEachHLODObjectInCell);
		}
	}
}

void UFastGeoWorldSubsystem::Deinitialize()
{
	UWorld* World = GetWorld();

	FWorldDelegates::OnWorldCleanup.RemoveAll(this);
	FGlobalComponentReregisterContext::OnGlobalComponentReregisterContextCreated().RemoveAll(this);
	FGlobalComponentReregisterContext::OnGlobalComponentReregisterContextDestroyed().RemoveAll(this);
#if WITH_EDITOR
	FWorldDelegates::OnPreRecreateScene.RemoveAll(this);
#endif

	if (World->IsGameWorld())
	{
		World->OnAllLevelsChanged().RemoveAll(this);
		World->OnAddLevelToWorldExtension().RemoveAll(this);
		World->OnRemoveLevelFromWorldExtension().RemoveAll(this);
		FWorldDelegates::LevelComponentsUpdated.RemoveAll(this);
		FWorldDelegates::LevelComponentsCleared.RemoveAll(this);
#if DO_CHECK
		FWorldDelegates::LevelAddedToWorld.RemoveAll(this);
		FWorldDelegates::LevelRemovedFromWorld.RemoveAll(this);
#endif
		FLevelStreamingDelegates::OnLevelStreamingStateChanged.Remove(Handle_OnLevelStreamingStateChanged);
		FLevelStreamingDelegates::OnLevelBeginMakingVisible.Remove(Handle_OnLevelBeginAddToWorld);
		FLevelStreamingDelegates::OnLevelBeginMakingInvisible.Remove(Handle_OnLevelBeginRemoveFromWorld);
		Handle_OnLevelStreamingStateChanged.Reset();
		Handle_OnLevelBeginAddToWorld.Reset();
		Handle_OnLevelBeginRemoveFromWorld.Reset();

		if (Handle_OnForEachHLODObjectInCell.IsValid())
		{
			if (UWorldPartitionHLODRuntimeSubsystem* HLODSubsystem = World->GetSubsystem<UWorldPartitionHLODRuntimeSubsystem>())
			{
				HLODSubsystem->GetForEachHLODObjectInCellEvent().Remove(Handle_OnForEachHLODObjectInCell);
			}
			Handle_OnForEachHLODObjectInCell.Reset();
		}
	}

	Super::Deinitialize();
}

void UFastGeoWorldSubsystem::OnLevelStreamingStateChanged(UWorld* World, const ULevelStreaming* StreamingLevel, ULevel* LevelIfLoaded, ELevelStreamingState PrevState, ELevelStreamingState NewState)
{
	if (World != GetWorld())
	{
		return;
	}

	if (LevelIfLoaded && LevelIfLoaded->GetWorld() && ((NewState == ELevelStreamingState::LoadedNotVisible) || (NewState == ELevelStreamingState::LoadedVisible)))
	{
		if (UFastGeoContainer* FastGeo = LevelIfLoaded->GetAssetUserData<UFastGeoContainer>())
		{
			FastGeo->PrecachePSOs();
		}
	}
}

void UFastGeoWorldSubsystem::OnLevelStartedAddToWorld(UWorld* World, const ULevelStreaming* StreamingLevel, ULevel* Level)
{
	if (World != GetWorld())
	{
		return;
	}

	if (UFastGeoContainer* FastGeo = Level->GetAssetUserData<UFastGeoContainer>())
	{
		// Registration is handled by surrogate actor
		if (!FastGeo->IsUsingSurrogateComponents())
		{
			TRACE_CPUPROFILER_EVENT_SCOPE(UFastGeoWorldSubsystem::OnLevelStartedAddToWorld);

			FastGeo->Register();
		}
	}
}

void UFastGeoWorldSubsystem::OnLevelStartedRemoveFromWorld(UWorld* World, const ULevelStreaming* StreamingLevel, ULevel* Level)
{
	if (World != GetWorld())
	{
		return;
	}

	if (UFastGeoContainer* FastGeo = Level->GetAssetUserData<UFastGeoContainer>())
	{
		// Unregistration is handled by surrogate actor
		if (!FastGeo->IsUsingSurrogateComponents())
		{
			TRACE_CPUPROFILER_EVENT_SCOPE(UFastGeoWorldSubsystem::OnLevelStartedRemoveFromWorld);

			FastGeo->Unregister();
		}
	}
}

void UFastGeoWorldSubsystem::OnWorldCleanup(UWorld* World, bool bSessionEnded, bool bCleanupResources)
{
	if (World == GetWorld())
	{
		DrainPendingRuntimeContainers();
	}
}

void UFastGeoWorldSubsystem::DrainPendingRuntimeContainers()
{
	check(IsInGameThread());

	static constexpr bool bWaitForCompletion = true;

	// Force-complete registering containers, then unregister them.
	// Note: Unregister() is safe to call even if an OnRegistered callback already called
	// DestroyRuntime -> Unregister; the state machine handles redundant calls as no-ops.
	while (!PendingRuntimeRegisterContainers.IsEmpty())
	{
		TSet<TObjectPtr<UFastGeoContainer>> Containers = MoveTemp(PendingRuntimeRegisterContainers);
		for (const TObjectPtr<UFastGeoContainer>& Container : Containers)
		{
			if (IsValid(Container))
			{
				Container->Tick(bWaitForCompletion);
				Container->Unregister();
				Container->Tick(bWaitForCompletion);
				check(Container->IsFullyUnregistered());
			}
		}
	}

	// Force-complete destroying containers.
	while (!PendingRuntimeDestroyContainers.IsEmpty())
	{
		TSet<TObjectPtr<UFastGeoContainer>> Containers = MoveTemp(PendingRuntimeDestroyContainers);
		for (const TObjectPtr<UFastGeoContainer>& Container : Containers)
		{
			if (IsValid(Container))
			{
				Container->Tick(bWaitForCompletion);
				check(Container->IsFullyUnregistered());
			}
		}
	}

	check(PendingRuntimeRegisterContainers.IsEmpty());
	check(PendingRuntimeDestroyContainers.IsEmpty());
}

void UFastGeoWorldSubsystem::OnGlobalComponentReregisterContextCreated()
{
	check(ReregisteringFastGeoContainers.IsEmpty());

	WaitForAllPendingWorkCompletion();

	TGuardValue<bool> GuardWaitingForCompletion(bWaitingForCompletion, true);
	TGuardValue<bool> GuardIsReregistering(bIsReregistering, true);
	UWorld* World = GetWorld();
	for (TObjectIterator<UFastGeoContainer> It(RF_ClassDefaultObject, true, EInternalObjectFlags::Garbage); It; ++It)
	{
		UFastGeoContainer* FastGeo = *It;
		if ((FastGeo->GetWorld() == World) && FastGeo->IsRegistered())
		{
			FastGeo->Unregister();
			ReregisteringFastGeoContainers.Add(FastGeo);
		}
	}

	WaitForAllPendingWorkCompletion();
}

void UFastGeoWorldSubsystem::OnGlobalComponentReregisterContextDestroyed()
{
	WaitForAllPendingWorkCompletion();

	TGuardValue<bool> GuardWaitingForCompletion(bWaitingForCompletion, true);
	TGuardValue<bool> GuardIsReregistering(bIsReregistering, true);
	for (const TWeakObjectPtr<UFastGeoContainer>& WeakFastGeo : ReregisteringFastGeoContainers)
	{
		UFastGeoContainer* FastGeo = WeakFastGeo.Get();
		if (FastGeo && !FastGeo->IsRegistered())
		{
			FastGeo->Register();
		}
	}

	WaitForAllPendingWorkCompletion();

	ReregisteringFastGeoContainers.Empty();
}

#if WITH_EDITOR
void UFastGeoWorldSubsystem::OnPreRecreateScene(UWorld* World)
{
	if (World == GetWorld())
	{
		// Ensure all FastGeo work (sync + async) is fully drained before the scene is recreated.
		// In sync mode, render state work is advanced via UFastGeoContainer::Tick(),
		// not through the async job queue, so ProcessAsyncRenderStateJobs() alone is insufficient.
		// This guarantees no FastGeo render/physics jobs still reference the old scene.
		WaitForAllPendingWorkCompletion();
		check(!AsyncRenderStateJobQueue.IsValid() || AsyncRenderStateJobQueue->IsCompleted());

		// All callers of RecreateScene() are preceded by FGlobalComponentReregisterContext,
		// which unregisters all containers (resetting their AsyncContext). Validate this assumption.
#if DO_CHECK
		for (TObjectIterator<UFastGeoContainer> It(RF_ClassDefaultObject, true, EInternalObjectFlags::Garbage); It; ++It)
		{
			ensureMsgf((*It)->GetWorld() != World || !(*It)->AsyncContext.IsInitialized(), TEXT("Container %s still has initialized AsyncContext in OnPreRecreateScene"), *GetNameSafe(*It));
		}
#endif
	}
}
#endif // WITH_EDITOR

void UFastGeoWorldSubsystem::OnLevelComponentsUpdated(UWorld* World, ULevel* Level)
{
	if (World != GetWorld())
	{
		return;
	}

	if (UFastGeoContainer* FastGeo = Level->GetAssetUserData<UFastGeoContainer>())
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(UFastGeoWorldSubsystem::OnLevelComponentsUpdated);

		FastGeo->Register();

		static constexpr bool bWaitForCompletion = true;
		FastGeo->Tick(bWaitForCompletion);
	}
}

void UFastGeoWorldSubsystem::OnLevelComponentsCleared(UWorld* World, ULevel* Level)
{
	if (World != GetWorld())
	{
		return;
	}

	if (UFastGeoContainer* FastGeo = Level->GetAssetUserData<UFastGeoContainer>())
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(UFastGeoWorldSubsystem::OnLevelComponentsCleared);

		if (World->IsBeingCleanedUp())
		{
			FastGeo->Unregister();

			static constexpr bool bWaitForCompletion = true;
			FastGeo->Tick(bWaitForCompletion);
		}
		else
		{
			check(FastGeo->IsFullyUnregistered());
		}
	}
}

void UFastGeoWorldSubsystem::OnAddLevelToWorldExtension(ULevel* InLevel, const bool bInWaitForCompletion, bool& bOutHasCompleted)
{
	TGuardValue<bool> GuardValue(bWaitingForCompletion, bInWaitForCompletion);

	if (UFastGeoContainer* FastGeo = InLevel->GetAssetUserData<UFastGeoContainer>())
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(UFastGeoWorldSubsystem::OnAddLevelToWorldExtension);

		if (FastGeo->HasAnyPendingCreateTasks())
		{
			FastGeo->Tick(bInWaitForCompletion);
		}

		if (FastGeo->HasAnyPendingCreateTasks())
		{
			bOutHasCompleted = false;
		}
	}
}

void UFastGeoWorldSubsystem::OnRemoveLevelFromWorldExtension(ULevel* InLevel, const bool bInWaitForCompletion, bool& bOutHasCompleted)
{
	TGuardValue<bool> GuardValue(bWaitingForCompletion, bInWaitForCompletion);

	if (UFastGeoContainer* FastGeo = InLevel->GetAssetUserData<UFastGeoContainer>())
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(UFastGeoWorldSubsystem::OnRemoveLevelFromWorldExtension);

		if (FastGeo->HasAnyPendingDestroyTasks())
		{
			FastGeo->Tick(bInWaitForCompletion);
		}

		if (FastGeo->HasAnyPendingDestroyTasks())
		{
			bOutHasCompleted = false;
		}
	}
}

void UFastGeoWorldSubsystem::OnUpdateLevelStreaming()
{
	if (GetWorld()->GetShouldForceUnloadStreamingLevels())
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(UFastGeoWorldSubsystem::OnUpdateLevelStreaming);
		WaitForAllPendingWorkCompletion();
	}
}

void UFastGeoWorldSubsystem::WaitForAllPendingWorkCompletion()
{
	check(IsInGameThread());

	static constexpr bool bWaitForCompletion = true;

#if DO_CHECK
	int32 SafetyMaxIteration = 0;
#endif
	
	// Converge all FastGeo containers in this world to their target states
	UWorld* World = GetWorld();
	while (true)
	{
		for (TObjectIterator<UFastGeoContainer> It(RF_ClassDefaultObject, true, EInternalObjectFlags::Garbage); It; ++It)
		{
			UFastGeoContainer* FastGeo = *It;
			if (FastGeo->GetWorld() == World)
			{
				FastGeo->Tick(bWaitForCompletion);
			}
		}

		// Drain recreate queue
		ProcessPendingRecreate();
		if (ComponentsPendingRecreate.IsEmpty())
		{
			break;
		}

#if DO_CHECK
		checkf(++SafetyMaxIteration < 1000, TEXT("WaitForAllPendingWorkCompletion() not converging."));
#endif
	}

	// The TObjectIterator loop above already ticked all containers to completion.
	// Clear the register set before draining -- don't force-unregister, as this may be called
	// during FGlobalComponentReregisterContext where containers must survive.
	PendingRuntimeRegisterContainers.Empty();
	DrainPendingRuntimeContainers();

	FPhysScene* PhysScene = World ? World->GetPhysicsScene() : nullptr;
	check(!PhysScene || !PhysScene->HasAsyncPhysicsStateJobs());
	check(!AsyncRenderStateJobQueue.IsValid() || AsyncRenderStateJobQueue->IsCompleted());
	check(ComponentsPendingRecreate.IsEmpty());
	check(PendingRuntimeRegisterContainers.IsEmpty());
	check(PendingRuntimeDestroyContainers.IsEmpty());
}

void UFastGeoWorldSubsystem::AddToComponentsPendingRecreate(FFastGeoComponent* InComponentPendingRecreate)
{
	ComponentsPendingRecreate.Emplace(InComponentPendingRecreate);
}

void UFastGeoWorldSubsystem::ProcessPendingRecreate()
{
	TRACE_CPUPROFILER_EVENT_SCOPE(UFastGeoWorldSubsystem::ProcessPendingRecreate);

	CSV_CUSTOM_STAT(FastGeo, PendingRecreate, ComponentsPendingRecreate.Num(), ECsvCustomStatOp::Set);

#if WITH_EDITOR
	if (!ComponentsPendingRecreate.IsEmpty())
	{
		ComponentsPreRecreateEvent.Broadcast(ComponentsPendingRecreate);
	}
#endif

	int32 NumPrimitiveDelayed = 0;
	for (const FFastGeoRegisteredComponent& PendingRecreateComponent : ComponentsPendingRecreate)
	{
		// Skip component if its container was unregistered or re-registered before we process it
		if (FFastGeoComponent* Component = PendingRecreateComponent.TryGetRegistered<FFastGeoComponent>())
		{
#if CSV_PROFILER && !CSV_PROFILER_MINIMAL
			if (Component->IsRenderStateDelayed())
			{
				++NumPrimitiveDelayed;
			}
#endif
			Component->DestroyRenderState(nullptr);
			Component->CreateRenderState(nullptr);
		}
	}

	CSV_CUSTOM_STAT(FastGeo, PendingRecreateDelayed, NumPrimitiveDelayed, ECsvCustomStatOp::Set);

	ComponentsPendingRecreate.Reset();
}

void UFastGeoWorldSubsystem::ForEachHLODObjectInCell(const UWorldPartitionRuntimeCell* InCell, TFunction<void(IWorldPartitionHLODObject*)> InFunc)
{
	check(InCell);
	check(InCell->GetLevel());

	if (UFastGeoContainer* FastGeo = InCell->GetLevel()->GetAssetUserData<UFastGeoContainer>())
	{
		// Iterate over clusters in the container, and call InFunc on all HLOD objects
		FastGeo->ForEachComponentCluster<FFastGeoHLOD>([&InFunc](FFastGeoHLOD& HLOD)
		{
			InFunc(&HLOD);
		});
	}
}

#if DO_CHECK
void UFastGeoWorldSubsystem::CheckNoPendingTasks(ULevel* Level, UWorld* World)
{
	if (World != GetWorld())
	{
		return;
	}

	if (UFastGeoContainer* FastGeo = Level->GetAssetUserData<UFastGeoContainer>())
	{
		check(!FastGeo->HasAnyPendingTasks());
	}
}

void UFastGeoWorldSubsystem::OnLevelAddedToWorld(ULevel* Level, UWorld* World)
{
	check(Level);
	CheckNoPendingTasks(Level, World);
}

void UFastGeoWorldSubsystem::OnLevelRemovedFromWorld(ULevel* Level, UWorld* World)
{
	// Null means every sublevel is being removed
	if (!Level)
	{
		check(World);
		for (ULevel* SubLevel : World->GetLevels())
		{
			CheckNoPendingTasks(SubLevel, World);
		}
	}
	else
	{
		CheckNoPendingTasks(Level, World);
	}
}
#endif

bool UFastGeoWorldSubsystem::IsWaitingForCompletion() const
{
	return bWaitingForCompletion ||
			GetWorld()->GetIsInBlockTillLevelStreamingCompleted() ||
			GetWorld()->GetShouldForceUnloadStreamingLevels() ||
			GetWorld()->IsBeingCleanedUp();
}

bool UFastGeoWorldSubsystem::IsTickableInEditor() const
{
	return true;
}

void UFastGeoWorldSubsystem::Tick(float DeltaTime)
{
	{
		FWriteScopeLock ScopeLock(Lock);
		++TimeEpoch;
		UsedAsyncRenderStateTasksTimeBudgetMS = 0;
		UsedNumComponentsToProcessBudget = 0;
	}

	// Tick runtime containers and remove completed ones.
	auto TickAndDrainCompleted = [](TSet<TObjectPtr<UFastGeoContainer>>& Containers, auto IsCompletedFunc)
	{
		for (auto It = Containers.CreateIterator(); It; ++It)
		{
			UFastGeoContainer* Container = *It;
			bool bShouldRemove = !IsValid(Container) || IsCompletedFunc(Container);
			if (!bShouldRemove)
			{
				Container->Tick();
				bShouldRemove = IsCompletedFunc(Container);
			}
			if (bShouldRemove)
			{
				It.RemoveCurrent();
			}
		}
	};

	// Level-streamed containers are driven by OnAddLevelToWorldExtension/OnRemoveLevelFromWorldExtension instead.
	// Also evict containers marked for destruction (e.g., DestroyRuntime called from an OnRegistered callback).
	// These are tracked by PendingRuntimeDestroyContainers and should not be ticked from both sets.
	TickAndDrainCompleted(PendingRuntimeRegisterContainers, [](const UFastGeoContainer* Container) { return Container->IsFullyRegistered() || Container->bIsBeingAsyncDestroyed; });

	// Containers complete destruction when fully unregistered.
	TickAndDrainCompleted(PendingRuntimeDestroyContainers, [](const UFastGeoContainer* Container) { return Container->IsFullyUnregistered(); });
}

TStatId UFastGeoWorldSubsystem::GetStatId() const
{
	RETURN_QUICK_DECLARE_CYCLE_STAT(UFastGeoWorldSubsystem, STATGROUP_Tickables);
}

void UFastGeoWorldSubsystem::RequestAsyncRenderStateTasksBudget_Concurrent(float& OutAvailableTimeBudgetMS, int32& OutAvailableComponentsBudget, int32& OutTimeEpoch)
{
	FWriteScopeLock ScopeLock(Lock);

	bool bUnlimitedBudget = IsInGameThread() ? IsWaitingForCompletion() : false;

	if (bUnlimitedBudget || FastGeo::GAsyncRenderStateTaskTimeBudgetMS == 0)
	{
		OutAvailableTimeBudgetMS = FLT_MAX;
	}
	else
	{
		OutAvailableTimeBudgetMS = FMath::Max(FastGeo::GAsyncRenderStateTaskTimeBudgetMS - UsedAsyncRenderStateTasksTimeBudgetMS, 0);
	}

	if (bUnlimitedBudget || FastGeo::GAsyncRenderStateTaskMaxNumComponentsToProcess == 0)
	{
		OutAvailableComponentsBudget = INT32_MAX;
	}
	else
	{
		OutAvailableComponentsBudget = FMath::Max(FastGeo::GAsyncRenderStateTaskMaxNumComponentsToProcess - UsedNumComponentsToProcessBudget, 0);
	}

	OutTimeEpoch = TimeEpoch;
}

void UFastGeoWorldSubsystem::CommitAsyncRenderStateTasksBudget_Concurrent(float InUsedTimeBudgetMS, int32& InUsedComponentsBudget, int32 InTimeEpoch)
{
	FWriteScopeLock ScopeLock(Lock);

	if (InTimeEpoch == TimeEpoch)
	{
		if (FastGeo::GAsyncRenderStateTaskTimeBudgetMS != 0)
		{
			UsedAsyncRenderStateTasksTimeBudgetMS += InUsedTimeBudgetMS;
		}

		if (FastGeo::GAsyncRenderStateTaskMaxNumComponentsToProcess != 0)
		{
			UsedNumComponentsToProcessBudget += InUsedComponentsBudget;
		}
	}
}

void UFastGeoWorldSubsystem::PushRuntimeContainerForRegistration(UFastGeoContainer* FastGeo)
{
	check(IsInGameThread());
	check(FastGeo->IsRuntime());
	check(!FastGeo->bIsBeingAsyncDestroyed);

	if (!FastGeo->IsFullyRegistered())
	{
		PendingRuntimeRegisterContainers.Add(FastGeo);
	}
}

void UFastGeoWorldSubsystem::PushRuntimeContainerForDestruction(UFastGeoContainer* FastGeo)
{
	check(IsInGameThread());
	check(FastGeo->IsRuntime());
	check(FastGeo->bIsBeingAsyncDestroyed);

	// Don't remove from PendingRuntimeRegisterContainers here -- the register
	// tick loop checks bIsBeingAsyncDestroyed and removes it. This avoids
	// invalidating iterators if DestroyRuntime is called from an OnRegistered callback.

	if (!FastGeo->IsFullyUnregistered())
	{
		PendingRuntimeDestroyContainers.Add(FastGeo);
	}
}

FFastGeoAsyncRenderStateJobQueue* UFastGeoWorldSubsystem::GetOrCreateJobQueue()
{
	if (!AsyncRenderStateJobQueue.IsValid())
	{
		AsyncRenderStateJobQueue = MakeUnique<FFastGeoAsyncRenderStateJobQueue>(GetWorld()->Scene);
	}
	return AsyncRenderStateJobQueue.Get();
}

void UFastGeoWorldSubsystem::PushAsyncPrecachePSOsJob(UFastGeoContainer* FastGeo)
{
	check(IsInGameThread());
	check(FastGeo->GetWorld() == GetWorld());
	GetOrCreateJobQueue()->AddJob({FastGeo, FFastGeoAsyncRenderStateJobQueue::EJobType::PrecachePSOs});
}

void UFastGeoWorldSubsystem::PushAsyncCreateRenderStateJob(UFastGeoContainer* FastGeo)
{
	check(IsInGameThread());
	check(FastGeo->GetWorld() == GetWorld());

	if (!bHasWarnedAboutSSAM && !FSimpleStreamableAssetManager::IsEnabled())
	{
		bHasWarnedAboutSSAM = true;
		UE_LOG(LogFastGeoStreaming, Warning, TEXT("FSimpleStreamableAssetManager must be enabled for FastGeo. Set s.StreamableAssets.UseSimpleStreamableAssetManager=1"));
	}

	GetOrCreateJobQueue()->AddJob({ FastGeo, FFastGeoAsyncRenderStateJobQueue::EJobType::CreateRenderState });
}

void UFastGeoWorldSubsystem::PushAsyncDestroyRenderStateJob(UFastGeoContainer* FastGeo)
{
	check(IsInGameThread());
	check(FastGeo->GetWorld() == GetWorld());
	GetOrCreateJobQueue()->AddJob({ FastGeo, FFastGeoAsyncRenderStateJobQueue::EJobType::DestroyRenderState });
}

void UFastGeoWorldSubsystem::ProcessAsyncRenderStateJobs(bool bWaitForCompletion)
{
	check(IsInGameThread());
	if (AsyncRenderStateJobQueue.IsValid())
	{
		AsyncRenderStateJobQueue->Tick(bWaitForCompletion);
		if (AsyncRenderStateJobQueue->IsCompleted())
		{
			AsyncRenderStateJobQueue.Reset();
		}
	}
}

void UFastGeoWorldSubsystem::PushAsyncCreatePhysicsStateJobs(UFastGeoContainer* FastGeo)
{
	FastGeo->OnCreatePhysicsStateBegin_GameThread();
}

void UFastGeoWorldSubsystem::PushAsyncDestroyPhysicsStateJobs(UFastGeoContainer* FastGeo)
{
	FastGeo->OnDestroyPhysicsStateBegin_GameThread();
}

#undef LOCTEXT_NAMESPACE