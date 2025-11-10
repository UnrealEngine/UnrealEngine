// Copyright Epic Games, Inc. All Rights Reserved.

#include "PCGTrackingManager.h"

#include "PCGComponent.h"
#include "PCGDataAsset.h"
#include "PCGGraph.h"
#include "PCGManagedResource.h"
#include "PCGModule.h"
#include "PCGSubsystem.h"
#include "PCGWorldActor.h"
#include "Grid/PCGPartitionActor.h"
#include "Helpers/PCGActorHelpers.h"
#include "Helpers/PCGHelpers.h"
#include "Utils/PCGGraphExecutionLogging.h"

#include "Landscape.h"
#include "LandscapeSubsystem.h"
#include "StaticMeshCompiler.h"
#include "TextureCompiler.h"
#include "Algo/AnyOf.h"
#include "Algo/ForEach.h"
#include "Engine/DataTable.h"
#include "Engine/Engine.h"
#include "Engine/Level.h"
#include "Engine/StaticMesh.h"
#include "Kismet/GameplayStatics.h"
#include "PackedLevelActor/PackedLevelActor.h"
#include "LevelInstance/LevelInstanceEditorInstanceActor.h"
#include "LevelInstance/LevelInstanceInterface.h"
#include "LevelInstance/LevelInstanceEditorPivotInterface.h"
#include "LevelInstance/LevelInstanceSubsystem.h"
#include "Materials/MaterialInterface.h"

#if WITH_EDITOR
#include "Grid/PCGPartitionActorDesc.h"
#include "UObject/PackageReload.h"
#include "WorldPartition/WorldPartition.h"
#include "WorldPartition/WorldPartitionActorDescInstance.h"
#include "WorldPartition/WorldPartitionHelpers.h"
#endif

namespace PCGTrackingManager
{
#if WITH_EDITOR
	static TAutoConsoleVariable<bool> CVarDisableObjectDependenciesTracking(
		TEXT("pcg.DisableObjectDependenciesTracking"),
		false,
		TEXT("If depencencies are being unstable, disable the tracking, allowing people to continue working while we investigate."));

	static TAutoConsoleVariable<bool> CVarDisableDelayedActorRegistering(
		TEXT("pcg.DisableDelayedActorRegistering"),
		false,
		TEXT("If delayed actor registering when their components aren't registered yet is introducing bad behavior, disables it, allowing people to continue working while we investigate."));

	static TAutoConsoleVariable<bool> CVarLandscapeDisableRefreshTracking(
		TEXT("pcg.LandscapeDisableRefreshTracking"),
		false,
		TEXT("Completely disable landscape refresh when it changes."));

	static TAutoConsoleVariable<bool> CVarLandscapeDisableRefreshTrackingInLandscapeEditingMode(
		TEXT("pcg.LandscapeDisableRefreshTrackingInLandscapeEditingMode"),
		false,
		TEXT("Disable landscape refresh when it changes in landscape editing mode."));

	static TAutoConsoleVariable<int> CVarLandscapeRefreshTimeDelay(
		TEXT("pcg.LandscapeRefreshTimeDelayMS"),
		1000,
		TEXT("Time in MS between a landscape change and PCG refresh. Set it to 0 or negative value to disable the delay."));

	static TAutoConsoleVariable<int> CVarActorModifiedPreviousDataCleanupDelayMS(
		TEXT("pcg.ActorModifiedPreviousDataCleanupDelayMS"),
		10000,
		TEXT("Time in MS between a cached previous data from modified actor and the time we remove it from our cache."));

	static TAutoConsoleVariable<int> CVarActorModifiedPreviousDataCheckDelayMS(
		TEXT("pcg.ActorModifiedPreviousDataCheckDelayMS"),
		1000,
		TEXT("Delay in MS between cleanup checks on previous data from modified actors."));

	static TAutoConsoleVariable<bool> CVarDisablePCGDataInterdependencyOptimization(
		TEXT("pcg.DisablePCGDataInterdependencyOptimization"),
		false,
		TEXT("Disable the optimization that keep track of components depending on others, as a safety measure."));
#endif // WITH_EDITOR

	bool IsValidOriginalExecutionSource(const IPCGGraphExecutionSource* InExecutionSource)
	{
		const UObject* ExecutionSourceObject = Cast<UObject>(InExecutionSource);

		// Ignore invalid, templates and local sources
		if (!IsValid(ExecutionSourceObject) || ExecutionSourceObject->IsTemplate() || InExecutionSource->GetExecutionState().IsLocalSource())
		{
			return false;
		}
		// Keep existing PCG Component conditions for now (should probably be moved inside execution source api)
		else if (const UPCGComponent* PCGComponent = Cast<UPCGComponent>(InExecutionSource))
		{
			return PCGComponent->GetOwner() && !PCGComponent->GetOwner()->IsA<APCGPartitionActor>();
		}
		else
		{
			return true;
		}
	}

	bool IsValidExecutionSource(const IPCGGraphExecutionSource* InExecutionSource)
	{
		const UObject* ExecutionSourceObject = Cast<UObject>(InExecutionSource);
	
		// Ignore invalid and templates
		if (!IsValid(ExecutionSourceObject) || ExecutionSourceObject->IsTemplate())
		{
			return false;
		}
		// Keep existing PCG Component conditions for now (should probably be moved inside execution source api)
		else if (const UPCGComponent* PCGComponent = Cast<UPCGComponent>(InExecutionSource))
		{
			return PCGComponent->GetOwner() != nullptr;
		}
		else
		{
			return true;
		}
	}

#if WITH_EDITOR
	bool ShouldIgnoreActor(AActor* InActor)
	{
		if(!InActor)
		{
			return true;
		}
				
		return InActor->bIsEditorPreviewActor || InActor->IsA<ALevelInstanceEditorInstanceActor>() || InActor->IsA<APCGWorldActor>() || InActor->Implements<ULevelInstanceEditorPivotInterface>();
	}

	void PropagateToLevelInstanceActors(ILevelInstanceInterface* InLevelInstance, TFunctionRef<bool(AActor* LevelActor)> InFunc)
	{
		if (InLevelInstance)
		{
			if (const ULevelInstanceSubsystem* LevelInstanceSubsystem = InLevelInstance->GetLevelInstanceSubsystem())
			{
				LevelInstanceSubsystem->ForEachActorInLevelInstance(InLevelInstance, [InFunc](AActor* LevelActor)
				{
					if (!ShouldIgnoreActor(LevelActor))
					{
						return InFunc(LevelActor);
					}
					return true;
				});
			}
		}
	}
	
	void PropagateToLevelInstanceActors(AActor* InActor, TFunctionRef<bool(AActor* LevelActor)> InFunc)
	{
		PropagateToLevelInstanceActors(Cast<ILevelInstanceInterface>(InActor), InFunc);
	}
		
	bool ShouldDiscardLandscapeRefresh(const ALandscapeProxy* InLandscape, bool& bIsInEditingMode, bool bIsExitingEditingMode)
	{
		bIsInEditingMode = false;
		// If it is not a landscape, we should refresh.
		if (!InLandscape)
		{
			return false;
		}

		// If refresh is globably disabled, never refresh
		if (PCGTrackingManager::CVarLandscapeDisableRefreshTracking.GetValueOnAnyThread())
		{
			return true;
		}

		// If refresh is not disabled in editing, always refresh
		if (!PCGTrackingManager::CVarLandscapeDisableRefreshTrackingInLandscapeEditingMode.GetValueOnAnyThread())
		{
			return false;
		}

		// Refresh only if we are not editing.
		const ALandscape* Landscape = InLandscape->GetLandscapeActor();
		bIsInEditingMode = Landscape && Landscape->HasLandscapeEdMode() && !bIsExitingEditingMode;
		return bIsInEditingMode;
	}
#endif
}

FPCGTrackingManager::FPCGTrackingManager(UPCGSubsystem* InPCGSubsystem)
	: PCGSubsystem(InPCGSubsystem)
{
	check(PCGSubsystem);

	// TODO: For now we set our octree to be 2km wide, but it would be perhaps better to
	// scale it to the size of our world.
	constexpr FVector::FReal OctreeExtent = 200000; // 2km
	PartitionedOctree.Reset(FVector::ZeroVector, OctreeExtent);
	NonPartitionedOctree.Reset(FVector::ZeroVector, OctreeExtent);
}

void FPCGTrackingManager::Initialize()
{
#if WITH_EDITOR
	BuildPartitionActorRecords();
	RegisterDelegates();
#endif // WITH_EDITOR
}

void FPCGTrackingManager::Deinitialize()
{
#if WITH_EDITOR
	UnregisterDelegates();
#endif
}

void FPCGTrackingManager::Tick()
{
#if WITH_EDITOR

	// Process delayed Registrations
	TSet<UPCGComponent*> ComponentsToUnregister;
	TSet<UPCGComponent*> ComponentsToRegister;
	{
		PCG::TScopeLock Lock(DelayedComponentsRegistrationLock);
		ComponentsToUnregister = MoveTemp(DelayedComponentsToUnregister);
		ComponentsToRegister = MoveTemp(DelayedComponentsToRegister);
	}

	Algo::ForEach(ComponentsToRegister, [this](UPCGComponent* Component) { RegisterOrUpdateExecutionSource(Component, Component->bGenerated, /*bForce=*/true); });
	Algo::ForEach(ComponentsToUnregister, [this](UPCGComponent* Component) { UnregisterExecutionSource(Component, /*bForce=*/true); });

	ProcessDelayedEvents();

	const double CurrentTime = FApp::GetCurrentTime();

	if (!DelayedModifiedLandscapes.IsEmpty() && LastLandscapeDirtyTime > 0.0 && ((CurrentTime - LastLandscapeDirtyTime) * 1000.0) > PCGTrackingManager::CVarLandscapeRefreshTimeDelay.GetValueOnAnyThread())
	{
		LastLandscapeDirtyTime = -1.0;
		for (TObjectKey<ALandscapeProxy> Landscape : DelayedModifiedLandscapes)
		{
			ApplyLandscapeChanges(Landscape.ResolveObjectPtr());
		}

		DelayedModifiedLandscapes.Empty();
	}

	// Cleaning up previous data gathered by the OnObjectModified function but not consumed.
	if (LastPreviousActorDataCleanup < 0.0 || ((CurrentTime - LastPreviousActorDataCleanup) * 1000) > PCGTrackingManager::CVarActorModifiedPreviousDataCheckDelayMS.GetValueOnAnyThread())
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(FPCGTrackingManager::Tick::PreviousActorDataCleanupCheck);

		LastPreviousActorDataCleanup = CurrentTime;
		TArray<TObjectKey<AActor>> Keys;
		ActorToPreviousDataMap.GetKeys(Keys);
		for (const TObjectKey<AActor>& Key : Keys)
		{
			if (((CurrentTime - ActorToPreviousDataMap[Key].Get<2>()) * 1000) > PCGTrackingManager::CVarActorModifiedPreviousDataCleanupDelayMS.GetValueOnAnyThread())
			{
				ActorToPreviousDataMap.Remove(Key);
			}
		}
	}

	if (PCGTrackingManager::CVarDisablePCGDataInterdependencyOptimization.GetValueOnAnyThread() && !ExecutionSourcesToDependencyMap.IsEmpty())
	{
		ExecutionSourcesToDependencyMap.Empty();
	}
#endif // WITH_EDITOR
}

UWorld* FPCGTrackingManager::GetWorld() const
{
	return PCGSubsystem->GetWorld();
}

TArray<FPCGTaskId> FPCGTrackingManager::DispatchToRegisteredLocalComponents(UPCGComponent* OriginalComponent, const TFunctionRef<FPCGTaskId(UPCGComponent*, const TArray<FPCGTaskId>&)>& InFunc) const
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FPCGTrackingManager::DispatchToRegisteredLocalComponents);
	if (!ensure(OriginalComponent))
	{
		return {};
	}

	// TODO: Might be more interesting to copy the set and release the lock.
	PCG::TSharedScopeLock ReadLock(ComponentToPartitionActorsMapLock);
	const TSet<TObjectPtr<APCGPartitionActor>>* PartitionActorsPtr = ComponentToPartitionActorsMap.Find(OriginalComponent);

	if (!PartitionActorsPtr)
	{
		return TArray<FPCGTaskId>();
	}

	return DispatchToLocalComponents(OriginalComponent, *PartitionActorsPtr, InFunc);
}

TArray<FPCGTaskId> FPCGTrackingManager::DispatchToLocalComponents(UPCGComponent* OriginalComponent, const TSet<TObjectPtr<APCGPartitionActor>>& PartitionActors, const TFunctionRef<FPCGTaskId(UPCGComponent*, const TArray<FPCGTaskId>&)>& InFunc) const
{
	TArray<FPCGTaskId> TaskIds;

	auto DispatchLambda = [this, OriginalComponent, &InFunc, &TaskIds](const TObjectPtr<APCGPartitionActor>& PartitionActor)
	{
		if (PartitionActor)
		{
			if (UPCGComponent* LocalComponent = PartitionActor->GetLocalComponent(OriginalComponent))
			{
				// Add check to avoid infinite loop
				if (ensure(!LocalComponent->IsPartitioned()))
				{
					FPCGTaskId LocalTask = InvalidPCGTaskId;
#if WITH_EDITOR
					if (bChainedDispatchToLocalComponents && TaskIds.Num() > 0)
					{
						LocalTask = InFunc(LocalComponent, { TaskIds.Last() });
					}
					else
#endif // WITH_EDITOR
					{
						LocalTask = InFunc(LocalComponent, { });
					}

					if (LocalTask != InvalidPCGTaskId)
					{
						TaskIds.Add(LocalTask);
					}
				}
			}
		}
	};

#if WITH_EDITOR
	if (bChainedDispatchToLocalComponents)
	{
		TArray<TObjectPtr<APCGPartitionActor>> SortedPartitionActors = PartitionActors.Array();
		SortedPartitionActors.Remove(nullptr);
		SortedPartitionActors.Sort([](const APCGPartitionActor& ActorA, const APCGPartitionActor& ActorB)
		{
			return ActorA.GetPathName() < ActorB.GetPathName();
		});
		Algo::ForEach(SortedPartitionActors, DispatchLambda);
	}
	else
#endif // WITH_EDITOR
	{
		Algo::ForEach(PartitionActors, DispatchLambda);
	}

	return TaskIds;
}

bool FPCGTrackingManager::RegisterOrUpdateExecutionSource(IPCGGraphExecutionSource* InExecutionSource, bool bDoPartitionMapping)
{
	return RegisterOrUpdateExecutionSource(InExecutionSource, bDoPartitionMapping, /*bForce=*/false);
}

bool FPCGTrackingManager::RegisterOrUpdateExecutionSource(IPCGGraphExecutionSource* InExecutionSource, bool bDoPartitionMapping, bool bForce)
{
	check(InExecutionSource);

	if (!PCGTrackingManager::IsValidOriginalExecutionSource(InExecutionSource))
	{
		return false;
	}

	// Check also that the bounds are valid. If not early out.
	if (!InExecutionSource->GetExecutionState().GetBounds().IsValid)
	{
		UE_LOG(LogPCG, Error, TEXT("[RegisterOrUpdateExecutionSource] Component has invalid bounds, not registered nor updated."));
		return false;
	}

	// @todo_pcg: support execution source
	UPCGComponent* PCGComponent = Cast<UPCGComponent>(InExecutionSource);
#if WITH_EDITOR
	if(PCGComponent)
	{
		PCG::TScopeLock Lock(DelayedComponentsRegistrationLock);

		DelayedComponentsToUnregister.Remove(PCGComponent);
		DelayedComponentsToRegister.Remove(PCGComponent);

		// When we are running Construction Script there are 2 possibilities
		// 1. This component is replacing an existing PCG Component and we don't want to register, we want to replace in the RemapPCGComponent call (remap will remove this component from the Delayed list)
		// 2. This comopnent is new and so it will be registered after the potential replacement call on the next frame in FPCGTrackingManager::Tick
		if (!bForce && GetWorld()->bIsRunningConstructionScript && PCGComponent->IsCreatedByConstructionScript())
		{
			DelayedComponentsToRegister.Add(PCGComponent);
			return true;
		}
	}
#endif // WITH_EDITOR

	const bool bWasAlreadyRegistered = IsExecutionSourceRegistered(InExecutionSource);

	// First check if the execution source has changed its partitioned flag.
	const bool bIsPartitioned = InExecutionSource->GetExecutionState().IsPartitioned();
	if (bIsPartitioned && NonPartitionedOctree.Contains(InExecutionSource))
	{
		UnregisterNonPartitionedExecutionSource(InExecutionSource);
	}
	else if (!bIsPartitioned && PartitionedOctree.Contains(InExecutionSource))
	{
		UnregisterPartitionedExecutionSource(InExecutionSource);
	}

	PCGSubsystem->OnOriginalExecutionSourceRegistered(InExecutionSource);

	// Then register/update accordingly
	bool bHasChanged = false;
	if (bIsPartitioned)
	{
		bHasChanged = RegisterOrUpdatePartitionedExecutionSource(InExecutionSource, bDoPartitionMapping);
	}
	else
	{
		bHasChanged = RegisterOrUpdateNonPartitionedExecutionSource(InExecutionSource);
	}

#if WITH_EDITOR
	// And finally handle the tracking. Only do it when the execution source is registered for the first time.
	if (!bWasAlreadyRegistered && bHasChanged)
	{
		RegisterTracking(InExecutionSource);
	}
#endif // WITH_EDITOR

	return bHasChanged;
}

bool FPCGTrackingManager::RegisterOrUpdatePartitionedExecutionSource(IPCGGraphExecutionSource* InExecutionSource, bool bDoActorMapping)
{
	FBox Bounds(EForceInit::ForceInit);
	bool bExecutionSourceHasChanged = false;
	bool bExecutionSourceWasAdded = false;

	PartitionedOctree.AddOrUpdateExecutionSource(InExecutionSource, Bounds, bExecutionSourceHasChanged, bExecutionSourceWasAdded);

	// @todo_pcg: support execution source
	UPCGComponent* PCGComponent = Cast<UPCGComponent>(InExecutionSource);
	if (!PCGComponent)
	{
		return bExecutionSourceHasChanged;
	}

#if WITH_EDITOR
	// In Editor only, we will create new partition actors depending on the new bounds and generation trigger. Runtime managed execution sources should not create PAs here
	if ((bExecutionSourceHasChanged || bExecutionSourceWasAdded) && !InExecutionSource->GetExecutionState().IsManagedByRuntimeGenSystem())
	{
		bool bHasUnbounded = false;
		PCGHiGenGrid::FSizeArray GridSizes;
		ensure(PCGHelpers::GetGenerationGridSizes(InExecutionSource->GetExecutionState().GetGraph(), PCGSubsystem->GetPCGWorldActor(), GridSizes, bHasUnbounded));
		PCGSubsystem->CreatePartitionActorsWithinBounds(PCGComponent, Bounds, GridSizes);
	}
#endif // WITH_EDITOR

	// After adding/updating, try to do the mapping (if we asked for it and the component changed)
	if (bDoActorMapping)
	{
		if (bExecutionSourceHasChanged)
		{
			UpdateMappingPCGComponentPartitionActor(PCGComponent);
		}
	}
	else
	{
		if (!bExecutionSourceWasAdded)
		{
			// If we do not want a mapping, delete the existing one
			DeleteMappingPCGComponentPartitionActor(PCGComponent);
		}
		else
		{
			// Here bDoActorMapping is false so we just want to update the ComponentToPartitionActorsMap without adding/removing graph instances
			UpdateMappingPCGComponentPartitionActor(PCGComponent, /*bChangeGraphInstances=*/false);
		}
	}

	return bExecutionSourceHasChanged;
}

bool FPCGTrackingManager::RegisterOrUpdateNonPartitionedExecutionSource(IPCGGraphExecutionSource* InExecutionSource)
{
	FBox Bounds(EForceInit::ForceInit);
	bool bExecutionSourceHasChanged = false;
	bool bExecutionSourceWasAdded = false;

	NonPartitionedOctree.AddOrUpdateExecutionSource(InExecutionSource, Bounds, bExecutionSourceHasChanged, bExecutionSourceWasAdded);

	return bExecutionSourceHasChanged;
}

bool FPCGTrackingManager::RemapExecutionSource(const IPCGGraphExecutionSource* InOldExecutionSource, IPCGGraphExecutionSource* InNewExecutionSource, bool bDoPartitionMapping)
{
	check(InOldExecutionSource && InNewExecutionSource);

	bool bBoundsChanged = false;

	if (InOldExecutionSource->GetExecutionState().IsPartitioned())
	{
		if (!PartitionedOctree.RemapExecutionSource(InOldExecutionSource, InNewExecutionSource, bBoundsChanged))
		{
			return false;
		}
	}
	else
	{
		if (!NonPartitionedOctree.RemapExecutionSource(InOldExecutionSource, InNewExecutionSource, bBoundsChanged))
		{
			return false;
		}
	}

	// @todo_pcg: support execution source
	const UPCGComponent* OldComponent = Cast<UPCGComponent>(InOldExecutionSource);
	UPCGComponent* NewComponent = Cast<UPCGComponent>(InNewExecutionSource);
	
	if (OldComponent && NewComponent)
	{
#if WITH_EDITOR
		// Remove it from the delayed
		{
			PCG::TScopeLock Lock(DelayedComponentsRegistrationLock);
			DelayedComponentsToUnregister.Remove(OldComponent);
			DelayedComponentsToRegister.Remove(NewComponent);
		}
#endif

		// Remap all previous instances
		auto RemapPreviousInstances = [OldComponent, NewComponent](TMap<const UPCGComponent*, TSet<TObjectPtr<APCGPartitionActor>>>& Map, PCG::FSharedLock& Lock)
		{
			PCG::TUniqueScopeLock WriteLock(Lock);

			if (TSet<TObjectPtr<APCGPartitionActor>>* PartitionActorsPtr = Map.Find(OldComponent))
			{
				TSet<TObjectPtr<APCGPartitionActor>> PartitionActorsToRemap = MoveTemp(*PartitionActorsPtr);
				Map.Remove(OldComponent);

				for (APCGPartitionActor* Actor : PartitionActorsToRemap)
				{
					Actor->RemapGraphInstance(OldComponent, NewComponent);
				}

				Map.Add(NewComponent, MoveTemp(PartitionActorsToRemap));
			}
		};

		RemapPreviousInstances(ComponentToPartitionActorsMap, ComponentToPartitionActorsMapLock);

		// And update the mapping if bounds changed and we want to do actor mapping
		if (bBoundsChanged && NewComponent->IsPartitioned() && bDoPartitionMapping)
		{
			UpdateMappingPCGComponentPartitionActor(NewComponent);
		}
	}

#if WITH_EDITOR
	RemapTracking(InOldExecutionSource, InNewExecutionSource);
#endif // WITH_EDITOR

	return true;
}

void FPCGTrackingManager::UnregisterExecutionSource(IPCGGraphExecutionSource* InExecutionSource, bool bForce)
{
	if (!InExecutionSource)
	{
		return;
	}

#if WITH_EDITOR
	UPCGComponent* PCGComponent = Cast<UPCGComponent>(InExecutionSource);

	if(PCGComponent)
	{
		PCG::TScopeLock Lock(DelayedComponentsRegistrationLock);
		DelayedComponentsToRegister.Remove(PCGComponent);
		DelayedComponentsToUnregister.Remove(PCGComponent);
	}

	if ((PartitionedOctree.Contains(InExecutionSource) || NonPartitionedOctree.Contains(InExecutionSource)))
	{
		// We also need to check that our current PCG Component is not deleted while being reconstructed by a construction script.
		// If so, it will be "re-created" at some point with the same properties.
		// In this particular case, we don't remove the PCG component from the octree and we won't delete the mapping, but mark it to be removed
		// at next Subsystem tick. If we call "RemapPCGComponent" before, we will re-connect everything correctly.
		// Ignore this if we force (aka when we actually unregister the delayed one)		
		if (!bForce && PCGComponent && PCGComponent->IsCreatedByConstructionScript())
		{
			PCG::TScopeLock Lock(DelayedComponentsRegistrationLock);
			DelayedComponentsToUnregister.Add(PCGComponent);
			return;
		}

		UnregisterTracking(InExecutionSource);
	}
#endif // WITH_EDITOR

	UnregisterPartitionedExecutionSource(InExecutionSource);
	UnregisterNonPartitionedExecutionSource(InExecutionSource);
}

void FPCGTrackingManager::UnregisterPartitionedExecutionSource(IPCGGraphExecutionSource* InExecutionSource)
{
	PCGSubsystem->OnOriginalExecutionSourceUnregistered(InExecutionSource);

	if (!PartitionedOctree.RemoveExecutionSource(InExecutionSource) || InExecutionSource->GetExecutionState().IsManagedByRuntimeGenSystem())
	{
		return;
	}

	// @todo_pcg: support execution source
	if (UPCGComponent* PCGComponent = Cast<UPCGComponent>(InExecutionSource))
	{
		// Because of recursive component deletes actors that has components, we cannot do RemoveGraphInstance
		// inside a lock. So copy the actors to clean up and release the lock before doing RemoveGraphInstance.
		TSet<TObjectPtr<APCGPartitionActor>> PartitionActorsToCleanUp;
		{
			PCG::TUniqueScopeLock WriteLock(ComponentToPartitionActorsMapLock);
			TSet<TObjectPtr<APCGPartitionActor>>* PartitionActorsPtr = ComponentToPartitionActorsMap.Find(PCGComponent);

			if (PartitionActorsPtr)
			{
				PartitionActorsToCleanUp = MoveTemp(*PartitionActorsPtr);
				ComponentToPartitionActorsMap.Remove(PCGComponent);
			}
		}

#if WITH_EDITOR
		// Avoid removing graph instances when we are being unloaded (non-destructive)
		if (!PCGComponent->bUnregisteredThroughLoading)
#endif
		{
			for (APCGPartitionActor* Actor : PartitionActorsToCleanUp)
			{
				Actor->RemoveGraphInstance(PCGComponent);
			}
		}
	}
}

void FPCGTrackingManager::UnregisterNonPartitionedExecutionSource(IPCGGraphExecutionSource* InExecutionSource)
{
	PCGSubsystem->OnOriginalExecutionSourceUnregistered(InExecutionSource);

	NonPartitionedOctree.RemoveExecutionSource(InExecutionSource);
}

void FPCGTrackingManager::ForAllIntersectingPartitionedExecutionSources(const FBoxCenterAndExtent& InBounds, TFunctionRef<void(IPCGGraphExecutionSource*)> InFunc) const
{
	PartitionedOctree.FindElementsWithBoundsTest(InBounds, [&InFunc](const FPCGExecutionSourceRef& ExecutionSourceRef)
	{
		InFunc(ExecutionSourceRef.ExecutionSource);
	});
}

void FPCGTrackingManager::ForAllOriginalExecutionSources(TFunctionRef<void(IPCGGraphExecutionSource*)> InFunc)
{
	for (IPCGGraphExecutionSource* ExecutionSource : PartitionedOctree.GetAllExecutionSources())
	{
		InFunc(ExecutionSource);
	}

	for (IPCGGraphExecutionSource* ExecutionSource : NonPartitionedOctree.GetAllExecutionSources())
	{
		InFunc(ExecutionSource);
	}
}

TArray<IPCGGraphExecutionSource*> FPCGTrackingManager::GetAllIntersectingExecutionSources(const FBoxCenterAndExtent& InBounds) const
{
	TArray<IPCGGraphExecutionSource*> Result;
	auto AddToResult = [&Result](const FPCGExecutionSourceRef& ExecutionSourceRef)
	{
		Result.Add(ExecutionSourceRef.ExecutionSource);
	};

	PartitionedOctree.FindElementsWithBoundsTest(InBounds, AddToResult);
	NonPartitionedOctree.FindElementsWithBoundsTest(InBounds, AddToResult);

	return Result;
}

void FPCGTrackingManager::RegisterPartitionActor(APCGPartitionActor* InActor)
{
	check(InActor);
		
#if WITH_EDITOR
	if (InActor->IsInvalidForPCG())
	{
		// No need to log actor was already flagged to be invalid (and logged a message for it), we can ignore it.
		return;
	}
#endif

	const FPCGGridDescriptor PartitionActorDescriptor = InActor->GetGridDescriptor();

#if WITH_EDITOR
	// Ignore Invalid Actors 
	if (InvalidPartitionActors.Contains(InActor->GetActorGuid()))
	{
		InActor->SetInvalidForPCG();
		UE_LOG(LogPCG, Warning, TEXT("[RegisterPartitionActor] Invalid PCG Partiton Actor '%s' (%s). Please delete actor to remove warning."), *InActor->GetName(), *InActor->GetPackage()->GetName());
		return;
	} // Invalidate actor if there is a duplicate for the same grid information
	else if (FGuid* FoundGuid = PartitionActorRecords.Find({ PartitionActorDescriptor, InActor->GetGridCoord()}); FoundGuid && *FoundGuid != InActor->GetActorGuid())
	{
		InActor->SetInvalidForPCG();
		UE_LOG(LogPCG, Warning, TEXT("[RegisterPartitionActor] Duplicate PCG Partition Actor '%s' (%s). Please delete actor to remove warning."), *InActor->GetName(), *InActor->GetPackage()->GetName());
		return;
	}
#endif
	const FIntVector GridCoord = InActor->GetGridCoord();

	check(PartitionActorDescriptor.GetGridSize() > 0);

	{
		PCG::TUniqueScopeLock WriteLock(PartitionActorsMapLock);

		TMap<FIntVector, TObjectPtr<APCGPartitionActor>>& PartitionActorsMapGrid = PartitionActorsMap.FindOrAdd(PartitionActorDescriptor);
		if (PartitionActorsMapGrid.Contains(GridCoord))
		{
			return;
		}

		PartitionActorsMapGrid.Add(GridCoord, InActor);
	}

	APCGWorldActor* WorldActor = PCGSubsystem->GetPCGWorldActorForPartitionActor(InActor);
	if (!ensureMsgf(WorldActor, TEXT("When registering %s (Level: %s), the PCG World Actor does not exist in the world of the subsystem nor the partition actor level.\n"
		  "This is ill-formed, make sure the PCG World Actor exists if you use PCG Partition actors."),
		  *InActor->GetName(), InActor->GetLevel() ? *InActor->GetLevel()->GetName() : TEXT("Unknown")))
	{
		return;
	}

#if WITH_EDITOR
PRAGMA_DISABLE_DEPRECATION_WARNINGS
	// Handle move of the Use2DGrid flag for old partition actors that haven't been resaved
	InActor->UpdateUse2DGridIfNeeded(WorldActor->bUse2DGrid);
PRAGMA_ENABLE_DEPRECATION_WARNINGS
#endif // WITH_EDITOR

	// Register to all the components that intersect with the PA. Ignore for runtime generated, it is handled manually
	if (!PartitionActorDescriptor.IsRuntime())
	{
		PCG::TUniqueScopeLock WriteLock(ComponentToPartitionActorsMapLock);
		ForAllIntersectingPartitionedExecutionSources(FBoxCenterAndExtent(InActor->GetFixedBounds()), [this, InActor, WorldActor, PartitionActorDescriptor](IPCGGraphExecutionSource* ExecutionSource)
		{
			// For each component, do the mapping if the component is generated or if the Partition Actor already has a local component
			// Partition Actors could have a local component while the original doesn't have a mapping if for instance a cleanup/save on the original component happened
			// while not saving the Partition Actors
			if (UPCGComponent* PCGComponent = Cast<UPCGComponent>(ExecutionSource))
			{
				FPCGGridDescriptor ComponentGridDescriptor = PCGComponent->GetGridDescriptor(InActor->GetPCGGridSize());
				if (ComponentGridDescriptor == PartitionActorDescriptor)
				{
					if (PCGComponent->bGenerated || (InActor->GetLocalComponent(PCGComponent) != nullptr))
					{
						bool bHasUnbounded = false;
						PCGHiGenGrid::FSizeArray GridSizes;
						ensure(PCGHelpers::GetGenerationGridSizes(PCGComponent->GetGraph(), WorldActor, GridSizes, bHasUnbounded));

						if (GridSizes.Contains(PartitionActorDescriptor.GetGridSize()))
						{
							// In editor we might load/create partition actors while the component is registering. Because of that,
							// the mapping might not already exists, even if the component is marked generated.
							if (!UE::GetIsEditorLoadingPackage())
							{
								InActor->AddGraphInstance(PCGComponent);
							}
							
							// Either we already had a local component or one was just added
							if (InActor->GetLocalComponent(PCGComponent))
							{
								// Add mapping
								ComponentToPartitionActorsMap.FindOrAdd(PCGComponent).Add(InActor);
							}
						}
					}
				}
			}
		});
	}
}

void FPCGTrackingManager::UnregisterPartitionActor(APCGPartitionActor* Actor)
{
	check(Actor);

#if WITH_EDITOR
	// Ignore Invalid Actors 
	if (Actor->IsInvalidForPCG())
	{
		return;
	}
#endif

	const FIntVector GridCoord = Actor->GetGridCoord();
	const FPCGGridDescriptor GridDescriptor = Actor->GetGridDescriptor();
	if (!ensure(GridDescriptor.GetGridSize() > 0))
	{
		return;
	}

	if (TMap<FIntVector, TObjectPtr<APCGPartitionActor>>* PartitionActorsMapGrid = PartitionActorsMap.Find(GridDescriptor))
	{
		PCG::TUniqueScopeLock WriteLock(PartitionActorsMapLock);
		PartitionActorsMapGrid->Remove(GridCoord);
	}

	// Unregister from all intersecting components. Ignore for runtime generated, it is handled manually
	if (!GridDescriptor.IsRuntime())
	{
		PCG::TUniqueScopeLock WriteLock(ComponentToPartitionActorsMapLock);
		ForAllIntersectingPartitionedExecutionSources(FBoxCenterAndExtent(Actor->GetFixedBounds()), [this, Actor](IPCGGraphExecutionSource* ExecutionSource)
		{
			if(UPCGComponent* PCGComponent = Cast<UPCGComponent>(ExecutionSource))
			{
				TSet<TObjectPtr<APCGPartitionActor>>* PartitionActorsPtr = ComponentToPartitionActorsMap.Find(PCGComponent);
				if (PartitionActorsPtr)
				{
					PartitionActorsPtr->Remove(Actor);
				}
			}
		});
	}
}

void FPCGTrackingManager::ForAllIntersectingPartitionActors(const FBox& InBounds, TFunctionRef<void(APCGPartitionActor*)> InFunc) const
{
	if (!InBounds.IsValid)
	{
		return;
	}

	const bool bInBoundsAreEmpty = FMath::IsNearlyZero(InBounds.GetVolume());

	auto ForAllIntersectingPartitionActorsOfGridSize = [InFunc, &InBounds, this, bInBoundsAreEmpty](const FPCGGridDescriptor& GridDescriptor)
	{
		PCG::TSharedScopeLock ReadLock(PartitionActorsMapLock);

		const TMap<FIntVector, TObjectPtr<APCGPartitionActor>>* PartitionActorsMapGrid = PartitionActorsMap.Find(GridDescriptor);
		if (!PartitionActorsMapGrid || PartitionActorsMapGrid->IsEmpty())
		{
			return;
		}

		const FIntVector MinCellCoords = UPCGActorHelpers::GetCellCoord(InBounds.Min, GridDescriptor.GetGridSize(), GridDescriptor.Is2DGrid());
		const FIntVector MaxCellCoords = UPCGActorHelpers::GetCellCoord(InBounds.Max, GridDescriptor.GetGridSize(), GridDescriptor.Is2DGrid());

		for (int32 z = MinCellCoords.Z; z <= MaxCellCoords.Z; z++)
		{
			for (int32 y = MinCellCoords.Y; y <= MaxCellCoords.Y; y++)
			{
				for (int32 x = MinCellCoords.X; x <= MaxCellCoords.X; x++)
				{
					FIntVector CellCoords(x, y, z);
					if (const TObjectPtr<APCGPartitionActor>* ActorPtr = PartitionActorsMapGrid->Find(CellCoords))
					{
						if (APCGPartitionActor* Actor = ActorPtr->Get())
						{
							const FBox ActorBounds = Actor->GetFixedBounds();
							// Exclude any surrounding cells which are touching this cell but not meaningfully overlapping, only if the InBounds are
							// not "empty" (volume > 0). If the InBounds are "empty" (just a single point), the overlap will always be zero,
							// so just do an intersection check.
							const bool bShouldProcess = bInBoundsAreEmpty
								? ActorBounds.Intersect(InBounds)
								: !FMath::IsNearlyZero(Actor->GetFixedBounds().Overlap(InBounds).GetVolume());
							
							if (bShouldProcess)
							{
								InFunc(Actor);
							}
						}
					}
				}
			}
		}
	};

	TArray<FPCGGridDescriptor> GridDescriptors;
	{
		PCG::TSharedScopeLock ReadLock(PartitionActorsMapLock);

		PartitionActorsMap.GenerateKeyArray(GridDescriptors);
	}

	for (const FPCGGridDescriptor& GridDescriptor : GridDescriptors)
	{
		ForAllIntersectingPartitionActorsOfGridSize(GridDescriptor);
	}
}

void FPCGTrackingManager::UpdateMappingPCGComponentPartitionActor(UPCGComponent* InComponent, bool bInChangeGraphInstances)
{
	if (!PCGSubsystem->IsInitialized())
	{
		return;
	}

	check(InComponent);

	// Do not modify Partition Actors when loading
	const bool bChangeGraphInstances = bInChangeGraphInstances && !UE::GetIsEditorLoadingPackage();

	if (!InComponent->GetGraph())
	{
		return;
	}

	// Get the bounds
	FBox Bounds = PartitionedOctree.GetBounds(InComponent);

	if (!Bounds.IsValid)
	{
		return;
	}

	if (const APCGWorldActor* WorldActor = PCGSubsystem->GetPCGWorldActor())
	{
		bool bHasUnbounded = false;
		PCGHiGenGrid::FSizeArray GridSizes;
		ensure(PCGHelpers::GetGenerationGridSizes(InComponent->GetGraph(), WorldActor, GridSizes, bHasUnbounded));
				
		TSet<FPCGGridDescriptor> GridDescriptors;
		Algo::Transform(GridSizes, GridDescriptors, [InComponent](uint32 GridSize)
		{ 
			return InComponent->GetGridDescriptor(GridSize);
		});

		auto UpdateMapping = [this, InComponent, &Bounds, WorldActor, &GridDescriptors, bChangeGraphInstances]()
		{
			TSet<TObjectPtr<APCGPartitionActor>> RemovedActors;

			{
				PCG::TUniqueScopeLock WriteLock(ComponentToPartitionActorsMapLock);
				TSet<TObjectPtr<APCGPartitionActor>>& PartitionActors = ComponentToPartitionActorsMap.FindOrAdd(InComponent);

				TSet<TObjectPtr<APCGPartitionActor>> NewMapping;
				ForAllIntersectingPartitionActors(Bounds, [&NewMapping, InComponent, WorldActor, &GridDescriptors, bChangeGraphInstances](APCGPartitionActor* Actor)
				{
					if (!Actor)
					{
						return;
					}

					// Only add a graph instance to partition actors with compatible Grid Descriptors
					if (GridDescriptors.Contains(Actor->GetGridDescriptor()))
					{
						if (bChangeGraphInstances)
						{
							Actor->AddGraphInstance(InComponent);
						}

						// Either we already had a local component or one was just added
						if (Actor->GetLocalComponent(InComponent))
						{
							NewMapping.Add(Actor);
						}
					}
				});

				// Find the ones that were removed
				RemovedActors = PartitionActors.Difference(NewMapping);

				PartitionActors = MoveTemp(NewMapping);
			}

			// Here we can only remove graph instances if bChangeGraphInstances, which means in some edge cases
			// we might have Partition Actors that have a PCG Component which is no longer linked to the original component.
			// Those need to be manually cleaned up
			if (bChangeGraphInstances)
			{
				// No need to be locked to do this.
				for (APCGPartitionActor* RemovedActor : RemovedActors)
				{
					if (RemovedActor)
					{
						RemovedActor->RemoveGraphInstance(InComponent);
					}
				}
			}
		};

		UpdateMapping();
	}
}

TSet<TObjectPtr<APCGPartitionActor>> FPCGTrackingManager::GetPCGComponentPartitionActorMappings(UPCGComponent* InComponent) const
{
	if (const TSet<TObjectPtr<APCGPartitionActor>>* PartitionActorsPtr = ComponentToPartitionActorsMap.Find(InComponent))
	{
		return *PartitionActorsPtr;
	}

	return TSet<TObjectPtr<APCGPartitionActor>>();
}

void FPCGTrackingManager::DeleteMappingPCGComponentPartitionActor(UPCGComponent* InComponent)
{
	check(InComponent);

	if (!InComponent->IsPartitioned())
	{
		return;
	}

	auto DeleteMapping = [this, InComponent](TMap<const UPCGComponent*, TSet<TObjectPtr<APCGPartitionActor>>>& Map, PCG::FSharedLock& Lock)
	{
		PCG::TUniqueScopeLock WriteLock(Lock);

		if (TSet<TObjectPtr<APCGPartitionActor>>* PartitionActorsPtr = Map.Find(InComponent))
		{
			for (APCGPartitionActor* Actor : *PartitionActorsPtr)
			{
				Actor->RemoveGraphInstance(InComponent);
			}

			PartitionActorsPtr->Empty();
		}
	};

	DeleteMapping(ComponentToPartitionActorsMap, ComponentToPartitionActorsMapLock);
}

bool FPCGTrackingManager::IsExecutionSourceRegistered(const IPCGGraphExecutionSource* InExecutionSource) const
{
	return PartitionedOctree.Contains(InExecutionSource) || NonPartitionedOctree.Contains(InExecutionSource);
}

bool FPCGTrackingManager::AnyRuntimeGenExecutionSourcesExist() const
{
	for (IPCGGraphExecutionSource* ExecutionSource : PartitionedOctree.GetAllExecutionSources())
	{
		if (ExecutionSource && ExecutionSource->GetExecutionState().IsManagedByRuntimeGenSystem())
		{
			return true;
		}
	}

	for (IPCGGraphExecutionSource* ExecutionSource : NonPartitionedOctree.GetAllExecutionSources())
	{
		if (ExecutionSource && ExecutionSource->GetExecutionState().IsManagedByRuntimeGenSystem())
		{
			return true;
		}
	}

	return false;
}

TSet<IPCGGraphExecutionSource*> FPCGTrackingManager::GetAllRegisteredPartitionedExecutionSources() const
{
	return PartitionedOctree.GetAllExecutionSources();
}

TSet<IPCGGraphExecutionSource*> FPCGTrackingManager::GetAllRegisteredNonPartitionedExecutionSources() const
{
	return NonPartitionedOctree.GetAllExecutionSources();
}

TSet<IPCGGraphExecutionSource*> FPCGTrackingManager::GetAllRegisteredExecutionSources() const
{
	TSet<IPCGGraphExecutionSource*> Res = GetAllRegisteredPartitionedExecutionSources();
	Res.Append(GetAllRegisteredNonPartitionedExecutionSources());
	return Res;
}

UPCGComponent* FPCGTrackingManager::GetLocalComponent(const FPCGGridDescriptor& GridDescriptor, const FIntVector& CellCoords, const UPCGComponent* InOriginalComponent) const
{	
	PCG::TSharedScopeLock ReadLock(PartitionActorsMapLock);

	if (const TMap<FIntVector, TObjectPtr<APCGPartitionActor>>* PartitionActorsOnGrid = PartitionActorsMap.Find(GridDescriptor))
	{
		const TObjectPtr<APCGPartitionActor>* PartitionActor = PartitionActorsOnGrid->Find(CellCoords);
		if (PartitionActor && *PartitionActor)
		{
			return (*PartitionActor)->GetLocalComponent(InOriginalComponent);
		}
	}

	return nullptr;
}

APCGPartitionActor* FPCGTrackingManager::GetPartitionActor(const FPCGGridDescriptor& GridDescriptor, const FIntVector& CellCoords) const
{
	PCG::TSharedScopeLock ReadLock(PartitionActorsMapLock);

	if (const TMap<FIntVector, TObjectPtr<APCGPartitionActor>>* PartitionActorsOnGrid = PartitionActorsMap.Find(GridDescriptor))
	{
		const TObjectPtr<APCGPartitionActor>* PartitionActor = PartitionActorsOnGrid->Find(CellCoords);
		return PartitionActor ? *PartitionActor : nullptr;
	}

	return nullptr;
}

#if WITH_EDITOR
bool FPCGTrackingManager::DoesPartitionActorRecordExist(const FPCGGridDescriptor& GridDescriptor, const FIntVector& GridCoords) const
{
	// In Editor this will not be empty (including -game)
	if (PartitionActorRecords.Contains({ GridDescriptor, GridCoords }))
	{
		return true;
	}
	
	return false;
}

void FPCGTrackingManager::RegisterTracking(IPCGGraphExecutionSource* InExecutionSource)
{
	if (!PCGTrackingManager::IsValidOriginalExecutionSource(InExecutionSource))
	{
		return;
	}

	UWorld* World = GetWorld();
	check(World);

	// Components owner needs to be always tracked
	AlwaysTrackedKeysToExecutionSourcesMap.FindOrAdd(FPCGSelectionKey(EPCGActorFilter::Self)).Add(InExecutionSource);

	UpdateTracking(InExecutionSource, /*bInShouldDirtyActors=*/ false);
}

void FPCGTrackingManager::UpdateTracking(IPCGGraphExecutionSource* InExecutionSource, bool bInShouldDirtyActors, const TArray<FPCGSelectionKey>* ChangedKeys)
{
	if (!PCGTrackingManager::IsValidOriginalExecutionSource(InExecutionSource))
	{
		return;
	}

	UWorld* World = GetWorld();
	check(World);

	// @todo_pcg: support execution source
	UPCGComponent* PCGComponent = Cast<UPCGComponent>(InExecutionSource);
	if (!PCGComponent)
	{
		return;
	}

	// If no keys are provided, update all tracking keys.
	TArray<FPCGSelectionKey> AllKeys;
	if (ChangedKeys == nullptr)
	{
		AllKeys = PCGComponent->GatherTrackingKeys();
		ChangedKeys = &AllKeys;
	}

	check(ChangedKeys);

	auto RemoveFromMap = [InExecutionSource](TMap<FPCGSelectionKey, TSet<IPCGGraphExecutionSource*>>& InMap, const FPCGSelectionKey& InKey)
	{
		if (TSet<IPCGGraphExecutionSource*>* Components = InMap.Find(InKey))
		{
			Components->Remove(InExecutionSource);
			if (Components->IsEmpty())
			{
				InMap.Remove(InKey);
			}
		}
	};

	for (const FPCGSelectionKey& Key : *ChangedKeys)
	{
		// bShouldBeCulled is modified in IsKeyTrackedAndCulled
		bool bShouldBeCulled = false;
		if (!PCGComponent->IsKeyTrackedAndCulled(Key, bShouldBeCulled))
		{
			// Untrack
			RemoveFromMap(CulledTrackedKeysToExecutionSourcesMap, Key);
			RemoveFromMap(AlwaysTrackedKeysToExecutionSourcesMap, Key);
		}
		else if (bShouldBeCulled)
		{
			RemoveFromMap(AlwaysTrackedKeysToExecutionSourcesMap, Key);
			CulledTrackedKeysToExecutionSourcesMap.FindOrAdd(Key).Add(PCGComponent);
		}
		else
		{
			RemoveFromMap(CulledTrackedKeysToExecutionSourcesMap, Key);
			AlwaysTrackedKeysToExecutionSourcesMap.FindOrAdd(Key).Add(PCGComponent);
		}
	}
}

void FPCGTrackingManager::RemapTracking(const IPCGGraphExecutionSource* InOldExecutionSource, IPCGGraphExecutionSource* InNewExecutionSource)
{
	auto ReplaceInMap = [InOldExecutionSource, InNewExecutionSource](TMap<FPCGSelectionKey, TSet<IPCGGraphExecutionSource*>>& InMap)
	{
		for (TPair<FPCGSelectionKey, TSet<IPCGGraphExecutionSource*>>& It : InMap)
		{
			if (It.Value.Remove(InOldExecutionSource) > 0)
			{
				It.Value.Add(InNewExecutionSource);
			}
		}
	};

	ReplaceInMap(CulledTrackedKeysToExecutionSourcesMap);
	ReplaceInMap(AlwaysTrackedKeysToExecutionSourcesMap);

	const FObjectKey OldKey = Cast<UObject>(InOldExecutionSource);
	const FObjectKey NewKey = Cast<UObject>(InNewExecutionSource);

	// If this execution source has dependencies, we transfer them.
	if (ExecutionSourcesToDependencyMap.Contains(OldKey))
	{
		TArray<FObjectKey> Temp;
		ExecutionSourcesToDependencyMap.RemoveAndCopyValue(OldKey, Temp);
		ExecutionSourcesToDependencyMap.Emplace(NewKey, std::move(Temp));
	}

	// If this execution source was a dependency to any other execution source, just remove it. New one will register itself when generating if needed.
	for (TPair<FObjectKey, TArray<FObjectKey>>& It : ExecutionSourcesToDependencyMap)
	{
		It.Value.RemoveSwap(OldKey);
	}
}

void FPCGTrackingManager::UnregisterTracking(IPCGGraphExecutionSource* InExecutionSource, const TSet<FPCGSelectionKey>* OptionalKeysToUntrack)
{
	if (!InExecutionSource)
	{
		return;
	}

	TSet<FPCGSelectionKey> KeysToRemove;
	auto RemoveAllFromMap = [InExecutionSource, &KeysToRemove](TMap<FPCGSelectionKey, TSet<IPCGGraphExecutionSource*>>& InMap)
	{
		for (auto& It : InMap)
		{
			It.Value.Remove(InExecutionSource);
			if (It.Value.IsEmpty())
			{
				KeysToRemove.Add(It.Key);
			}
		}
	};

	auto RemoveKeysFromMap = [InExecutionSource, &KeysToRemove](TMap<FPCGSelectionKey, TSet<IPCGGraphExecutionSource*>>& InMap, const TSet<FPCGSelectionKey>& SetToIterateOn)
	{
		for (const FPCGSelectionKey& KeyIt : SetToIterateOn)
		{
			if (TSet<IPCGGraphExecutionSource*>* ExecutionSourceSetPtr = InMap.Find(KeyIt))
			{
				ExecutionSourceSetPtr->Remove(InExecutionSource);
				if (ExecutionSourceSetPtr->IsEmpty())
				{
					KeysToRemove.Add(KeyIt);
				}
			}
		}
	};

	if (OptionalKeysToUntrack)
	{
		RemoveKeysFromMap(CulledTrackedKeysToExecutionSourcesMap, *OptionalKeysToUntrack);
		RemoveKeysFromMap(AlwaysTrackedKeysToExecutionSourcesMap, *OptionalKeysToUntrack);
	}
	else
	{
		RemoveAllFromMap(CulledTrackedKeysToExecutionSourcesMap);
		RemoveAllFromMap(AlwaysTrackedKeysToExecutionSourcesMap);
	}

	for (const FPCGSelectionKey& Key : KeysToRemove)
	{
		CulledTrackedKeysToExecutionSourcesMap.Remove(Key);
		AlwaysTrackedKeysToExecutionSourcesMap.Remove(Key);
	}
}

void FPCGTrackingManager::UnregisterTracking(IPCGGraphExecutionSource* InExecutionSource)
{
	if (!InExecutionSource)
	{
		return;
	}

	UnregisterTracking(InExecutionSource, nullptr);
}

bool FPCGTrackingManager::IsKeyTracked(const FPCGSelectionKey& InKey) const
{
	return CulledTrackedKeysToExecutionSourcesMap.Contains(InKey) || AlwaysTrackedKeysToExecutionSourcesMap.Contains(InKey);
}

bool FPCGTrackingManager::IsActorTracked(const AActor* InActor) const
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FPCGTrackingManager::IsActorTracked);

	TSet<FName> EmptySet;

	const FPCGSelectionKey ActorKey = FPCGSelectionKey::CreateFromObjectPtr(InActor);
	auto Matching = [&ActorKey, &EmptySet](const TPair<FPCGSelectionKey, TSet<IPCGGraphExecutionSource*>>& It) -> bool
	{
		return It.Key.IsMatching(ActorKey, EmptySet, It.Value, nullptr);
	};

	return Algo::AnyOf(CulledTrackedKeysToExecutionSourcesMap, Matching) || Algo::AnyOf(AlwaysTrackedKeysToExecutionSourcesMap, Matching);
}

void FPCGTrackingManager::ResetPartitionActorsMap()
{
	PCG::TUniqueScopeLock WriteLock(PartitionActorsMapLock);
	PartitionActorsMap.Empty();
}

void FPCGTrackingManager::RegisterDelegates()
{
	GEngine->OnLevelActorAdded().AddRaw(this, &FPCGTrackingManager::OnActorAdded);
	GEngine->OnLevelActorDeleted().AddRaw(this, &FPCGTrackingManager::OnActorDeleted);
	FCoreUObjectDelegates::OnObjectPropertyChanged.AddRaw(this, &FPCGTrackingManager::OnObjectPropertyChanged);
	FCoreUObjectDelegates::OnObjectModified.AddRaw(this, &FPCGTrackingManager::OnObjectModified);
	FCoreUObjectDelegates::OnObjectPreSave.AddRaw(this, &FPCGTrackingManager::OnObjectSaved);
	FCoreUObjectDelegates::OnPackageReloaded.AddRaw(this, &FPCGTrackingManager::OnPackageReloaded);

	UWorld* World = GetWorld();
	check(World);

	// Listen to added/removed ActorDescs to keep track of unloaded Partiton Actors
	if (UWorldPartition* WorldPartition = World->GetWorldPartition())
	{
		WorldPartition->OnActorDescInstanceAddedEvent.AddRaw(this, &FPCGTrackingManager::OnActorDescInstanceAdded);
		WorldPartition->OnActorDescInstanceRemovedEvent.AddRaw(this, &FPCGTrackingManager::OnActorDescInstanceRemoved);
	}

	if (World->PersistentLevel)
	{
		World->PersistentLevel->OnLoadedActorAddedToLevelEvent.AddRaw(this, &FPCGTrackingManager::OnActorLoaded);
		World->PersistentLevel->OnLoadedActorRemovedFromLevelEvent.AddRaw(this, &FPCGTrackingManager::OnActorUnloaded);

		if (ULevelInstanceSubsystem* LevelInstanceSubsystem = UWorld::GetSubsystem<ULevelInstanceSubsystem>(World))
		{
			LevelInstanceSubsystem->OnLevelInstancesUpdated().AddRaw(this, &FPCGTrackingManager::OnLevelInstancesUpdated);
			LevelInstanceSubsystem->OnLevelInstanceEditCancelled().AddRaw(this, &FPCGTrackingManager::OnLevelInstanceEditCancelled);
		}
	}

	if (ULandscapeSubsystem* LandscapeSubsystem = World->GetSubsystem<ULandscapeSubsystem>())
	{
		LandscapeSubsystem->OnLandscapeProxyComponentDataChanged().AddRaw(this, &FPCGTrackingManager::OnLandscapeChanged);
	}
}

void FPCGTrackingManager::UnregisterDelegates()
{
	GEngine->OnLevelActorAdded().RemoveAll(this);
	GEngine->OnLevelActorDeleted().RemoveAll(this);
	FCoreUObjectDelegates::OnObjectPropertyChanged.RemoveAll(this);
	FCoreUObjectDelegates::OnObjectModified.RemoveAll(this);
	FCoreUObjectDelegates::OnObjectPreSave.RemoveAll(this);
	FCoreUObjectDelegates::OnPackageReloaded.RemoveAll(this);

	UWorld* World = GetWorld();
	check(World);

	if (UWorldPartition* WorldPartition = World->GetWorldPartition())
	{
		WorldPartition->OnActorDescInstanceAddedEvent.RemoveAll(this);
		WorldPartition->OnActorDescInstanceRemovedEvent.RemoveAll(this);
	}

	if (World->PersistentLevel)
	{
		World->PersistentLevel->OnLoadedActorAddedToLevelEvent.RemoveAll(this);
		World->PersistentLevel->OnLoadedActorRemovedFromLevelEvent.RemoveAll(this);

		if (ULevelInstanceSubsystem* LevelInstanceSubsystem = UWorld::GetSubsystem<ULevelInstanceSubsystem>(World))
		{
			LevelInstanceSubsystem->OnLevelInstancesUpdated().RemoveAll(this);
			LevelInstanceSubsystem->OnLevelInstanceEditCancelled().RemoveAll(this);
		}
	}

	if (ULandscapeSubsystem* LandscapeSubsystem = World->GetSubsystem<ULandscapeSubsystem>())
	{
		LandscapeSubsystem->OnLandscapeProxyComponentDataChanged().RemoveAll(this);
	}
}

bool FPCGTrackingManager::ShouldDelayActor(AActor* InActor) const
{
	const bool bDisableDelayedActorRegistering = PCGTrackingManager::CVarDisableDelayedActorRegistering.GetValueOnAnyThread();
	if (!InActor->HasActorRegisteredAllComponents() && !bDisableDelayedActorRegistering)
	{
		return true;
	}

	bool bShouldDelay = false;

	// Check that whole Level Instance hierarchy is loaded
	if (ILevelInstanceInterface* LevelInstance = Cast<ILevelInstanceInterface>(InActor))
	{
		// If Level Instance isn't loaded yet it should be delayed
		if (!LevelInstance->IsLoaded() && !InActor->IsA<APackedLevelActor>())
		{
			return true;
		}
			
		PCGTrackingManager::PropagateToLevelInstanceActors(LevelInstance, [this, &bShouldDelay](AActor* InChildActor)
		{
			if(ShouldDelayActor(InChildActor))
			{
				bShouldDelay = true;
				return false;
			}
			return true;
		});
	}

	return bShouldDelay;
}

void FPCGTrackingManager::ProcessDelayedEvents()
{
	// Safeguard, we can't add delayed actors if the subsystem is not initialized
	if (!PCGSubsystem->IsInitialized() || DelayedChangedActors.IsEmpty())
	{
		return;
	}
			
	auto LocalDelayedChangedActors = MoveTemp(DelayedChangedActors);

	for (const auto& ActorToObject : LocalDelayedChangedActors)
	{
		AActor* Actor = ActorToObject.Key.ResolveObjectPtr();
		UObject* Object = ActorToObject.Value.Get<0>().ResolveObjectPtr();
		const EChangedObjectReason Reason = ActorToObject.Value.Get<1>();
		
		if (!Actor)
		{
			continue;
		}

		OnActorChanged_Internal(Actor, Object, Reason);
	}
}

void FPCGTrackingManager::OnLevelInstancesUpdated(const TArray<ILevelInstanceInterface*>& InLevelInstances)
{
	for(ILevelInstanceInterface* LevelInstance : InLevelInstances)
	{
		OnActorAdded(Cast<AActor>(LevelInstance));
	}
}

void FPCGTrackingManager::OnLevelInstanceEditCancelled(ILevelInstanceInterface* InLevelInstance, bool bInHasDiscardedChanges)
{
	if (bInHasDiscardedChanges)
	{
		OnActorAdded(Cast<AActor>(InLevelInstance));
	}
}

void FPCGTrackingManager::OnActorLoaded(AActor& InActor)
{
	// We have to make sure to not create a infinite loop
	if (PCGTrackingManager::ShouldIgnoreActor(&InActor) || InActor.GetWorld() != GetWorld())
	{
		return;
	}

	// Loaded actors should not dirty.
	OnActorAdded_Internal(&InActor, /*bShouldDirty=*/ false);
}

void FPCGTrackingManager::OnActorAdded(AActor* InActor)
{
	// We have to make sure to not create a infinite loop
	if (PCGTrackingManager::ShouldIgnoreActor(InActor) || InActor->GetWorld() != GetWorld())
	{
		return;
	}
			
	// Implementation note: We delay adding because OnActorAdded fires before an actor's properties are set,
	// so the actor is not ready for processing until the next tick.
	// Only dirty if we aren't currently inside a loading path
	OnActorAdded_Internal(InActor, /*bShouldDirty=*/ !UE::GetIsEditorLoadingPackage());
}

void FPCGTrackingManager::OnPackageReloaded(const EPackageReloadPhase InPackageReloadPhase, FPackageReloadedEvent* InPackageReloadedEvent)
{
	if (InPackageReloadPhase == EPackageReloadPhase::PrePackageFixup)
	{
		for (const auto& RepointedObjectPair : InPackageReloadedEvent->GetRepointedObjects())
		{
			if (RepointedObjectPair.Key && RepointedObjectPair.Key->IsAsset() && RepointedObjectPair.Key->IsA<UPCGGraphInterface>())
			{
				ForEachObjectOfClass(UPCGGraphInstance::StaticClass(), [OldGraphInterface = RepointedObjectPair.Key](UObject* InObj)
				{
					if (UPCGGraphInstance* GraphInstance = Cast<UPCGGraphInstance>(InObj); GraphInstance && GraphInstance->Graph == OldGraphInterface)
					{
						GraphInstance->TeardownCallbacks();
					}
				});
			}
		}
	}
	else if (InPackageReloadPhase == EPackageReloadPhase::PostPackageFixup)
	{
		TSet<UPCGGraphInstance*> GraphInstancesToRefresh;

		for (const auto& RepointedObjectPair : InPackageReloadedEvent->GetRepointedObjects())
		{
			if (RepointedObjectPair.Value && RepointedObjectPair.Value->IsAsset() && RepointedObjectPair.Value->IsA<UPCGGraphInterface>())
			{
				ForEachObjectOfClass(UPCGGraphInstance::StaticClass(), [&GraphInstancesToRefresh, NewGraphInterface = RepointedObjectPair.Value](UObject* InObj)
				{
					if (UPCGGraphInstance* GraphInstance = Cast<UPCGGraphInstance>(InObj); GraphInstance && GraphInstance->Graph == NewGraphInterface)
					{
						GraphInstancesToRefresh.Add(GraphInstance);
					}
				});
			}
		}

		for (UPCGGraphInstance* GraphInstance : GraphInstancesToRefresh)
		{
			if (GraphInstance)
			{
				GraphInstance->SetupCallbacks();
				GraphInstance->OnGraphParametersChanged(EPCGGraphParameterEvent::GraphChanged, NAME_None);
			}
		}
	}
}

void FPCGTrackingManager::OnActorDescInstanceAdded(FWorldPartitionActorDescInstance* InActorDescInstance)
{
	if (InActorDescInstance->GetActorNativeClass()->IsChildOf(APCGPartitionActor::StaticClass()))
	{
		const FPCGPartitionActorDesc* ActorDesc = static_cast<const FPCGPartitionActorDesc*>(InActorDescInstance->GetActorDesc());
		FPCGGridCellDescriptor PartitionActorRecord = { ActorDesc->GetGridDescriptor(InActorDescInstance), FIntVector3(ActorDesc->GridIndexX, ActorDesc->GridIndexY, ActorDesc->GridIndexZ)};
		if (!PartitionActorRecords.Contains(PartitionActorRecord))
		{
			PartitionActorRecords.Add(MoveTemp(PartitionActorRecord), ActorDesc->GetGuid());
		}
	}
}

void FPCGTrackingManager::OnActorDescInstanceRemoved(FWorldPartitionActorDescInstance* InActorDescInstance)
{
	if (InActorDescInstance->GetActorNativeClass()->IsChildOf(APCGPartitionActor::StaticClass()))
	{
		const FPCGPartitionActorDesc* ActorDesc = static_cast<const FPCGPartitionActorDesc*>(InActorDescInstance->GetActorDesc());
		FPCGGridCellDescriptor PartitionActorRecord = { ActorDesc->GetGridDescriptor(InActorDescInstance), FIntVector3(ActorDesc->GridIndexX, ActorDesc->GridIndexY, ActorDesc->GridIndexZ)};
		if (FGuid* FoundGuid = PartitionActorRecords.Find(PartitionActorRecord); FoundGuid && *FoundGuid == InActorDescInstance->GetGuid())
		{
			PartitionActorRecords.Remove(PartitionActorRecord);
		}
	}
}

void FPCGTrackingManager::BuildPartitionActorRecords(APCGWorldActor* PCGWorldActor, UWorldPartition* WorldPartition, TMap<FPCGGridCellDescriptor, FGuid>& OutPartitionActorRecords, TSet<FGuid>& OutInvalidPartitionActors)
{
	check(WorldPartition);
	
	FWorldPartitionHelpers::ForEachActorDescInstance<APCGPartitionActor>(WorldPartition, [PCGWorldActor, &OutPartitionActorRecords, &OutInvalidPartitionActors](const FWorldPartitionActorDescInstance* InActorDescInstance)
	{
		const FPCGPartitionActorDesc* ActorDesc = static_cast<const FPCGPartitionActorDesc*>(InActorDescInstance->GetActorDesc());
		
		// Fixup data
		if (ActorDesc->bRequiresUse2DGridFixup && PCGWorldActor)
		{
			FPCGPartitionActorDesc* NonConstActorDesc = const_cast<FPCGPartitionActorDesc*>(ActorDesc);
PRAGMA_DISABLE_DEPRECATION_WARNINGS
			NonConstActorDesc->bUse2DGrid = PCGWorldActor->bUse2DGrid;
PRAGMA_ENABLE_DEPRECATION_WARNINGS
			NonConstActorDesc->bRequiresUse2DGridFixup = false;
		}

		// Add to invalid list if we couldn't properly fixup or if it was already marked invalid
		if (ActorDesc->bInvalid)
		{
			OutInvalidPartitionActors.Add(ActorDesc->GetGuid());
		}
		else // Add to existing valid PCG Partition actors
		{
			FPCGGridCellDescriptor PartitionActorRecord = { ActorDesc->GetGridDescriptor(InActorDescInstance), FIntVector3(ActorDesc->GridIndexX, ActorDesc->GridIndexY, ActorDesc->GridIndexZ)};
			if (!OutPartitionActorRecords.Contains(PartitionActorRecord))
			{
				OutPartitionActorRecords.Add(MoveTemp(PartitionActorRecord), ActorDesc->GetGuid());
			}
		}
		return true;
	});
}

void FPCGTrackingManager::BuildPartitionActorRecords()
{
	UWorld* World = GetWorld();
	if (UWorldPartition* WorldPartition = World->GetWorldPartition())
	{
		APCGWorldActor* PCGWorldActor = PCGSubsystem->FindPCGWorldActor();

		InvalidPartitionActors.Empty();
		PartitionActorRecords.Empty();
		BuildPartitionActorRecords(PCGWorldActor, WorldPartition, PartitionActorRecords, InvalidPartitionActors);
	}
}

void FPCGTrackingManager::OnActorChanged_Recursive(AActor* InActor, UObject* InOriginatingChangeObject, const EChangedObjectReason InChangeReason)
{
	check(!DelayedChangedActors.Contains(InActor));

	// Process actors recursively
	auto OnActorChanged = [this, InOriginatingChangeObject, InChangeReason](AActor* InActor, auto&& OnActorChangedRecursive) -> void
	{
		if (InActor)
		{
			FActorPreviousData* PreviousData = ActorToPreviousDataMap.Find(InActor);
			OnObjectChanged(InActor, InChangeReason, PreviousData, InOriginatingChangeObject);
			if (PreviousData)
			{
				ActorToPreviousDataMap.Remove(InActor);
			}
		}
		
		PCGTrackingManager::PropagateToLevelInstanceActors(InActor, [this, OnActorChangedRecursive](AActor* LevelActor)
		{
			OnActorChangedRecursive(LevelActor, OnActorChangedRecursive);
			return true;
		});
	};

	OnActorChanged(InActor, OnActorChanged);
}

void FPCGTrackingManager::OnActorAdded_Internal(AActor* InActor, bool bShouldDirty)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FPCGTrackingManager::OnActorAdded);
	check(!PCGTrackingManager::ShouldIgnoreActor(InActor) && InActor->GetWorld() == GetWorld());


	if (!bShouldDirty || DelayedChangedActors.Contains(InActor))
	{
		// Nothing to do
		return;
	}

	// We delay adding because OnActorAdded fires before an actor's properties are set,
	// so the actor is not ready for processing until the next tick.
	DelayedChangedActors.Emplace(InActor, {nullptr, EChangedObjectReason::ActorAdded});
}

void FPCGTrackingManager::OnActorChanged_Internal(AActor* InActor, UObject* InOriginatingChangeObject, const EChangedObjectReason InChangeReason)
{
	// Currently delayed, return
	if (DelayedChangedActors.Contains(InActor))
	{
		return;
	}

	// Should still be delayed, add to delayed actors, return
	if (ShouldDelayActor(InActor))
	{
		DelayedChangedActors.Emplace(InActor, {InOriginatingChangeObject, InChangeReason});
		return;
	}
	
	// Call Recursive method
	OnActorChanged_Recursive(InActor, InOriginatingChangeObject, InChangeReason);
}

void FPCGTrackingManager::OnActorUnloaded(AActor& InActor)
{
	// Don't dirty on unload (to mirror the behavior in load)
	OnActorDeleted_Internal(&InActor, /*bShouldDirty=*/false);
}

void FPCGTrackingManager::OnActorDeleted(AActor* InActor)
{
	if (PCGTrackingManager::ShouldIgnoreActor(InActor) || InActor->GetWorld() != GetWorld())
	{
		return;
	}

	// Only dirty if we aren't currently inside a loading path
	OnActorDeleted_Internal(InActor, /*bShouldDirty=*/ !UE::GetIsEditorLoadingPackage());
}

void FPCGTrackingManager::OnActorDeleted_Internal(AActor* InActor, bool bShouldDirty)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(UPCGTrackingManager::OnActorDeleted_Internal);
	check(InActor && InActor->GetWorld() == GetWorld());

	if (!bShouldDirty)
	{
		// Nothing to do
		return;
	}

#if WITH_EDITOR
	PCGTrackingManager::PropagateToLevelInstanceActors(InActor, [this, bShouldDirty](AActor* LevelActor)
	{
		OnActorDeleted_Internal(LevelActor, bShouldDirty);
		return true;
	});
#endif // WITH_EDITOR

	// Notify all components that the actor has changed (was removed), but the Refresh will only happen AFTER the actor was actually removed from the world (because of delayed refresh).
	OnObjectChanged(InActor, EChangedObjectReason::ActorDeleted, /*InPreviousData=*/nullptr, /*InOriginatingObject=*/nullptr);
}

void FPCGTrackingManager::OnObjectModified(UObject* InObject)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FPCGTrackingManager::OnObjectModified);

	// Nothing to do if we track nothing
	if (CulledTrackedKeysToExecutionSourcesMap.IsEmpty() && AlwaysTrackedKeysToExecutionSourcesMap.IsEmpty())
	{
		return;
	}

	AActor* Actor = Cast<AActor>(InObject);

	// Otherwise, if it's an actor component, track it as well
	if (!Actor)
	{
		if (UActorComponent* ActorComponent = Cast<UActorComponent>(InObject))
		{
			Actor = ActorComponent->GetOwner();
		}
	}

	if (!Actor || (Actor->GetWorld() != GetWorld()))
	{
		return;
	}

#if WITH_EDITOR
	if (PCGTrackingManager::ShouldIgnoreActor(Actor))
	{
		return;
	}
#endif

	auto StorePreviousData = [this](AActor* InActor, auto&& RecursiveCall) -> void
	{
		if (!ActorToPreviousDataMap.Contains(InActor))
		{
			if (IsActorTracked(InActor))
			{
				FActorPreviousData& PreviousData = ActorToPreviousDataMap.Add(InActor);
				PreviousData.Get<0>() = PCGHelpers::GetActorBounds(InActor, /*bIgnorePCGCreatedComponents=*/false);
				PreviousData.Get<1>() = TSet<FName>(InActor->Tags);
				PreviousData.Get<2>() = FApp::GetCurrentTime();
			}

			// Also propagate the pre-change to all child actors if it is within a level instance.
			PCGTrackingManager::PropagateToLevelInstanceActors(InActor, [this, RecursiveCall](AActor* LevelActor)
			{
				RecursiveCall(LevelActor, RecursiveCall);
				return true;
			});
		}
	};

	StorePreviousData(Actor, StorePreviousData);
}

void FPCGTrackingManager::OnObjectSaved(UObject* InObject, FObjectPreSaveContext InObjectSaveContext)
{
	// Nothing to do if we track nothing
	if (!InObject || (CulledTrackedKeysToExecutionSourcesMap.IsEmpty() && AlwaysTrackedKeysToExecutionSourcesMap.IsEmpty()))
	{
		return;
	}

	// Only trigger a refresh on save for limited data classes.
	// At this point in time, We only track data tables and PCG data assets because in most cases we probably will catch other changes with OnObjectPropertyChanged.
	// This is especially important to make sure we don't trigger refresh multiple times (less a problem for PCG assets, but a big problem for data tables).
	if (!InObjectSaveContext.IsProceduralSave() && (InObject->IsA<UDataTable>() || InObject->IsA<UPCGDataAsset>() || InObject->IsA<UStaticMesh>()))
	{
		FPropertyChangedEvent Event{ nullptr };
		OnObjectChanged(InObject, EChangedObjectReason::ObjectSaved, /*InPreviousData=*/nullptr, /*InOriginatingChangeObject=*/ InObject);
	}
}

void FPCGTrackingManager::OnObjectPropertyChanged(UObject* InObject, FPropertyChangedEvent& InEvent)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FPCGTrackingManager::OnObjectPropertyChanged);

	// Nothing to do if we track nothing
	if (CulledTrackedKeysToExecutionSourcesMap.IsEmpty() && AlwaysTrackedKeysToExecutionSourcesMap.IsEmpty())
	{
		return;
	}

	const bool bValueNotInteractive = (InEvent.ChangeType != EPropertyChangeType::Interactive);
	// Special exception for actor tags, as we can't track otherwise an actor "losing" a tag
	const bool bActorTagChange = (InEvent.Property && InEvent.Property->GetFName() == GET_MEMBER_NAME_CHECKED(AActor, Tags));
	// Another special exception for texture/mesh compilation. If the InEvent is empty and the object is a texture/mesh, we ignore it.
	const bool bEventIsEmpty = (InEvent.Property == nullptr) && (InEvent.ChangeType == EPropertyChangeType::Unspecified);
	const bool bIsTextureCompilationResult = bEventIsEmpty && InObject && InObject->IsA<UTexture>()
		&& FTextureCompilingManager::Get().IsCompilingTexture(Cast<UTexture>(InObject));
	// There is no equivalent for StaticMesh to know if we are in PostCompilation, so we assume there are still some meshes to compile (including this one).
	// Might be an over-optimistic approach, might need a revisit.
	const bool bIsStaticMeshCompilationResult = bEventIsEmpty && InObject && InObject->IsA<UStaticMesh>()
		&& FStaticMeshCompilingManager::Get().GetNumRemainingMeshes() > 0;

	// First check if it is an actor
	AActor* Actor = Cast<AActor>(InObject);

	// Otherwise, if it's an actor component, track it as well
	if (!Actor)
	{
		if (UActorComponent* ActorComponent = Cast<UActorComponent>(InObject))
		{
			Actor = ActorComponent->GetOwner();
		}
	}

	if (Actor && Actor->GetWorld() != GetWorld())
	{
		return;
	}

	if (Actor && PCGTrackingManager::ShouldIgnoreActor(Actor))
	{
		return;
	}

	const bool bNoOperation = (!bValueNotInteractive && !bActorTagChange)
		|| bIsTextureCompilationResult
		|| bIsStaticMeshCompilationResult
		|| (Actor && (DelayedChangedActors.Contains(Actor)));

	if (bNoOperation)
	{
		// Don't remove it as it will be needed when the delay will be called.
		if (Actor && !(DelayedChangedActors.Contains(Actor)))
		{
			auto RemoveAll = [this](AActor* InActor, auto&& RecursiveCall) -> void
			{
				ActorToPreviousDataMap.Remove(InActor);
				PCGTrackingManager::PropagateToLevelInstanceActors(InActor, [this, RecursiveCall](AActor* LevelActor)
				{
					RecursiveCall(LevelActor, RecursiveCall);
					return true;
				});
			};

			RemoveAll(Actor, RemoveAll);
		}
		
		return;
	}

	if (Actor)
	{
		OnActorChanged_Internal(Actor, /*InOriginatingChangeObject=*/ InObject, EChangedObjectReason::ActorChanged);
	}
	else
	{
		OnObjectChanged(InObject, EChangedObjectReason::ObjectChanged, /*InPreviousData=*/nullptr, /*InOriginatingChangeObject=*/ InObject);
	}
}

void FPCGTrackingManager::OnObjectChanged(UObject* InObject, const EChangedObjectReason InChangeReason, const FActorPreviousData* InPreviousData, const UObject* InOriginatingChangeObject)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FPCGTrackingManager::OnObjectChanged);

	// Discard everything related to self for actor added/delete and changes coming from a PCG Component.
	const bool bNoRefreshOwner = InChangeReason == EChangedObjectReason::ActorAdded
		|| InChangeReason == EChangedObjectReason::ActorDeleted
		|| InChangeReason == EChangedObjectReason::PCGComponentGenerated;

	// Nothing to do if we track nothing or there is no object.
	if (!InObject || (CulledTrackedKeysToExecutionSourcesMap.IsEmpty() && AlwaysTrackedKeysToExecutionSourcesMap.IsEmpty()))
	{
		return;
	}

	// Don't react to what the PCG Component is already reacting to.
	static const TArray<const UClass*> ExcludedClasses =
	{
		UPCGComponent::StaticClass()
	};

	if (Algo::AnyOf(ExcludedClasses, [InObject](const UClass* Class) -> bool { return InObject->IsA(Class); }))
	{
		return;
	}

	const AActor* Actor = Cast<AActor>(InObject);

	ensure(!Actor || Actor->GetWorld() == GetWorld());

	TSet<FName> RemovedTags;
	if (Actor && InPreviousData && !InPreviousData->Get<1>().IsEmpty())
	{
		RemovedTags = InPreviousData->Get<1>().Difference(TSet<FName>(Actor->Tags));
	}

	FPCGSelectionKey SelectionKey = FPCGSelectionKey::CreateFromObjectPtr(InObject);
	
	TArray<FBox, TInlineAllocator<2>> Bounds;
	const FBox ActorBounds = Actor ? PCGHelpers::GetActorBounds(Actor, /*bIgnorePCGCreatedComponents=*/false) : FBox{ EForceInit::ForceInit };
	Bounds.Add(ActorBounds);
	// Also provide previous bounds if we do have previous data
	if (InPreviousData)
	{
		const FBox& PreviousBounds = InPreviousData->Get<0>();
		if (PreviousBounds.IsValid && !PreviousBounds.Equals(ActorBounds))
		{
			Bounds.Add(PreviousBounds);
		}
	}

	OnSelectionKeyChanged(SelectionKey, InOriginatingChangeObject, RemovedTags, bNoRefreshOwner, Bounds);
}

void FPCGTrackingManager::OnSelectionKeyChanged(const FPCGSelectionKey& InSelectionKey, const UObject* InOriginatingChangeObject, TArrayView<const FBox> InBounds)
{
	const UObject* ChangedObject = InSelectionKey.GetObjectFromPath();
	ensure(ChangedObject);

	const AActor* Actor = Cast<AActor>(ChangedObject);

	OnSelectionKeyChanged(InSelectionKey, InOriginatingChangeObject, {}, /*bInNoRefreshOwner=*/false, InBounds);
}

void FPCGTrackingManager::OnSelectionKeyChanged(const FPCGSelectionKey& InSelectionKey, const UObject* InOriginatingChangeObject, const TSet<FName>& InRemovedTags, bool bInNoRefreshOwner, TArrayView<const FBox> InBounds)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FPCGTrackingManager::OnSelectionKeyChanged);
		
	/** First gather all the execution sources that are tracking this key */
	TSet<IPCGGraphExecutionSource*> CulledTrackedExecutionSources;
	TSet<IPCGGraphExecutionSource*> AlwaysTrackedExecutionSources;
	TArray<FPCGSelectionKey> MatchedKeys;
	
	FPCGSelectionKey InOriginatingSelectionKey = FPCGSelectionKey::CreateFromObjectPtr(InOriginatingChangeObject);
	
	const UObject* ChangedObject = InSelectionKey.GetObjectFromPath();
	ensure(ChangedObject);

	auto Gather = [InSelectionKey, InOriginatingSelectionKey, &InRemovedTags, &MatchedKeys](const TMap<FPCGSelectionKey, TSet<IPCGGraphExecutionSource*>>& InMap, TSet<IPCGGraphExecutionSource*>& OutSet)
	{
		for (const auto& It : InMap)
		{
			if (It.Key.IsMatching(InSelectionKey, InRemovedTags, It.Value, &OutSet) || It.Key.IsMatching(InOriginatingSelectionKey, InRemovedTags, It.Value, &OutSet))
			{
				MatchedKeys.Add(It.Key);
			}
		}
	};

	Gather(CulledTrackedKeysToExecutionSourcesMap, CulledTrackedExecutionSources);
	Gather(AlwaysTrackedKeysToExecutionSourcesMap, AlwaysTrackedExecutionSources);

	// If this actor is not tracked, just early out
	if (CulledTrackedExecutionSources.IsEmpty() && AlwaysTrackedExecutionSources.IsEmpty())
	{
		return;
	}

	TArray<const UObject*, TInlineAllocator<2>> ChangedObjects = { ChangedObject };
	ChangedObjects.AddUnique(InOriginatingChangeObject);

	TOptional<FPCGDynamicTrackingPriority> ChangedObjectDynamicTrackingPriority;
	// @todo_pcg: Find a better way to get this info as this doesn't work for managed objects that were spawned under a different outer
	if (AActor* OuterActor = InOriginatingChangeObject ? InOriginatingChangeObject->GetTypedOuter<AActor>() : nullptr)
	{
		TArray<UPCGComponent*> OriginatingComponents;
		OuterActor->GetComponents<UPCGComponent>(OriginatingComponents);
		for (UPCGComponent* OriginatingComponent : OriginatingComponents)
		{
			if (!OriginatingComponent->IsCleaningUp() && OriginatingComponent->IsAnyObjectManagedByResource(ChangedObjects))
			{
				ChangedObjectDynamicTrackingPriority = OriginatingComponent->GetExecutionState().GetDynamicTrackingPriority();
				break;
			}
		}
	}

	// We discard the component if:
	//   * It is null.
	//   * It is one of the objects that changed.
	//   * We should not refresh the owner and its owner is one of the objects that changed.
	//   * The objects that changed are managed by it (safe-guard, would probably induce an infinite loop).
	//   * The objects that changed are managed by a lower tracking priority component. (lower tracking priority value means higher priority)
	//   * One of the objects that changed is ignored by its original component.
	auto ShouldDiscardComponent = [&ChangedObjects, &ChangedObjectDynamicTrackingPriority, bInNoRefreshOwner](const UPCGComponent* InComponent)
	{
		if (!InComponent
			|| ChangedObjects.Contains(InComponent)
			|| (bInNoRefreshOwner && ChangedObjects.Contains(InComponent->GetOwner()))
			|| InComponent->IsCleaningUp()
			|| InComponent->IsAnyObjectManagedByResource(ChangedObjects)
			|| (ChangedObjectDynamicTrackingPriority.IsSet() && InComponent->GetExecutionState().GetDynamicTrackingPriority() < ChangedObjectDynamicTrackingPriority.GetValue()))
		{
			return true;
		}

		const UObject* ObjectIgnored = nullptr;
		const UPCGComponent* OriginalComponent = InComponent->GetConstOriginalComponent();
		EPCGIgnoreChangeOriginReason Reason;

		if (ensure(OriginalComponent) && OriginalComponent->IsIgnoringAnyChangeOrigins(ChangedObjects, ObjectIgnored, Reason))
		{
			PCGGraphExecutionLogging::LogChangeOriginIgnoredForComponent(ObjectIgnored, InComponent, Reason);
			return true;
		}

		return false;
	};

	TSet<UPCGComponent*> DirtyComponents;

	EPCGComponentDirtyFlag DirtyFlag = EPCGComponentDirtyFlag::Actor;
	if (ChangedObject->IsA<ALandscapeProxy>())
	{
		DirtyFlag = DirtyFlag | EPCGComponentDirtyFlag::Landscape;
	}

	{
		TRACE_CPUPROFILER_EVENT_SCOPE(FPCGTrackingManager::OnObjectChanged::AlwaysTrackedUpdate);

		for (IPCGGraphExecutionSource* ExecutionSource : AlwaysTrackedExecutionSources)
		{
			UPCGComponent* PCGComponent = Cast<UPCGComponent>(ExecutionSource);
			// @todo_pcg: support execution source
			if (ShouldDiscardComponent(PCGComponent))
			{
				continue;
			}

			// Don't mark "Owner changed" if the change originate from a PCG Component. It will be delegated to the ClearCacheForActor.
			// It is necessary to avoid infine loops when there are multiple PCG components on one actor, and one component was generated.
			const bool bOwnerChanged = (PCGComponent->GetOwner() == ChangedObject) && (!InOriginatingChangeObject || !InOriginatingChangeObject->IsA<UPCGComponent>());
			bool bShouldDirty = bOwnerChanged || (PCGComponent->ShouldTrackLandscape() && ChangedObject->IsA<ALandscapeProxy>());

			// Since when we clear the cache for a settings, we clear it all, it's only necessary to do it once on the original component. And we will dirty all the local components (with dirty dispatch)
			if (!DirtyComponents.Contains(PCGComponent))
			{
				// Technically, a key that is always tracked can also be culled tracked, so maybe having an intersection test here to not
				// dirty components that culled tracked and don't intersect with the component would be more efficient.
				// In practice, it's mostly relevent for partitioned graphs and we will dirty all the locals anyway.
				bShouldDirty |= ClearCacheForKeys(MatchedKeys, PCGComponent, /*bIntersect=*/true, InOriginatingChangeObject);
				if (bShouldDirty)
				{
					PCGComponent->DirtyGenerated(DirtyFlag, /*bDispatchToLocalComponents=*/true);
					DirtyComponents.Add(PCGComponent);
				}
			}
		}
	}

	if (!CulledTrackedExecutionSources.IsEmpty())
	{
		// Then do an octree find to get all components that intersect with this actor.
		// If the actor has moved, we also need to find components that intersected with it before
		// We first do it for non-partitioned, then we do it for partitioned
		auto UpdateNonPartitioned = [this, &DirtyComponents, ChangedObject, CulledTrackedExecutionSources, &InRemovedTags, DirtyFlag, InOriginatingChangeObject, bInNoRefreshOwner, &MatchedKeys, &ShouldDiscardComponent](const FPCGExecutionSourceRef& ExecutionSourceRef, const FBox& InBounds) -> void
		{
			TRACE_CPUPROFILER_EVENT_SCOPE(FPCGTrackingManager::OnObjectChanged::UpdateNonPartitioned);

			if (UPCGComponent* PCGComponent = Cast<UPCGComponent>(ExecutionSourceRef.ExecutionSource))
			{
				// Don't dirty if the component was already dirtied, not tracked, the origin of the change or its owner is the changed actor and we should not refresh.
				if (DirtyComponents.Contains(PCGComponent) ||
					!CulledTrackedExecutionSources.Contains(PCGComponent) ||
					ShouldDiscardComponent(PCGComponent))
				{
					return;
				}

				bool bShouldDirty = PCGComponent->ShouldTrackLandscape() && ChangedObject->IsA<ALandscapeProxy>();
				bShouldDirty |= ClearCacheForKeys(MatchedKeys, PCGComponent, /*bIntersect=*/true, InOriginatingChangeObject);
				if (bShouldDirty)
				{
					PCGComponent->DirtyGenerated(DirtyFlag);
					DirtyComponents.Add(PCGComponent);
				}
			}
		};

		// For partitioned, we first need check if the original component intersect with the bounds, then forward the dirty call only to locals that intersect with the bounds.
		// Note: CurrentActorBoundsPtr is passed by reference because it will be modified between lambda calls (cf comment above).
		auto UpdatePartitioned = [this, &DirtyComponents, ChangedObject, CulledTrackedExecutionSources, &InRemovedTags, DirtyFlag, InOriginatingChangeObject, bInNoRefreshOwner, &MatchedKeys, &ShouldDiscardComponent](const FPCGExecutionSourceRef& ExecutionSourceRef, const FBox& InBounds)  -> void
		{
			TRACE_CPUPROFILER_EVENT_SCOPE(FPCGTrackingManager::OnObjectChanged::UpdatePartitioned);

			if (UPCGComponent* PCGComponent = Cast<UPCGComponent>(ExecutionSourceRef.ExecutionSource))
			{
				// Don't dirty if the component is not tracked, the origin of the change or its owner is the changed actor and we should not refresh.
				// We can "re-dirty" it because changes can impact different local components, from the same
				// original component.
				if (!CulledTrackedExecutionSources.Contains(PCGComponent) ||
					ShouldDiscardComponent(PCGComponent))
				{
					return;
				}

				const FBox ComponentBounds = ExecutionSourceRef.Bounds.GetBox();
				const bool bIntersect = InBounds.Intersect(ComponentBounds);
				if (!bIntersect)
				{
					return;
				}

				const FBox Overlap = InBounds.Overlap(ComponentBounds);
				bool bShouldDirty = PCGComponent->ShouldTrackLandscape() && ChangedObject->IsA<ALandscapeProxy>();
				bShouldDirty |= ClearCacheForKeys(MatchedKeys, PCGComponent, /*bIntersect=*/true, InOriginatingChangeObject);
				bool bWasDirtied = false;

				// Since when we clear the cache for a settings, we clear it all, it's only necessary to do it once on the original component, then only dirty the local that intersects.
				if (bShouldDirty)
				{
					ForAllIntersectingPartitionActors(Overlap, [ChangedObject, Component = PCGComponent, &bWasDirtied, DirtyFlag, InOriginatingChangeObject](APCGPartitionActor* InPartitionActor) -> void
						{
							if (UPCGComponent* LocalComponent = InPartitionActor->GetLocalComponent(Component))
							{
								bWasDirtied = true;
								LocalComponent->DirtyGenerated(DirtyFlag);
							}
						});
				}

				if (bWasDirtied)
				{
					// Don't dispatch
					PCGComponent->DirtyGenerated(DirtyFlag, /*bDispatchToLocalComponents=*/false);
					DirtyComponents.Add(PCGComponent);
				}
			}
		};

		// Gather for all bounds
		for (const FBox& Bounds : InBounds)
		{
			NonPartitionedOctree.FindElementsWithBoundsTest(Bounds, [&Bounds, &UpdateNonPartitioned](const FPCGExecutionSourceRef& ExecutionSourceRef) { UpdateNonPartitioned(ExecutionSourceRef, Bounds); });
			PartitionedOctree.FindElementsWithBoundsTest(Bounds, [&Bounds, &UpdatePartitioned](const FPCGExecutionSourceRef& ExecutionSourceRef) { UpdatePartitioned(ExecutionSourceRef, Bounds); });
		}
	}

	// Finally, dirty all components that always track this actor that are not yet notified.

	// If it is a landscape and we should discard the refresh, early out.
	bool bIsInEditingMode = false;
	const ALandscapeProxy* Landscape = Cast<ALandscapeProxy>(ChangedObject);
	if (PCGTrackingManager::ShouldDiscardLandscapeRefresh(Landscape, bIsInEditingMode, bIsCurrentlyExitingLandscapeEditMode))
	{
		// If we are in editing, keep track of all the dirtied landscape to refresh them when we exit.
		if (bIsInEditingMode)
		{
			DirtiedLandscapes.AddUnique(Landscape);
		}

		return;
	}

	ULevelInstanceSubsystem* LevelInstanceSubsystem = GetWorld()->GetSubsystem<ULevelInstanceSubsystem>();
	const UPCGComponent* OriginatingComponent = Cast<const UPCGComponent>(InOriginatingChangeObject);

	// And refresh all dirtied components
	for (UPCGComponent* Component : DirtyComponents)
	{
		if (!ensure(Component))
		{
			continue;
		}

		// This part checks if the change originates from a PCG Component. If so, we check the dirty component has no more other PCG dependencies.
		// In that case we can proceed for the refresh, otherwise early out, this will be woken up by another dependency change.
		if (OriginatingComponent)
		{
			if (TArray<FObjectKey>* Dependencies = ExecutionSourcesToDependencyMap.Find(Component))
			{
				Dependencies->RemoveSwap(OriginatingComponent);
				if (Dependencies->IsEmpty())
				{
					ExecutionSourcesToDependencyMap.Remove(Component);
				}
				else
				{
					continue;
				}
			}
		}

		const bool bOwnerHasChanged = Component->GetOwner() == ChangedObject;

		if ((!bInNoRefreshOwner || !bOwnerHasChanged) && (!Component->bOnlyTrackItself || bOwnerHasChanged))
		{
			const AActor* Actor = Cast<AActor>(ChangedObject);

			// When an object changes, we need to make sure that we don't trigger a refresh on PCG components that are "higher" in the
			// level hierarchy, otherwise we will end up generating in the Level Instance level, which is wrong.
			// Note that in some instances (e.g. when something happens at the Level Instance level) we need to make sure that the
			// PCG components higher-up are properly updated, hence the level instance depth
			if (LevelInstanceSubsystem && Actor)
			{
				// Immediate Level Instance Parent (Actor)
				const ILevelInstanceInterface* ActorLevelInstance = LevelInstanceSubsystem->GetParentLevelInstance(Actor);

				// Immediate Level Instance Parent (PCG Component)
				const ILevelInstanceInterface* ComponentLevelInstance = LevelInstanceSubsystem->GetParentLevelInstance(Component->GetOwner());
								
				// Is the Actor under a Level Instance that is the same or under the Components owning Level Instance
				bool bActorLevelInstanceInComponentLevelInstanceHierarchy = false;

				// Go up Level Instance hierarchy for Actor and see if we are part of the Component's level instance hierarchy, stop if we find an Editing Level instance as we don't want to impact top level 
				// Components from an editing level instance
				if (ComponentLevelInstance)
				{
					LevelInstanceSubsystem->ForEachLevelInstanceAncestors(Actor, [ComponentLevelInstance, &bActorLevelInstanceInComponentLevelInstanceHierarchy](const ILevelInstanceInterface* Ancestor)
					{
						if (Ancestor == ComponentLevelInstance)
						{
							bActorLevelInstanceInComponentLevelInstanceHierarchy = true;
							return false; // stop iterating
						}

						return !Ancestor->IsEditing();
					});
				}
				
				// Actor in same level instance as Component or under the Components Level instance
				if (bActorLevelInstanceInComponentLevelInstanceHierarchy)
				{
					// Allow update if Component is inside Editing level instance or if it is only in preview mode (generates transient data because it is in a non editing Level instance)
					if (!ComponentLevelInstance->IsEditing() && Component->GetEditingMode() != EPCGEditorDirtyMode::Preview)
					{
						continue;
					}
				} // Allow update of Component from a Editing Level instance contained actor if the Component being refreshed is in preview mode and not itself in a Level Instance
				else if (Actor->IsInEditLevelInstanceHierarchy() && (Component->GetEditingMode() != EPCGEditorDirtyMode::Preview || ComponentLevelInstance != nullptr))
				{
					continue;
				}
				// If ComponentLevelInstance is non-null and Actor Level instance isn't in its hierarchy then skip it
				else if (ActorLevelInstance && ComponentLevelInstance != nullptr)
				{
					continue;
				}
			}

			Component->Refresh();
		}
	}
}

void FPCGTrackingManager::OnLandscapeChanged(ALandscapeProxy* InLandscape, const FLandscapeProxyComponentDataChangedParams& InChangeParams)
{
	if (!InLandscape)
	{
		return;
	}

	if (PCGTrackingManager::CVarLandscapeRefreshTimeDelay.GetValueOnAnyThread() > 0)
	{
		LastLandscapeDirtyTime = FApp::GetCurrentTime();
		DelayedModifiedLandscapes.AddUnique(InLandscape);
	}
	else
	{
		ApplyLandscapeChanges(InLandscape);
	}
}

void FPCGTrackingManager::ApplyLandscapeChanges(ALandscapeProxy* InLandscape)
{
	if (!InLandscape)
	{
		return;
	}

	OnObjectChanged(InLandscape, EChangedObjectReason::ActorChanged, /*InPreviousData=*/nullptr, InLandscape);
}

void FPCGTrackingManager::OnPCGGraphStartsGenerating(IPCGGraphExecutionSource* InExecutionSource)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FPCGTrackingManager::OnPCGGraphStartsGenerating);

	if (!PCGTrackingManager::IsValidExecutionSource(InExecutionSource) || PCGTrackingManager::CVarDisablePCGDataInterdependencyOptimization.GetValueOnAnyThread())
	{
		return;
	}

	// @todo_pcg: support execution source
	UPCGComponent* PCGComponent = Cast<UPCGComponent>(InExecutionSource);
	if (!PCGComponent)
	{
		return;
	}

	// When a graph starts generating, look for component that depends on it and keep a count.
	// When this graph will be done generating, we'll trigger a dependency generation. But if multiple graphs are generated at the same time and 
	// they all contribute to the same dependency, we'll trigger the dependency only when all the graphs are done generating
	// We only need to gather components that depends on PCG Data, because other dependency changes will be caught by other engine callbacks (such as OnObjectPropertyChanged)
	TSet<IPCGGraphExecutionSource*> TrackedExecutionSources;
	TSet<FName> RemovedTags;

	const FBox ExecutionSourceBounds = InExecutionSource->GetExecutionState().GetBounds();

	auto IsKeyTrackingPCGData = [](const FPCGSelectionKey& InKey) { return InKey.OptionalExtraDependency && InKey.OptionalExtraDependency->IsChildOf(UPCGComponent::StaticClass()); };

	AActor* Actor = PCGComponent->GetOwner();
	const FPCGSelectionKey ActorKey = FPCGSelectionKey::CreateFromObjectPtr(Actor);

	for (TPair<FPCGSelectionKey, TSet<IPCGGraphExecutionSource*>>& It : CulledTrackedKeysToExecutionSourcesMap)
	{
		if (!IsKeyTrackingPCGData(It.Key))
		{
			continue;
		}

		TSet<IPCGGraphExecutionSource*> TempTrackedExecutionSources;
		It.Key.IsMatching(ActorKey, RemovedTags, It.Value, &TempTrackedExecutionSources);

		// Removing all components that aren't intersecting with it, since it won't contribute to refresh
		for (IPCGGraphExecutionSource* TrackedExecutionSource : TempTrackedExecutionSources)
		{
			if (UPCGComponent* TrackedComponent = Cast<UPCGComponent>(TrackedExecutionSource))
			{
				if (ensure(TrackedExecutionSource) && TrackedComponent->GetOwner() && PCGHelpers::GetActorBounds(TrackedComponent->GetOwner(), /*bIgnorePCGCreatedComponents=*/false).Intersect(ExecutionSourceBounds))
				{
					TrackedExecutionSources.Add(TrackedExecutionSource);
				}
			}
		}
	}

	for (TPair<FPCGSelectionKey, TSet<IPCGGraphExecutionSource*>>& It : AlwaysTrackedKeysToExecutionSourcesMap)
	{
		if (!IsKeyTrackingPCGData(It.Key))
		{
			continue;
		}

		It.Key.IsMatching(ActorKey, RemovedTags, It.Value, &TrackedExecutionSources);
	}

	if (UObject* InExecutionSourceObject = Cast<UObject>(InExecutionSource); ensure(InExecutionSource))
	{
		for (IPCGGraphExecutionSource* TrackedExecutionSource : TrackedExecutionSources)
		{
			// Don't have a dependency on itself.
			if (!TrackedExecutionSource || TrackedExecutionSource == InExecutionSource)
			{
				continue;
			}

			UPCGComponent* TrackedComponent = Cast<UPCGComponent>(TrackedExecutionSource);
			// If the tracked component is currently ignoring the refresh from InComponent, don't add to the dependencies
			if (TrackedComponent && TrackedComponent->IsIgnoringChangeOrigin(Actor))
			{
				continue;
			}

			if (UObject* ExecutionSourceObject = Cast<UObject>(TrackedExecutionSource); ensure(ExecutionSourceObject))
			{
				TArray<FObjectKey>& CurrentDependencies = ExecutionSourcesToDependencyMap.FindOrAdd(ExecutionSourceObject);
				CurrentDependencies.AddUnique(InExecutionSourceObject);
			}
		}
	}
}

void FPCGTrackingManager::OnPCGGraphCancelled(IPCGGraphExecutionSource* InExecutionSource)
{
	if (!InExecutionSource)
	{
		return;
	}

	if (UObject* InExecutionSourceObject = Cast<UObject>(InExecutionSource); ensure(InExecutionSourceObject))
	{
		TArray<FObjectKey> Keys;
		ExecutionSourcesToDependencyMap.GetKeys(Keys);
		for (const FObjectKey& Key : Keys)
		{
			TArray<FObjectKey>& Value = ExecutionSourcesToDependencyMap[Key];
			Value.Remove(InExecutionSourceObject);
			if (Value.IsEmpty())
			{
				ExecutionSourcesToDependencyMap.Remove(Key);
			}
		}
	}
}

void FPCGTrackingManager::OnPCGGraphGeneratedOrCleaned(IPCGGraphExecutionSource* InExecutionSource)
{
	if (!PCGTrackingManager::IsValidExecutionSource(InExecutionSource))
	{
		return;
	}

	// @todo_pcg: support execution source
	if (UPCGComponent* PCGComponent = Cast<UPCGComponent>(InExecutionSource))
	{
		OnObjectChanged(PCGComponent->GetOwner(), EChangedObjectReason::PCGComponentGenerated, /*InPreviousData=*/nullptr, PCGComponent);
	}
}

bool FPCGTrackingManager::ClearCacheForKeys(const TArray<FPCGSelectionKey>& InKeys, const IPCGGraphExecutionSource* InExecutionSource, const bool bIntersect, const UObject* InOriginatingChange) const
{
	check(InExecutionSource);

	// @todo_pcg: support execution source
	const UPCGComponent* PCGComponent = Cast<UPCGComponent>(InExecutionSource);
	if (!PCGComponent)
	{
		return false;
	}

	bool bShouldDirty = PCGComponent && PCGComponent->ShouldTrackLandscape() && InOriginatingChange && InOriginatingChange->IsA<ALandscapeProxy>();
	
	auto ClearCache = [this, InOriginatingChange, bIntersect, &bShouldDirty](const FPCGSelectionKey& Key, const FPCGSettingsAndCulling& SettingsAndCulling)
	{
		if (!SettingsAndCulling.Key.IsValid() || (SettingsAndCulling.Value && !bIntersect))
		{
			return;
		}

		// Extra care if the change originates from a PCGComponent. Only dirty if we are tracking a PCG component.
		if (InOriginatingChange && InOriginatingChange->IsA<UPCGComponent>()
			&& (!Key.OptionalExtraDependency || !Key.OptionalExtraDependency->IsChildOf(UPCGComponent::StaticClass())))
		{
			return;
		}

		bShouldDirty = true;
		const UPCGSettings* Settings = SettingsAndCulling.Key.Get();
		PCGSubsystem->CleanFromCache(Settings->GetElement().Get(), Settings);
	};

	for (const FPCGSelectionKey& Key : InKeys)
	{
		PCGComponent->ApplyToEachSettings(Key, ClearCache);
	}

	return bShouldDirty;
}

void FPCGTrackingManager::NotifyLandscapeEditModeExited()
{
	bIsCurrentlyExitingLandscapeEditMode = true;
	// When the landscape edit mode is exited, force the refresh on all modified/dirtied landscapes.
	for (TObjectKey<ALandscapeProxy> Landscape : DelayedModifiedLandscapes)
	{
		DirtiedLandscapes.AddUnique(Landscape);
	}

	DelayedModifiedLandscapes.Empty();

	for (TObjectKey<ALandscapeProxy> Landscape : DirtiedLandscapes)
	{
		ApplyLandscapeChanges(Landscape.ResolveObjectPtr());
	}

	DirtiedLandscapes.Empty();

	bIsCurrentlyExitingLandscapeEditMode = false;
}
#endif // WITH_EDITOR
