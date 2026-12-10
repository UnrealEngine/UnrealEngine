// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "InstancedActorsSubsystem.h"
#include "InstancedActorsManager.h"
#include "InstancedActorsModifierVolume.h"
#include "InstancedActorsModifierVolumeComponent.h"
#include "InstancedActorsDebug.h"
#include "InstancedActorsData.h"
#include "InstancedActorsSettingsTypes.h"
#include "InstancedActorsSettings.h"
#include "ActorPartition/ActorPartitionSubsystem.h"
#include "Algo/Find.h"
#include "Algo/Heapify.h"
#include "Algo/HeapPush.h"
#include "Algo/HeapRemoveAt.h"
#include "Algo/IndexOf.h"
#include "DataRegistry.h"
#include "DataRegistrySubsystem.h"
#include "Engine/Engine.h"
#include "Engine/Level.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Mass/ArchetypeCompositionTypes.h"
#include "Mass/EntityManager.h"
#include "Mass/ObserverManager.h"
#include "MassEntitySubsystem.h"
#include "Misc/ReverseIterate.h"
#include "VisualLogger/VisualLogger.h"
#include "Templates/UnrealTemplate.h"
#include <limits>

#if WITH_EDITOR
#include "Editor.h"
#include "Logging/MessageLog.h"
#include "Misc/ArchiveMD5.h"
#include "Misc/UObjectToken.h"
#include "UObject/UObjectIterator.h"
#endif // WITH_EDITOR

#include UE_INLINE_GENERATED_CPP_BY_NAME(InstancedActorsSubsystem)


namespace InstancedActorsCVars
{
	float MaxDeferSpawnEntitiesTimePerTick = 0.0015f;
	FAutoConsoleVariableRef CVarMaxDeferSpawnEntitiesTimePerTick(
		TEXT("IA.DeferSpawnEntities.MaxTimePerTick"),
		MaxDeferSpawnEntitiesTimePerTick,
		TEXT("Time budget in seconds per tick, applied separately to deferred entity spawning and scheduled injected instance work. ")
		TEXT("Checked after each manager, so one manager can exceed the budget. Remaining requests continue next tick. Infinity = Unbounded."),
		ECVF_Default);

	float ManagerHashGridSize = 500.0f;
	FAutoConsoleVariableRef CVarManagerHashGridSize(
		TEXT("IA.ManagerHashGridSize"),
		ManagerHashGridSize,
		TEXT("The THierarchicalHashGrid2D cell size for managers"),
		ECVF_Default);

	float ModifierVolumeHashGridSize = 500.0f;
	FAutoConsoleVariableRef CVarModifierVolumeHashGridSize(
		TEXT("IA.ModifierVolumeHashGridSize"),
		ModifierVolumeHashGridSize,
		TEXT("The THierarchicalHashGrid2D cell size for modifier volumes"),
		ECVF_Default);

	int32 RuntimeEnforceActorClassSettingsPresence = 0;
	FAutoConsoleVariableRef CVarRuntimeEnforceActorClassSettingsPresence(
		TEXT("IA.RuntimeEnforceActorClassSettingsPresence"),
		RuntimeEnforceActorClassSettingsPresence,
		TEXT("The error severity to use when no FInstancedActorsClassSettingsBase are found for a given ActorClass (or any of it's superclasses) in the ActorClassSettingsRegistry")
		TEXT("at runtime. Useful for ensuring unknown / unoptimized actor classes aren't being unexpectedly instanced.")
		TEXT("0 = No error, ActorClass's are not required to be be present in ActorClassSettingsRegistry at all.")
		TEXT("1 = Log an error, continue to instance ActorClass regardless.")
		TEXT("2 = Ensure (log stack trace and break debugger)."),
		ECVF_Default);

	int32 EditorEnforceActorClassSettingsPresence = 1;
	FAutoConsoleVariableRef CVarEditorEnforceActorClassSettingsPresence(
		TEXT("IA.EditorEnforceActorClassSettingsPresence"),
		EditorEnforceActorClassSettingsPresence,
		TEXT("The error severity to use when no FInstancedActorsClassSettingsBase are found for a given ActorClass (or any of it's superclasses) in the ActorClassSettingsRegistry")
		TEXT("when instancing actors in the editor. Useful for ensuring unknown / unoptimized actor classes aren't being unexpectedly instanced.")
		TEXT("0 = No error, ActorClass's are not required to be be present in ActorClassSettingsRegistry at all.")
		TEXT("1 = Log a message log warning, continue to instance ActorClass regardless.")
		TEXT("2 = Log a message log error, skip instancing ActorClass.")
		TEXT("3 = Ensure (log stack trace and break debugger), log a message log error, skip instancing ActorClass."),
		ECVF_Default);

#if WITH_EDITOR
	static TAutoConsoleVariable<int32> CVarRefreshSettings(
		TEXT("IA.RefreshSettings"),
		0,
		TEXT("Refresh Settings"),
		ECVF_Default
	);
#endif
}

#if WITH_EDITOR
namespace UE::InstancedActors
{
	static FGuid MakeManagerGridGuid(FName ManagerGrid)
	{
		FArchiveMD5 ArMD5;
		ArMD5 << ManagerGrid;
		return ArMD5.GetGuidFromHash();
	}
}
#endif

//-----------------------------------------------------------------------------
// UInstancedActorsSubsystem
//-----------------------------------------------------------------------------
UInstancedActorsSubsystem::UInstancedActorsSubsystem()
{
	SettingsType = FInstancedActorsSettings::StaticStruct();
	InstancedActorsManagerClass = AInstancedActorsManager::StaticClass();
}

UInstancedActorsSubsystem* UInstancedActorsSubsystem::Get(UObject* WorldContextObject)
{
	if (UWorld* World = GEngine->GetWorldFromContextObject(WorldContextObject, EGetWorldErrorMode::LogAndReturnNull))
	{
		return UE::InstancedActors::Utils::GetInstancedActorsSubsystem(*World);
	}

	return nullptr;
}

UInstancedActorsSubsystem& UInstancedActorsSubsystem::GetChecked(UObject* WorldContextObject)
{
	UWorld* World = GEngine->GetWorldFromContextObject(WorldContextObject, EGetWorldErrorMode::Assert);
	check(World);
	UInstancedActorsSubsystem* Subsystem = UE::InstancedActors::Utils::GetInstancedActorsSubsystem(*World);
	check(Subsystem);
	return *Subsystem;
}

bool UInstancedActorsSubsystem::ShouldCreateSubsystem(UObject* Outer) const
{
	if (Super::ShouldCreateSubsystem(Outer) && Outer)
	{
		if (UWorld* World = Outer->GetWorld())
		{
#if WITH_EDITOR
			// we don't want to create subsystems for Editor worlds while PIE is active
			// This wouldn't happen in normal world lifecycle, but can happen if FSubsystemCollectionBase::ActivateExternalSubsystem
			// is used (it adds an instance of a given subsystem class to ALL worlds) - for example by GameFeatureActions.
			if (GEditor && GEditor->IsPlayingSessionInEditor() && World->WorldType == EWorldType::Editor)
			{
				return false;
			}
#endif // WITH_EDITOR

			// we only ever want to have a single instance of this subsystem. Attempting to add multiple
			// instances can be a result of subsystem adding game feature actions.
			return World->GetSubsystemBase(GetClass()) == nullptr;
		}
	}
	return false;
}

void UInstancedActorsSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);

	TRACE_CPUPROFILER_EVENT_SCOPE(UInstancedActorsSubsystem Initialize);

	ActorPartitionSubsystem = Collection.InitializeDependency<UActorPartitionSubsystem>();

	DataRegistrySubsystem = UDataRegistrySubsystem::Get();
	check(IsValid(DataRegistrySubsystem));

	ProjectSettings = GetDefault<UInstancedActorsProjectSettings>();
	check(IsValid(ProjectSettings));

	ManagersHashGrid = FManagersHashGridType(InstancedActorsCVars::ManagerHashGridSize);
	// Avoid rounding into a coarser grid level
	const uint32 ManagerCellGridSize = FMath::RoundUpToPowerOfTwo(uint32(FMath::Max(1, ProjectSettings->GridSize)));
	ManagerCellsHashGrid = FManagersHashGridType(float(ManagerCellGridSize));
	ModifierVolumesHashGrid = FModifierVolumesHashGridType(InstancedActorsCVars::ModifierVolumeHashGridSize);

#if WITH_EDITOR
	// the cvar is process-wide: every live subsystem binds its own handler, which refreshes the data it owns
	RefreshSettingsHandle = InstancedActorsCVars::CVarRefreshSettings.AsVariable()->OnChangedDelegate().AddUObject(this, &UInstancedActorsSubsystem::HandleRefreshSettings);
#endif

	UWorld* World = GetWorld();
	check(World);

	UMassEntitySubsystem* EntitySubsystem = Collection.InitializeDependency<UMassEntitySubsystem>();
	check(EntitySubsystem);
	EntityManager = EntitySubsystem->GetMutableEntityManager().AsShared();

	// As playlist GFP's are initialized after main map load, we account for latent subsystem creation here by registering any existing
	// AInstancedActorsModifierVolume's and AInstancedActorsManager's that may already have loaded before subsystem creation.

	// Collect existing modifier volumes, calling AInstancedActorsModifierVolume::OnAddedToSubsystem to inform them of latent addition 
	// to this subsystem
	//
	// Note: Modifiers *must* be collected before managers, to ensure managers can then retrieve these modifiers in 
	// AInstancedActorsManager::OnAddedToSubsystem, providing managers an opportunity to run optimized pre-entity-spawning modifiers.
	for (TActorIterator<AInstancedActorsModifierVolume> ModifierVolumeIt(World); ModifierVolumeIt; ++ModifierVolumeIt)
	{
		AInstancedActorsModifierVolume* ModifierVolume = *ModifierVolumeIt;
		check(ModifierVolume);

		// only volumes that have already begun play register here: those that found no subsystem in their BeginPlay, and those held by
		// another subsystem, which migrate; TryRegisterWithSubsystem skips the rest: their bounds are stale until BeginPlay's UpdateBounds
		// (on clients Extent has only just replicated), and they register themselves there
		UInstancedActorsModifierVolumeComponent* ModifierVolumeComponent = ModifierVolume->GetModifierVolumeComponent();
		check(ModifierVolumeComponent);
		ModifierVolumeComponent->TryRegisterWithSubsystem(this);
	}

	// Collect existing managers, calling AInstancedActorsManager::OnAddedToSubsystem to inform them of latent addition to this subsystem
	for (TActorIterator<AInstancedActorsManager> ManagerIt(World); ManagerIt; ++ManagerIt)
	{
		AInstancedActorsManager* Manager = *ManagerIt;
		check(Manager);
		// we only care about managers that have already begun play and missed their chance to registered in their BeginPlay
		if (Manager->HasActorBegunPlay())
		{
			Manager->TryRegisterWithSubsystem(this);
		}
	}

	// InstancedActors rely on Mass LOD subsystem, and we expect some specific configuration to work properly
	const UMassLODSubsystem* LODSubsystem = Collection.InitializeDependency<UMassLODSubsystem>();
	if (ensureMsgf(LODSubsystem, TEXT("InstancedActors require MassLODSubsystem's existence to function properly")))
	{
		UE_CLOGF(LODSubsystem->IsUsingPlayerPawnLocationInsteadOfCamera() == false
			, LogInstancedActors, Log, "Using Player's camera location for instanced actors LOD calculations - this can skew the LOD calculations in non-FPP games.");
	}

	// Note that we're using GetClass() rather than StaticClass() to work as expected for child-classes as well.
	// Child class can always override the traits registered this way.
	UE::Mass::Subsystems::RegisterSubsystemType(EntityManager.ToSharedRef(), GetClass(), UE::Mass::FSystemTypeTraits::Make<UInstancedActorsSubsystem>());
}

void UInstancedActorsSubsystem::Deinitialize()
{
#if WITH_EDITOR
	InstancedActorsCVars::CVarRefreshSettings.AsVariable()->OnChangedDelegate().Remove(RefreshSettingsHandle);
	RefreshSettingsHandle.Reset();
#endif

	Super::Deinitialize();

	TRACE_CPUPROFILER_EVENT_SCOPE(UInstancedActorsSubsystem Deinitialize);

	// Super marks the subsystem uninitialized before cleanup can call back into registration
	TArray<TWeakObjectPtr<AInstancedActorsManager>> ManagersToDetach;
	ManagersToDetach.Reserve(Managers.Num());
	for (const TWeakObjectPtr<AInstancedActorsManager>& Manager : Managers)
	{
		ManagersToDetach.Add(Manager);
	}

	// Detaching a manager changes the registration list
	for (const TWeakObjectPtr<AInstancedActorsManager>& WeakManager : ManagersToDetach)
	{
		if (AInstancedActorsManager* Manager = WeakManager.Get())
		{
			Manager->OnSubsystemDeinitializing(*this);
		}
	}
	Managers.Empty();

	// Managers detach first: OnSubsystemDeinitializing drops their modifier volumes, which empties each volume's manager list
	TArray<TWeakObjectPtr<UInstancedActorsModifierVolumeComponent>> ModifierVolumesToDetach;
	ModifierVolumesToDetach.Reserve(ModifierVolumes.Num());
	for (const TWeakObjectPtr<UInstancedActorsModifierVolumeComponent>& ModifierVolume : ModifierVolumes)
	{
		ModifierVolumesToDetach.Add(ModifierVolume);
	}
	// Detaching a volume removes its slot from ModifierVolumes
	for (const TWeakObjectPtr<UInstancedActorsModifierVolumeComponent>& WeakModifierVolume : ModifierVolumesToDetach)
	{
		if (UInstancedActorsModifierVolumeComponent* ModifierVolume = WeakModifierVolume.Get())
		{
			ModifierVolume->UnregisterFromSubsystem(this);
		}
	}
	ModifierVolumes.Empty();
	ModifierVolumesHashGrid.Reset();
	ManagerCellLocations.Reset();
#if WITH_INSTANCEDACTORS_DEBUG
	DebugModifierVolumeBounds.Reset();
#endif
	PendingManagersToSpawnEntities.Reset();
	PendingSpawnIndices.Reset();
	ManagersWithPendingInjectedInstanceWork.Reset();
	PendingSpawnHead = 0;
	BlockedSpawnDrainCount = 0;

	EntityManager.Reset();
	ExemplarActors.Reset();

	if (IsValid(ExemplarActorWorld))
	{
		ExemplarActorWorld->DestroyWorld(/*bInformEngineOfWorld*/false);
	}
}

void UInstancedActorsSubsystem::Tick(float DeltaTime)
{
	// Spawn entities for pending managers added in RequestDeferredSpawnEntities
	ExecutePendingDeferredSpawnEntitiesRequests(/*StopAfterSeconds*/InstancedActorsCVars::MaxDeferSpawnEntitiesTimePerTick);
	ExecutePendingDeferredInjectedInstanceWork();
}

bool UInstancedActorsSubsystem::RequestDeferredInjectedInstanceWork(AInstancedActorsManager& Manager)
{
	check(IsInGameThread());
	if (!IsInitialized() || !IsValid(&Manager))
	{
		return false;
	}
	const FInstancedActorsManagerHandle ManagerHandle = Manager.GetManagerHandle();
	const bool bIsRegisteredHere = Manager.GetInstancedActorSubsystem() == this && Managers.IsValidIndex(ManagerHandle.GetManagerID()) && Managers[ManagerHandle.GetManagerID()].Get() == &Manager;
	if (!bIsRegisteredHere || !Manager.HasPendingInjectedInstanceWork())
	{
		return false;
	}
	ManagersWithPendingInjectedInstanceWork.Add(&Manager);
	return true;
}

void UInstancedActorsSubsystem::ExecutePendingDeferredInjectedInstanceWork()
{
	check(IsInGameThread());
	// Use a separate allowance of the same duration as deferred spawning, checked between managers
	const double StopAfterSeconds = InstancedActorsCVars::MaxDeferSpawnEntitiesTimePerTick;
	const double TimeAllowedEnd = FMath::IsFinite(StopAfterSeconds) ? FPlatformTime::Seconds() + StopAfterSeconds : std::numeric_limits<double>::infinity();
	const auto PendingManagers = ManagersWithPendingInjectedInstanceWork.Array();
	for (const TWeakObjectPtr<AInstancedActorsManager>& WeakManager : PendingManagers)
	{
		if (!IsInitialized())
		{
			break;
		}
		AInstancedActorsManager* Manager = WeakManager.Get();
		const bool bIsRegisteredHere = Manager && Manager->GetManagerHandle().IsValid() && Manager->GetInstancedActorSubsystem() == this;
		if (!bIsRegisteredHere)
		{
			ManagersWithPendingInjectedInstanceWork.Remove(WeakManager);
			continue;
		}
		Manager->ExecutePendingInjectedInstanceWork(*this);
		if (!Manager->HasPendingInjectedInstanceWork())
		{
			ManagersWithPendingInjectedInstanceWork.Remove(WeakManager);
		}
		if (FPlatformTime::Seconds() >= TimeAllowedEnd)
		{
			break;
		}
	}
}

TStatId UInstancedActorsSubsystem::GetStatId() const
{
	RETURN_QUICK_DECLARE_CYCLE_STAT(UInstancedActorsSubsystem, STATGROUP_Tickables);
}

FInstancedActorsManagerHandle UInstancedActorsSubsystem::AddManager(AInstancedActorsManager& Manager)
{
	check(IsInGameThread());
	if (!ensureMsgf(Manager.CanRegisterWithSubsystem(*this), TEXT("%s: cannot register with %s: requested=%d, handleValid=%d, subsystem=%s, MassValid=%d, destroying=%d"), *Manager.GetPathName(), *GetPathName(), Manager.HasRegistrationRequest(), Manager.GetManagerHandle().IsValid(), *GetNameSafe(Manager.GetInstancedActorSubsystem()), Manager.GetMassEntityManager().IsValid(), Manager.IsActorBeingDestroyed()))
	{
		return FInstancedActorsManagerHandle();
	}
	// Direct callers must also finalize bounds before spatial insertion.
	Manager.RefreshInstanceBoundsForRegistration();
	const FInstancedActorsManagerHandle ManagerHandle = Managers.Add(&Manager);
	ManagersHashGrid.Add(ManagerHandle, Manager.GetInstanceBounds());

	const FBox CellBounds = Manager.GetManagerCellBoundsInWorldSpace();
	if (CellBounds.IsValid)
	{
		ManagerCellLocations.Add(ManagerHandle.GetManagerID(), ManagerCellsHashGrid.Add(ManagerHandle, CellBounds));
	}

#if WITH_INSTANCEDACTORS_DEBUG
	DebugManagerBounds.Add(&Manager, Manager.GetInstanceBounds());
#endif

	Manager.OnAddedToSubsystem(*this, ManagerHandle);
	return ManagerHandle;
}

void UInstancedActorsSubsystem::UpdateManagerSpatialIndex(const AInstancedActorsManager& Manager, const FBox& PreviousBounds)
{
	check(IsInGameThread());
	const FInstancedActorsManagerHandle ManagerHandle = Manager.GetManagerHandle();
	check(Managers.IsValidIndex(ManagerHandle.GetManagerID()) && Managers[ManagerHandle.GetManagerID()].Get() == &Manager);
	ManagersHashGrid.Move(ManagerHandle, PreviousBounds, Manager.GetInstanceBounds());
#if WITH_INSTANCEDACTORS_DEBUG
	DebugManagerBounds.Add(&Manager, Manager.GetInstanceBounds());
#endif
}

void UInstancedActorsSubsystem::RemoveManager(const FInstancedActorsManagerHandle ManagerHandle)
{
	if (ensureMsgf(Managers.IsValidIndex(ManagerHandle.GetManagerID()), TEXT("Attempting to remove unknown manager (%d)"), ManagerHandle.GetManagerID()))
	{
		CancelDeferredSpawnEntitiesRequest(ManagerHandle);

		FManagersHashGridType::FCellLocation CellLocation;
		if (ManagerCellLocations.RemoveAndCopyValue(ManagerHandle.GetManagerID(), CellLocation))
		{
			ManagerCellsHashGrid.Remove(ManagerHandle, CellLocation);
		}

		ManagersWithPendingInjectedInstanceWork.Remove(Managers[ManagerHandle.GetManagerID()]);
		AInstancedActorsManager* Manager = Managers[ManagerHandle.GetManagerID()].Get();
		if (ensureMsgf(Manager != nullptr, TEXT("Attempting to remove invalid manager")))
		{

			const FBox ManagerBounds = Manager->GetInstanceBounds();
	
			Managers.RemoveAt(ManagerHandle.GetManagerID());
	
			ManagersHashGrid.Remove(ManagerHandle.GetManagerID(), ManagerBounds);

#if WITH_INSTANCEDACTORS_DEBUG
			// Removal must use the last indexed bounds
			FBox OldManagerBounds;
			DebugManagerBounds.RemoveAndCopyValue(Manager, OldManagerBounds);
			ensureMsgf(ManagerBounds.Equals(OldManagerBounds), TEXT("Instanced Actor Manager (%s) has unexpectedly changed bounds (now: %s) since spatial indexing (was: %s). Movable managers are not supported"), *Manager->GetPathName(), *ManagerBounds.ToString(), *OldManagerBounds.ToString());
#endif
		}
	}
}

void UInstancedActorsSubsystem::RequestDeferredSpawnEntities(FInstancedActorsManagerHandle ManagerHandle)
{
	check(IsInGameThread());
	if (!ensureMsgf(Managers.IsValidIndex(ManagerHandle.GetManagerID()), TEXT("%s: deferred spawn requested for unknown manager %d"), *GetPathName(), ManagerHandle.GetManagerID()))
	{
		return;
	}
	if (!PendingSpawnIndices.Contains(ManagerHandle.GetManagerID()))
	{
		PendingSpawnIndices.Add(ManagerHandle.GetManagerID(), PendingManagersToSpawnEntities.Add(ManagerHandle));
	}
}

bool UInstancedActorsSubsystem::CancelDeferredSpawnEntitiesRequest(FInstancedActorsManagerHandle ManagerHandle)
{
	check(IsInGameThread());
	int32 Index;
	if (!PendingSpawnIndices.RemoveAndCopyValue(ManagerHandle.GetManagerID(), Index))
	{
		return false;
	}
	// Leave a tombstone: callbacks can cancel requests without shifting the active drain's indices.
	PendingManagersToSpawnEntities[Index].Reset();
	return true;
}

bool UInstancedActorsSubsystem::ExecutePendingDeferredSpawnEntitiesRequests(double StopAfterSeconds)
{
	check(IsInGameThread());
	if (bExecutingSpawnRequests)
	{
		return false;
	}
	if (!IsInitialized())
	{
		return PendingSpawnIndices.IsEmpty();
	}
	TGuardValue<bool> ExecutingGuard(bExecutingSpawnRequests, true);
	bool bStartedInitialization = false;
	const double TimeAllowedEnd = FMath::IsFinite(StopAfterSeconds) ? FPlatformTime::Seconds() + StopAfterSeconds : std::numeric_limits<double>::infinity();
	bool bBlocked = false;

	while (PendingSpawnHead < PendingManagersToSpawnEntities.Num())
	{
		const FInstancedActorsManagerHandle ManagerHandle = PendingManagersToSpawnEntities[PendingSpawnHead];
		if (!ManagerHandle.IsValid())
		{
			++PendingSpawnHead;
			continue;
		}
		AInstancedActorsManager* Manager = Managers.IsValidIndex(ManagerHandle.GetManagerID()) ? Managers[ManagerHandle.GetManagerID()].Get() : nullptr;
		if (!ensureMsgf(IsValid(Manager) && Manager->GetManagerHandle() == ManagerHandle && Manager->GetInstancedActorSubsystem() == this && Manager->CanInitializeInstances(), TEXT("%s: discarding stale or invalid deferred initialization for manager %d (%s)"), *GetPathName(), ManagerHandle.GetManagerID(), *GetNameSafe(Manager)))
		{
			CancelDeferredSpawnEntitiesRequest(ManagerHandle);
			++PendingSpawnHead;
			continue;
		}
		// All managers here share the Mass state so skipping the head would not help
		FMassEntityManager& MassEntityManager = Manager->GetMassEntityManagerChecked();
		if (MassEntityManager.RequiresDeferredCommands() || MassEntityManager.GetObserverManager().IsLocked())
		{
			bBlocked = true;
			break;
		}
		Manager->InitializeModifyAndSpawnEntities();
		// Both entry gates passed so this catches any future return before initialization starts
		// Keep the request and inspect only its slot since callbacks may destroy the manager
		if (!ensureMsgf(!PendingManagersToSpawnEntities[PendingSpawnHead].IsValid(), TEXT("%s: initialization did not consume queue slot %d for manager ID %d"), *GetPathName(), PendingSpawnHead, ManagerHandle.GetManagerID()))
		{
			bBlocked = true;
			break;
		}
		bStartedInitialization = true;
		++PendingSpawnHead;
		if (FPlatformTime::Seconds() >= TimeAllowedEnd)
		{
			break;
		}
	}

	if (bBlocked && !bStartedInitialization)
	{
		if (++BlockedSpawnDrainCount >= 120)
		{
			const int32 ManagerID = PendingManagersToSpawnEntities[PendingSpawnHead].GetManagerID();
			const AInstancedActorsManager* BlockedManager = Managers.IsValidIndex(ManagerID) ? Managers[ManagerID].Get() : nullptr;
			UE_LOGF(LogInstancedActors, Warning, "%ls: no initialization progress for 120 drain attempts, manager=%ls, pending=%d, headIndex=%d, managerID=%d", *GetPathName(), *GetPathNameSafe(BlockedManager), PendingSpawnIndices.Num(), PendingSpawnHead, ManagerID);
			BlockedSpawnDrainCount = 0;
		}
	}
	else
	{
		BlockedSpawnDrainCount = 0;
	}

	// Compact when at least half the storage is dead, including cancellations behind a blocked head.
	if (PendingManagersToSpawnEntities.Num() > 0 && PendingSpawnIndices.Num() <= PendingManagersToSpawnEntities.Num() / 2)
	{
		int32 WriteIndex = 0;
		for (int32 ReadIndex = PendingSpawnHead; ReadIndex < PendingManagersToSpawnEntities.Num(); ++ReadIndex)
		{
			const FInstancedActorsManagerHandle Handle = PendingManagersToSpawnEntities[ReadIndex];
			if (Handle.IsValid())
			{
				PendingManagersToSpawnEntities[WriteIndex] = Handle;
				PendingSpawnIndices.FindChecked(Handle.GetManagerID()) = WriteIndex++;
			}
		}
		PendingManagersToSpawnEntities.SetNum(WriteIndex, EAllowShrinking::No);
		PendingSpawnHead = 0;
	}
	return PendingSpawnIndices.IsEmpty();
}

bool UInstancedActorsSubsystem::HasPendingDeferredSpawnEntitiesRequests() const
{
	return !PendingSpawnIndices.IsEmpty();
}

FInstancedActorsModifierVolumeHandle UInstancedActorsSubsystem::AddModifierVolume(UInstancedActorsModifierVolumeComponent& ModifierVolume)
{
	check(IsInGameThread());
	// a held handle stays as it is, whoever issued it: TryRegisterWithSubsystem detaches another subsystem's first
	if (ModifierVolume.GetModifierVolumeHandle().IsValid())
	{
		// another subsystem's handle indexes its slots, not ours
		return ModifierVolume.GetRegisteredSubsystem() == this ? ModifierVolume.GetModifierVolumeHandle() : FInstancedActorsModifierVolumeHandle();
	}

	const FBox ModifierVolumeBounds = ModifierVolume.Bounds.GetBox();

	const int32 ModifierVolumeID = ModifierVolumes.Add(&ModifierVolume);

	FInstancedActorsModifierVolumeHandle ModifierVolumeHandle = ModifierVolumeID;
	ModifierVolumesHashGrid.Add(ModifierVolumeHandle, ModifierVolumeBounds);

#if WITH_INSTANCEDACTORS_DEBUG
	// Record initial bounds so we can compare on removal to make sure it wasn't changed
	DebugModifierVolumeBounds.Add(&ModifierVolume, ModifierVolumeBounds);
#endif

	// Let ModifierVolumeHandle know the subsystem is ready. 
	//
	// Common callback for both UInstancedActorsModifierVolumeComponent::BeginPlay -> AddModifierVolume and latent 	
	// UInstancedActorsSubsystem::Initialize -> AddModifierVolume
	ModifierVolume.OnAddedToSubsystem(this, ModifierVolumeHandle);

	return ModifierVolumeHandle;
}

int32 UInstancedActorsSubsystem::GetNumRegisteredModifierVolumes() const
{
	return ModifierVolumes.Num();
}

void UInstancedActorsSubsystem::RemoveModifierVolume(const FInstancedActorsModifierVolumeHandle ModifierVolumeHandle)
{
	if (ensureMsgf(ModifierVolumes.IsValidIndex(ModifierVolumeHandle.GetModifierVolumeID()), TEXT("Attempting to remove unknown modifier volume (%d)"), ModifierVolumeHandle.GetModifierVolumeID()))
	{
		UInstancedActorsModifierVolumeComponent* ModifierVolume = ModifierVolumes[ModifierVolumeHandle.GetModifierVolumeID()].Get();
		if (ensureMsgf(ModifierVolume != nullptr, TEXT("Attempting to remove invalid modifier volume")))
		{
			const FBox ModifierVolumeBounds = ModifierVolume->Bounds.GetBox();
	
			ModifierVolumes.RemoveAt(ModifierVolumeHandle.GetModifierVolumeID());
	
			ModifierVolumesHashGrid.Remove(ModifierVolumeHandle.GetModifierVolumeID(), ModifierVolumeBounds);

#if WITH_INSTANCEDACTORS_DEBUG
			// Compare to initial bounds to make sure it wasn't changed, as that would mean ModifierVolumesHashGrid.Remove 
			// above using latest bounds, wouldn't have removed the modifier volume from the grid.
			FBox OldModifierVolumeBounds;
			DebugModifierVolumeBounds.RemoveAndCopyValue(ModifierVolume, OldModifierVolumeBounds);
			ensureMsgf(ModifierVolumeBounds.Equals(OldModifierVolumeBounds), TEXT("Instanced Actor Modifier Volume (%s) has unexpectedly changed bounds (now: %s) since initial registration (was: %s). Movable modifier volumes are not supported"), *ModifierVolume->GetReadableName(), *ModifierVolumeBounds.ToString(), *OldModifierVolumeBounds.ToString());
			UE_CVLOG(!ModifierVolumeBounds.Equals(OldModifierVolumeBounds), this, LogInstancedActors, Error, TEXT("Instanced Actor Modifier Volume (%s) has unexpectedly changed bounds (now: %s) since initial registration (was: %s). Movable modifier volumes are not supported"), *ModifierVolume->GetReadableName(), *ModifierVolumeBounds.ToString(), *OldModifierVolumeBounds.ToString());
#endif
		}
	}
}

#if WITH_EDITOR
FInstancedActorsInstanceHandle UInstancedActorsSubsystem::InstanceActor(TSubclassOf<AActor> ActorClass, FTransform InstanceTransform, ULevel* Level, const FGameplayTagContainer& AdditionalInstanceTags)
{
	return InstanceActor(ActorClass, InstanceTransform, Level, AdditionalInstanceTags, InstancedActorsManagerClass);
}

FInstancedActorsInstanceHandle UInstancedActorsSubsystem::InstanceActor(TSubclassOf<AActor> ActorClass, FTransform InstanceTransform, ULevel* Level, const FGameplayTagContainer& AdditionalInstanceTags, TSubclassOf<AInstancedActorsManager> ManagerClass)
{
	if (!ensureMsgf(Level, TEXT("Expecting a valid Level. Received nullptr.")))
	{
		return FInstancedActorsInstanceHandle();
	}

	UWorld* World = Level->GetWorld();
	if (!ensureMsgf(!World->IsGameWorld(), TEXT("Instanced Actors doesn't yet support runtime addition of instances. Skipping instance creation")))
	{
		return FInstancedActorsInstanceHandle();
	}
	else if (!ensureMsgf(ActorClass, TEXT("Expecting a valid ActorClass. Received None.")))
	{
		return FInstancedActorsInstanceHandle();
	}

	if (!ManagerClass)
	{
		if (!ensureMsgf(InstancedActorsManagerClass, TEXT("%hs called with ManagerClass being None and default InstancedActorsManagerClass not being set"), __FUNCTION__))
		{
			return FInstancedActorsInstanceHandle();
		}
		ManagerClass = InstancedActorsManagerClass;
	}

	// Ensure settings presence for ActorClass
	if (InstancedActorsCVars::EditorEnforceActorClassSettingsPresence > 0)
	{
		const bool bFoundClassSettings = DoesActorClassHaveRegisteredSettings(ActorClass);
		if (!bFoundClassSettings)
		{
			FMessageLog MessageLog("InstancedActors");
			switch (InstancedActorsCVars::EditorEnforceActorClassSettingsPresence)
			{
				// 1 = Log a message log warning, continue to instance ActorClass regardless
				case 1:
				{
					MessageLog.AddMessage(
						FTokenizedMessage::Create(EMessageSeverity::Warning)
							->AddToken(FUObjectToken::Create(ActorClass))
							->AddToken(FTextToken::Create(NSLOCTEXT("InstancedActors", "CantInstanceClassWarning", "doesn't have a matching class or super class entry in the ActorClassSettingsRegistry.")))
					);

					MessageLog.Open(EMessageSeverity::Warning);

					break;
				}
				// 2 = Log a message log error, skip instancing ActorClass
				// 3 = Ensure (log stack trace and break debugger), log a message log error, skip instancing ActorClass
				case 2:
				case 3:
				{
					MessageLog.AddMessage(
						FTokenizedMessage::Create(EMessageSeverity::Error)
						->AddToken(FUObjectToken::Create(ActorClass))
						->AddToken(FTextToken::Create(NSLOCTEXT("InstancedActors", "CantInstanceClassError", "doesn't have a matching class or super class entry in the ActorClassSettingsRegistry, skipping instance of 'unknown' type.")))
					);

					if (InstancedActorsCVars::EditorEnforceActorClassSettingsPresence >= 3)
					{
						ensureMsgf(bFoundClassSettings, TEXT("No instanced InstancedActorsClassSettings entry found in ActorClassSettingsRegistry for %s or it's super classes, skipping instance of 'unknown' type."), *ActorClass->GetPathName());
					}

					MessageLog.Open(EMessageSeverity::Warning);

					return FInstancedActorsInstanceHandle();
				}
			}
		}
	}

	// Compute the manager grid cell coords for this instance
	//
	// NOTE: Traditional (non partitioned) worlds will only get ONE IAM at the origin no 
	// matter the size of the grid specified or where the instance to be added is located.
	const uint32 ManagerGridSize = ManagerClass.GetDefaultObject()->GetDefaultGridSize(Level->GetWorld());
	const UActorPartitionSubsystem::FCellCoord CellCoord = UActorPartitionSubsystem::FCellCoord::GetCellCoord(InstanceTransform.GetTranslation(), Level, ManagerGridSize);
	FVector CellCenter(ForceInitToZero);
	
	// If this is a world partition world we want to be in the centre of a cell.
	const bool bIsPartitionedLevel = (Level->GetWorldPartitionRuntimeCell() != nullptr);
	const bool bIsPartitionedWorld = bIsPartitionedLevel || Level->GetWorld()->IsPartitionedWorld();
	if (bIsPartitionedWorld)
	{
		FBox CellBounds = UActorPartitionSubsystem::FCellCoord::GetCellBounds(CellCoord, ManagerGridSize);
		CellCenter = CellBounds.GetCenter();
	}

	// Note: These will be re-compiled at runtime in UInstancedActorsData::BeginPlay, and may differ as such.
	FSharedStruct SharedSettings = GetOrCompileSettingsForActorClass(ActorClass);
	const FInstancedActorsSettings& Settings = SharedSettings.Get<FInstancedActorsSettings>();

	// Use the grid dictated by the settings, otherwise leave it as None.
	// None always resolves to the world's default (first) runtime grid in both the spatial hash and hash set
	// This matches the placement of a spawner with no explicit RuntimeGrid (e.g. a PCG actor on grid None).
	FName ManagerGrid = Settings.bOverride_OverrideWorldPartitionGrid ? Settings.OverrideWorldPartitionGrid : NAME_None;

	// We generate a guid (don't ask) so that WP can differentiate between PartitionActors in different world partition grids
	// but we only need to use that when this is a WP world.
	const FGuid ManagerGuid = bIsPartitionedWorld ? UE::InstancedActors::MakeManagerGridGuid(ManagerGrid) : FGuid();

	if (ensure(ActorPartitionSubsystem))
	{
		// Get or create manager for the instance's cell
		APartitionActor* PartitionActor = ActorPartitionSubsystem->GetActor(ManagerClass, CellCoord, /*bInCreate*/true, /*InGuid*/ManagerGuid, /*InGridSize*/ManagerGridSize, /*bInBoundsSearch*/true, 
		    /*InActorCreated*/[&bIsPartitionedWorld, &CellCenter, &ManagerGrid, &ManagerGuid](APartitionActor* NewPartitionActor)
		    {
		        AInstancedActorsManager* NewManager = CastChecked<AInstancedActorsManager>(NewPartitionActor);
				if (bIsPartitionedWorld)
				{
					NewManager->SetRuntimeGrid(ManagerGrid);
					NewManager->SetGridGuid(ManagerGuid);
				}
				NewManager->SetActorLocation(CellCenter);
			});
		if (ensureMsgf(IsValid(PartitionActor), TEXT("Failed spawning AInstancedActorsManager using UActorPartitionSubsystem::GetActor(bInCreate=true) to add instance to")))
		{
			AInstancedActorsManager* Manager = CastChecked<AInstancedActorsManager>(PartitionActor);
	
			// Add instance to manager
			return Manager->AddActorInstance(ActorClass, InstanceTransform, /*bWorldSpace*/true, AdditionalInstanceTags);
		}
	}

	return FInstancedActorsInstanceHandle();
}

bool UInstancedActorsSubsystem::RemoveActorInstance(const FInstancedActorsInstanceHandle& InstanceHandle, bool bDestroyManagerIfEmpty)
{
	AInstancedActorsManager* Manager = InstanceHandle.GetManager();
	if (ensure(IsValid(Manager)))
	{
		bool bRemoved = Manager->RemoveActorInstance(InstanceHandle);
		if (bRemoved)
		{
			if (bDestroyManagerIfEmpty && !Manager->HasAnyValidInstances())
			{
				Manager->Destroy();
			}

			return true;
		}
	}

	return false;
}
#endif // WITH_EDITOR

FInstancedActorsInstanceHandle UInstancedActorsSubsystem::InjectActorInstance(TSubclassOf<AActor> SourceActorClass, FTransform WorldTransform,
	const FInstancedActorsTagSet& AdditionalInstanceTags, AInstancedActorsManager* TargetManager)
{
	check(IsInGameThread());
	UWorld* World = GetWorld();

	if (TargetManager)
	{
		if (!IsValid(TargetManager) || !World || TargetManager->GetWorld() != World)
		{
			return FInstancedActorsInstanceHandle();
		}
		UInstancedActorsSubsystem* TargetSubsystem = TargetManager->GetInstancedActorSubsystem();
		if (TargetSubsystem && TargetSubsystem != this)
		{
			return FInstancedActorsInstanceHandle();
		}
		return TargetManager->InjectActorInstance(SourceActorClass, WorldTransform, true, AdditionalInstanceTags);
	}

	if (!UE::InstancedActors::CVars::bEnableExperimentalInstanceInjection || !IsInitialized()
		|| !World || !World->IsGameWorld() || World->GetNetMode() == NM_Client || !InstancedActorsManagerClass)
	{
		return FInstancedActorsInstanceHandle();
	}
	if (!IsValid(SourceActorClass.Get()) || SourceActorClass->HasAnyClassFlags(CLASS_Abstract | CLASS_Deprecated | CLASS_NewerVersionExists))
	{
		return FInstancedActorsInstanceHandle();
	}
	if (!WorldTransform.IsValid() || !UE::InstancedActors::Utils::IsValidInstanceTransform(WorldTransform))
	{
		return FInstancedActorsInstanceHandle();
	}

	const FSharedStruct SharedSettings = GetOrCompileSettingsForActorClass(SourceActorClass);
	const FInstancedActorsSettings& Settings = SharedSettings.Get<FInstancedActorsSettings>();
	const FName RequestedManagerGrid = Settings.bOverride_OverrideWorldPartitionGrid ? Settings.OverrideWorldPartitionGrid : NAME_None;

	const FVector Position = WorldTransform.GetLocation();
	TArray<FInstancedActorsManagerHandle, TInlineAllocator<8>> CandidateManagers;
	ManagerCellsHashGrid.QuerySmall(FBox(Position, Position), CandidateManagers);

	AInstancedActorsManager* SelectedManager = FindInjectionManager(SourceActorClass, Position, RequestedManagerGrid, CandidateManagers);
	return SelectedManager
		? SelectedManager->InjectActorInstance(SourceActorClass, WorldTransform, true, AdditionalInstanceTags)
		: FInstancedActorsInstanceHandle();
}

TArray<FInstancedActorsInstanceHandle> UInstancedActorsSubsystem::InjectActorInstances(TSubclassOf<AActor> SourceActorClass, TConstArrayView<FTransform> WorldTransforms,
	const FInstancedActorsTagSet& AdditionalInstanceTags, AInstancedActorsManager* TargetManager)
{
	check(IsInGameThread());
	TArray<FInstancedActorsInstanceHandle> Results;
	Results.SetNum(WorldTransforms.Num());
	if (WorldTransforms.IsEmpty())
	{
		return Results;
	}

	UWorld* World = GetWorld();
	if (TargetManager)
	{
		if (!IsValid(TargetManager) || !World || TargetManager->GetWorld() != World)
		{
			return Results;
		}
		UInstancedActorsSubsystem* TargetSubsystem = TargetManager->GetInstancedActorSubsystem();
		if (TargetSubsystem && TargetSubsystem != this)
		{
			return Results;
		}
		return TargetManager->InjectActorInstances(SourceActorClass, WorldTransforms, true, AdditionalInstanceTags);
	}

	if (!UE::InstancedActors::CVars::bEnableExperimentalInstanceInjection || !IsInitialized()
		|| !World || !World->IsGameWorld() || World->GetNetMode() == NM_Client || !InstancedActorsManagerClass)
	{
		return Results;
	}
	if (!IsValid(SourceActorClass.Get()) || SourceActorClass->HasAnyClassFlags(CLASS_Abstract | CLASS_Deprecated | CLASS_NewerVersionExists))
	{
		return Results;
	}
	for (const FTransform& Transform : WorldTransforms)
	{
		if (!Transform.IsValid() || !UE::InstancedActors::Utils::IsValidInstanceTransform(Transform))
		{
			return Results;
		}
	}

	// Own inputs before settings or construction callbacks can change them
	TArray<FTransform> Transforms(WorldTransforms);
	const FInstancedActorsTagSet SourceTags = AdditionalInstanceTags;
	const FSharedStruct SharedSettings = GetOrCompileSettingsForActorClass(SourceActorClass);
	const FInstancedActorsSettings& Settings = SharedSettings.Get<FInstancedActorsSettings>();
	const FName RequestedManagerGrid = Settings.bOverride_OverrideWorldPartitionGrid ? Settings.OverrideWorldPartitionGrid : NAME_None;

	struct FInjectionBucket
	{
		FBox Bounds = FBox(ForceInit);
		TArray<int32> InputIndices;
	};
	TMap<FIntPoint, FInjectionBucket> Buckets;
	for (int32 Index = 0; Index < Transforms.Num(); ++Index)
	{
		const FVector Position = Transforms[Index].GetLocation();
		const FManagersHashGridType::FCellLocation Cell = ManagerCellsHashGrid.CalcCellLocation(FBox(Position, Position));
		FInjectionBucket& Bucket = Buckets.FindOrAdd(FIntPoint(Cell.X, Cell.Y));
		Bucket.Bounds += Position;
		Bucket.InputIndices.Add(Index);
	}

	TArray<TWeakObjectPtr<AInstancedActorsManager>> Owners;
	Owners.SetNum(Transforms.Num());
	TArray<FInstancedActorsManagerHandle, TInlineAllocator<8>> CandidateManagers;
	for (const auto& Pair : Buckets)
	{
		CandidateManagers.Reset();
		// Cover every point in the bucket rather than caching its first point query
		ManagerCellsHashGrid.QuerySmall(Pair.Value.Bounds, CandidateManagers);
		for (const int32 Index : Pair.Value.InputIndices)
		{
			Owners[Index] = FindInjectionManager(SourceActorClass, Transforms[Index].GetLocation(), RequestedManagerGrid, CandidateManagers, /*bLogFailure*/false);
		}
	}

	struct FOwnerBatch
	{
		TWeakObjectPtr<AInstancedActorsManager> Manager;
		TArray<FTransform> Transforms;
		TArray<int32> InputIndices;
	};
	TArray<FOwnerBatch> Batches;
	TMap<TWeakObjectPtr<AInstancedActorsManager>, int32> BatchIndices;
	int32 NumRoutingFailures = 0;
	int32 FirstRoutingFailure = INDEX_NONE;
	// Commit owners in first input order, independent of hash iteration order
	for (int32 Index = 0; Index < Transforms.Num(); ++Index)
	{
		if (!Owners[Index].IsValid())
		{
			if (FirstRoutingFailure == INDEX_NONE)
			{
				FirstRoutingFailure = Index;
			}
			++NumRoutingFailures;
			continue;
		}
		int32& BatchIndex = BatchIndices.FindOrAdd(Owners[Index], INDEX_NONE);
		if (BatchIndex == INDEX_NONE)
		{
			BatchIndex = Batches.AddDefaulted();
			Batches[BatchIndex].Manager = Owners[Index];
		}
		Batches[BatchIndex].Transforms.Add(Transforms[Index]);
		Batches[BatchIndex].InputIndices.Add(Index);
	}

	if (NumRoutingFailures > 0)
	{
		UE_LOGF(LogInstancedActors, Warning, "%ls could not route %d of %d injected instances of %ls in grid %ls: no unique eligible registered owner (missing or ambiguous), first failed input %d at %ls",
			*GetPathName(), NumRoutingFailures, Transforms.Num(), *GetNameSafe(SourceActorClass.Get()), *RequestedManagerGrid.ToString(), FirstRoutingFailure, *Transforms[FirstRoutingFailure].GetLocation().ToString());
	}

	for (const FOwnerBatch& Batch : Batches)
	{
		AInstancedActorsManager* Manager = Batch.Manager.Get();
		if (!IsInitialized() || !Manager || Manager->GetWorld() != World || Manager->GetInstancedActorSubsystem() != this)
		{
			continue;
		}
		const int32 ManagerID = Manager->GetManagerHandle().GetManagerID();
		if (!Managers.IsValidIndex(ManagerID) || Managers[ManagerID].Get() != Manager)
		{
			continue;
		}
		const TArray<FInstancedActorsInstanceHandle> Handles = Manager->InjectActorInstances(SourceActorClass, Batch.Transforms, true, SourceTags);
		check(Handles.Num() == Batch.InputIndices.Num());
		for (int32 Index = 0; Index < Handles.Num(); ++Index)
		{
			Results[Batch.InputIndices[Index]] = Handles[Index];
		}
	}
	return Results;
}

AInstancedActorsManager* UInstancedActorsSubsystem::FindInjectionManager(TSubclassOf<AActor> SourceActorClass, const FVector& Position, FName RequestedManagerGrid,
	TConstArrayView<FInstancedActorsManagerHandle> CandidateManagers, bool bLogFailure) const
{
	const UWorld* World = GetWorld();
	AInstancedActorsManager* SelectedManager = nullptr;
	AInstancedActorsManager* AmbiguousManager = nullptr;
	int32 SelectedOwnerPriority = INDEX_NONE;
	for (const FInstancedActorsManagerHandle ManagerHandle : CandidateManagers)
	{
		if (!Managers.IsValidIndex(ManagerHandle.GetManagerID()))
		{
			continue;
		}
		AInstancedActorsManager* Manager = Managers[ManagerHandle.GetManagerID()].Get();
		if (!Manager || Manager->GetInstancedActorSubsystem() != this || Manager->GetWorld() != World)
		{
			continue;
		}
		if (Manager->GetClass() != InstancedActorsManagerClass.Get())
		{
			continue;
		}

		const bool bHasGridGuid = Manager->GetManagerGridGuid().IsValid();
		if (bHasGridGuid)
		{
			if (!Manager->HasSavedManagerRuntimeGrid() || Manager->GetManagerRuntimeGrid() != RequestedManagerGrid)
			{
				continue;
			}
		}
		else if (Manager->GetLevel() != World->PersistentLevel)
		{
			// Non-WP sublevels require an explicit target
			continue;
		}

		const FTransform ManagerTransform = Manager->GetActorTransform();
		if (!ManagerTransform.IsValid() || ManagerTransform.GetScale3D().GetAbsMin() <= UE_SMALL_NUMBER)
		{
			continue;
		}
		if (!Manager->IsInsideManagerCell(ManagerTransform.InverseTransformPosition(Position)))
		{
			continue;
		}

		int32 OwnerPriority = 0;
		if (bHasGridGuid)
		{
			const bool bHasStreamingContext = Manager->HasDataLayers() || Manager->HasContentBundle();
			OwnerPriority = bHasStreamingContext ? 1 : 2;
		}

		if (OwnerPriority > SelectedOwnerPriority)
		{
			SelectedManager = Manager;
			SelectedOwnerPriority = OwnerPriority;
			AmbiguousManager = nullptr;
		}
		else if (OwnerPriority == SelectedOwnerPriority && Manager != SelectedManager)
		{
			AmbiguousManager = Manager;
		}
	}

	if (AmbiguousManager)
	{
		if (bLogFailure)
		{
			UE_LOGF(LogInstancedActors, Warning, "Ambiguous injection at %ls for %ls between %ls and %ls",
				*Position.ToString(), *GetNameSafe(SourceActorClass.Get()), *GetPathNameSafe(SelectedManager), *AmbiguousManager->GetPathName());
		}
		return nullptr;
	}
	if (!SelectedManager && bLogFailure)
	{
		UE_LOGF(LogInstancedActors, Warning, "%ls found no eligible registered injection owner at %ls for %ls in grid %ls",
			*GetPathName(), *Position.ToString(), *GetNameSafe(SourceActorClass.Get()), *RequestedManagerGrid.ToString());
	}

	return SelectedManager;
}

void UInstancedActorsSubsystem::ForEachManager(const FBox& QueryBounds, TFunctionRef<bool(AInstancedActorsManager&)>InOperation, TSubclassOf<AInstancedActorsManager> ManagerClass) const
{
	// Find roughly overlapping managers in the hash grid
	TArray<FInstancedActorsManagerHandle> OverlappedManagerHandles;
	ManagersHashGrid.Query(QueryBounds, OverlappedManagerHandles);

	for (const FInstancedActorsManagerHandle ManagerHandle : OverlappedManagerHandles)
	{
		const TWeakObjectPtr<AInstancedActorsManager>& Manager = Managers[ManagerHandle.GetManagerID()];
		if (Manager.IsValid())
		{
			// Exacting bounds intersection check
			if (Manager->GetInstanceBounds().Intersect(QueryBounds))
			{
				// Run InOperation for Manager
				const bool bContinue = InOperation(*Manager);
				if (!bContinue)
				{
					break;
				}
			}
		}
	}
}

void UInstancedActorsSubsystem::ForEachModifierVolume(const FBox& QueryBounds, TFunctionRef<bool(UInstancedActorsModifierVolumeComponent&)>InOperation) const
{
	// Find roughly overlapping modifier volumes in the hash grid
	TArray<FInstancedActorsModifierVolumeHandle> OverlappedModifierVolumeHandles;
	ModifierVolumesHashGrid.Query(QueryBounds, OverlappedModifierVolumeHandles);

	for (const FInstancedActorsModifierVolumeHandle ModifierVolumeHandle : OverlappedModifierVolumeHandles)
	{
		const TWeakObjectPtr<UInstancedActorsModifierVolumeComponent>& ModifierVolume = ModifierVolumes[ModifierVolumeHandle.GetModifierVolumeID()];
		if (ModifierVolume.IsValid())
		{
			// Exacting bounds intersection check
			if (ModifierVolume->Bounds.GetBox().Intersect(QueryBounds))
			{
				// Run InOperation for ModifierVolume
				const bool bContinue = InOperation(*ModifierVolume);
				if (!bContinue)
				{
					break;
				}
			}
		}
	}
}

void UInstancedActorsSubsystem::ForEachInstance(const FBox& QueryBounds, TFunctionRef<bool(const FInstancedActorsInstanceHandle&, const FTransform&, FInstancedActorsIterationContext&)> InOperation) const
{
	check(IsInGameThread());

	ForEachManager(QueryBounds, [&QueryBounds, &InOperation](AInstancedActorsManager& Manager)
	{
		bool bContinue = Manager.ForEachInstance(QueryBounds, InOperation);
		return bContinue;
	});
}

bool UInstancedActorsSubsystem::HasInstancesOfClass(const FBox& QueryBounds, TSubclassOf<AActor> ActorClass
	, const bool bTestActorsIfSpawned, const EInstancedActorsBulkLODMask AllowedLODs) const
{
	check(IsInGameThread());

	TRACE_CPUPROFILER_EVENT_SCOPE(UInstancedActorsSubsystem::HasInstancesOfClass);
	
	UE_VLOG_BOX(this, LogInstancedActors, Log, QueryBounds, FColor::Orange, TEXT(""));

	bool bHasInstances = false;
	ForEachManager(QueryBounds, [QueryBounds, ActorClass, &bHasInstances, bTestActorsIfSpawned, AllowedLODs](AInstancedActorsManager& Manager)
	{
		bHasInstances = Manager.HasInstancesOfClass(QueryBounds, ActorClass, bTestActorsIfSpawned, AllowedLODs);
		const bool bContinue = !bHasInstances;
		return bContinue;
	});

	return bHasInstances;
}

TSharedRef<UE::InstancedActors::FExemplarActorData> UInstancedActorsSubsystem::GetOrCreateExemplarActor(TSubclassOf<AActor> ActorClass)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(UInstancedActorsSubsystem GetOrCreateExemplarActor);

	UClass* ActorClassPtr = ActorClass.Get();
	check(ActorClassPtr);

	// Return existing?
	const TObjectKey<const UClass> ActorClassKey(ActorClassPtr);
	const uint32 ActorClassHash = GetTypeHash(ActorClassKey);
	
	if (const TWeakPtr<UE::InstancedActors::FExemplarActorData>* CachedExemplarActorDataPtr = ExemplarActors.FindByHash(ActorClassHash, ActorClassKey))
	{
		// This can fail in editor with undo/redo in the mix.
		TSharedPtr<UE::InstancedActors::FExemplarActorData> CachedExemplarActorData = CachedExemplarActorDataPtr->Pin();
		if (CachedExemplarActorData.IsValid() && CachedExemplarActorData->Actor.Get() != nullptr)
		{
			return CachedExemplarActorData.ToSharedRef();
		}
		else
		{
			// The examplar is not valid, we'll remove it and then re-create it below.
			ExemplarActors.RemoveByHash(ActorClassHash, ActorClassKey);
		}
	}

	// Lazy create a new 'inactive' UWorld to spawn fully constructed 'exemplar' actors in for
	// exemplary instance data introspection
	//
	// mz@todo IA: reconsider
	// @todo Move this back to Initialize and only create this subsystem for game worlds.
	//		 We're lazy creating this here after reports it's causing issues in other game worlds.
	//		 We currently can't limit the creation of this subsystem based on GFP loading state
	//		 as GFP plugin activation occurs later than AInstancedActorsManager::PostInitializeComponents
	//		 where we need to able to access this subsytem already.
	if (!IsValid(ExemplarActorWorld))
	{
		checkNoRecursion();

		UWorld::InitializationValues IVS;
		IVS.InitializeScenes(false);
		IVS.AllowAudioPlayback(false);
		IVS.RequiresHitProxies(false);
		IVS.CreatePhysicsScene(false);
		IVS.CreateNavigation(false);
		IVS.CreateAISystem(false);
		IVS.ShouldSimulatePhysics(false);
		IVS.EnableTraceCollision(false);
		IVS.SetTransactional(false);
		IVS.CreateFXSystem(false);

		UWorld& World = GetWorldRef();
		ExemplarActorWorld = UWorld::CreateWorld(EWorldType::Inactive,
			/*bInformEngineOfWorld*/false,
			/*WorldName*/TEXT("InstancedActorsSubsystem_ExemplarActorWorld"),
			/*Package*/nullptr,
			/*bAddToRoot*/false,
			World.GetShaderPlatform(),
			&IVS);
	}

	// Spawn new exemplar actor
	FActorSpawnParameters SpawnParameters;
	SpawnParameters.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;

	check(ExemplarActorWorld);
	AActor* NewExemplarActor = ExemplarActorWorld->SpawnActor(ActorClassPtr, /*Transform*/nullptr, SpawnParameters);
	checkf(NewExemplarActor, TEXT("Instanced Actors could not spawn an exemplar of %s in this world, so it cannot be instanced; SpawnActor logged the reason to LogSpawn: an actor that destroys itself during spawn at Log verbosity, hidden by default, a client/server context refusal at Warning"), *ActorClassPtr->GetPathName());

	// Cache for subsequent calls
	TSharedPtr<UE::InstancedActors::FExemplarActorData> NewExemplarActorDataPtr{new UE::InstancedActors::FExemplarActorData{NewExemplarActor, this}};
	ExemplarActors.AddByHash(ActorClassHash, ActorClassKey, NewExemplarActorDataPtr);

	return NewExemplarActorDataPtr.ToSharedRef();
}

void UInstancedActorsSubsystem::UnregisterExemplarActorClass(TSubclassOf<AActor> ActorClass)
{
	const UClass* const ActorClassPtr = ActorClass.Get();
	check(ActorClassPtr);
	const TObjectKey<const UClass> ActorClassKey(ActorClassPtr);
	
	const uint32 ActorClassHash = GetTypeHash(ActorClassKey);	
	if (const TWeakPtr<UE::InstancedActors::FExemplarActorData>* CachedExemplarActorDataPtr = ExemplarActors.FindByHash(ActorClassHash, ActorClassPtr))
	{
		ExemplarActors.RemoveByHash(ActorClassHash, ActorClassKey);
	}
}

FSharedStruct UInstancedActorsSubsystem::GetOrCompileSettingsForActorClass(TSubclassOf<AActor> ActorClass)
{
	// Return cached?
	if (const FSharedStruct* CachedActorClassSettings = PerActorClassSettings.Find(ActorClass.Get()))
	{
		return *CachedActorClassSettings;
	}

	// Compile and cache new settings
	FSharedStruct ActorClassSettings = CompileSettingsForActorClass(ActorClass);

	const FInstancedActorsSettings& Settings = ActorClassSettings.Get<FInstancedActorsSettings>();

	PerActorClassSettings.Add(ActorClass.Get(), ActorClassSettings);
	return ActorClassSettings;
}

bool UInstancedActorsSubsystem::DoesActorClassHaveRegisteredSettings(TSubclassOf<AActor> ActorClass, bool bIncludeSuperClasses)
{
	check(DataRegistrySubsystem);
	check(ProjectSettings);

	// Apply class-specific settings, walking up the inheritance hierarchy starting with ActorClass
	UClass* ClassOrSuperClass = ActorClass.Get();
	while (ClassOrSuperClass != nullptr)
	{
		// Find FInstancedActorsClassSettingsBase for ClassOrSuperClass
		// Note: For fast lookup, we use the classes FName to lookup class settings, requiring class names to be unique for per-class settings
		const FInstancedActorsClassSettingsBase* ClassOrSuperClassSettings = DataRegistrySubsystem->GetCachedItem<FInstancedActorsClassSettingsBase>({ProjectSettings->ActorClassSettingsRegistryType, ClassOrSuperClass->GetFName()});
		if (ClassOrSuperClassSettings != nullptr)
		{
			return true;
		}

		ClassOrSuperClass = bIncludeSuperClasses ? ClassOrSuperClass->GetSuperClass() : nullptr;
	}

	return false;
}

FSharedStruct UInstancedActorsSubsystem::CompileSettingsForActorClass(TSubclassOf<AActor> ActorClass) const
{
	TRACE_CPUPROFILER_EVENT_SCOPE(UInstancedActorsSubsystem CompileSettingsForActorClass);

	check(DataRegistrySubsystem);
	check(ProjectSettings);

	// Start with default constructed settings as basis for all settings
	FSharedStruct CompiledSettings;
	CompiledSettings.InitializeAs(SettingsType.Get());

	// Apply override settings in reverse order / highest priority first, to allow us to walk up the 
	// class hierarchy applying progressively lower priority class settings

	auto GetCachedItem = [DataRegistrySubsystem = DataRegistrySubsystem](const FDataRegistryId& ItemId)
		{
			const uint8* TempItemMemory = nullptr;
			const UScriptStruct* TempItemStuct = nullptr;

			if (DataRegistrySubsystem->GetCachedItemRaw(TempItemMemory, TempItemStuct, ItemId))
			{
				if (!ensureMsgf(TempItemStuct->IsChildOf(FInstancedActorsSettings::StaticStruct())
					, TEXT("Can't cast data item of type %s to %s! Code should check type before calling GetCachedDataRegistryItem")
					, *TempItemStuct->GetName(), *FInstancedActorsSettings::StaticStruct()->GetName()))
				{
					return FInstancedStruct::Make<FInstancedActorsSettings>();
				}

				FInstancedStruct InstantStruct;
				InstantStruct.InitializeAs(TempItemStuct, TempItemMemory);
				return InstantStruct;
			}

			return FInstancedStruct::Make<FInstancedActorsSettings>();
		};

	// First start with highest priority EnforcedSettings overrides, if specified
	if (!ProjectSettings->EnforcedSettingsName.IsNone())
	{
		const FInstancedStruct EnforcedSettings = GetCachedItem({ ProjectSettings->NamedSettingsRegistryType, ProjectSettings->EnforcedSettingsName });
		CompiledSettings.Get<FInstancedActorsSettings>().OverrideIfDefault(EnforcedSettings, ProjectSettings->EnforcedSettingsName);
	}

	// Apply class-specific settings, walking up the inheritance hierarchy starting with ActorClass
	bool bFoundClassSettings = false;
	UClass* ClassOrSuperClass = ActorClass.Get();
	while (ClassOrSuperClass != nullptr)
	{
		// Find FInstancedActorsClassSettingsBase for ClassOrSuperClass
		// Note: For fast lookup, we use the classes FName to lookup class settings, requiring class names to be unique for per-class settings
		const FInstancedActorsClassSettingsBase* ClassOrSuperClassSettings = DataRegistrySubsystem->GetCachedItem<FInstancedActorsClassSettingsBase>({ProjectSettings->ActorClassSettingsRegistryType, ClassOrSuperClass->GetFName()});
		if (ClassOrSuperClassSettings != nullptr)
		{
			bFoundClassSettings = true;

			// Apply class OverrideSettings
			CompiledSettings.Get<FInstancedActorsSettings>().OverrideIfDefault(ClassOrSuperClassSettings->MakeOverrideSettings(), ClassOrSuperClass->GetFName());

			// Apple class BaseSettings in reverse order
			for (const FName& BaseSettingsName : ReverseIterate(ClassOrSuperClassSettings->BaseSettings))
			{
				const FInstancedStruct BaseSettings = GetCachedItem({ ProjectSettings->NamedSettingsRegistryType, BaseSettingsName });

				if (ensureMsgf(BaseSettings.IsValid(), TEXT("FInstancedActorsClassSettingsBase (%s) references unknown named settings '%s', skipping.")
					, *ClassOrSuperClass->GetPathName(), *BaseSettingsName.ToString()))
				{
					CompiledSettings.Get<FInstancedActorsSettings>().OverrideIfDefault(BaseSettings, BaseSettingsName);
				}
			}
		}

		ClassOrSuperClass = ClassOrSuperClass->GetSuperClass();
	}

	// No class settings found?
	if (!bFoundClassSettings && InstancedActorsCVars::RuntimeEnforceActorClassSettingsPresence > 0 && GetWorldRef().IsGameWorld())
	{
		if (InstancedActorsCVars::RuntimeEnforceActorClassSettingsPresence >= 2)
		{
			ensureMsgf(bFoundClassSettings, TEXT("No instanced InstancedActorsClassSettings entry found in ActorClassSettingsRegistry for %s or it's super classes"), *ActorClass->GetPathName());
			UE_VLOG(this, LogInstancedActors, Error, TEXT("No instanced InstancedActorsClassSettings entry found in ActorClassSettingsRegistry for %s or it's super classes"), *ActorClass->GetPathName());
		}
		else
		{
			UE_VLOG_UELOGF(this, LogInstancedActors, Error, "No instanced InstancedActorsClassSettings entry found in ActorClassSettingsRegistry for %ls or it's super classes", *ActorClass->GetPathName());
		}
	}

	// Lastly, apply lowest priority project DefaultBaseSettings if specified
	if (!ProjectSettings->DefaultBaseSettingsName.IsNone())
	{
		const FInstancedStruct DefaultBaseSettings = GetCachedItem({ ProjectSettings->NamedSettingsRegistryType, ProjectSettings->DefaultBaseSettingsName });

		if (ensureMsgf(DefaultBaseSettings.IsValid(), TEXT("UInstancedActorsProjectSettings DefaultBaseSettingsName references unknown named settings '%s', skipping.")
			, *ProjectSettings->DefaultBaseSettingsName.ToString()))
		{
			CompiledSettings.Get<FInstancedActorsSettings>().OverrideIfDefault(DefaultBaseSettings, ProjectSettings->DefaultBaseSettingsName);
		}
	}

	return CompiledSettings;
}

#if WITH_EDITOR
void UInstancedActorsSubsystem::HandleRefreshSettings(IConsoleVariable* InCVar)
{
	// Emptying the Map because FInstancedActorsSettings::OverrideIfDefault checks its bOverride_ members before updating them. This means we can only set them once, and never again.
	PerActorClassSettings.Empty();

	// data belongs to the subsystem its manager registered with, else to its world's configured one
	UWorld* World = GetWorld();
	auto IsOwnedByThis = [this, World](const UInstancedActorsData& InstancedActorsData)
	{
		if (InstancedActorsData.GetWorld() != World)
		{
			return false;
		}
		const AInstancedActorsManager* Manager = InstancedActorsData.GetManager();
		UInstancedActorsSubsystem* RegisteredSubsystem = Manager ? Manager->GetInstancedActorSubsystem() : nullptr;
		return (IsValid(RegisteredSubsystem) ? RegisteredSubsystem : UE::InstancedActors::Utils::GetInstancedActorsSubsystem(*World)) == this;
	};

	for (TObjectIterator<UInstancedActorsData> It; It; ++It)
	{
		UInstancedActorsData* InstancedActorsData = *It;
		if (IsValid(InstancedActorsData) && !InstancedActorsData->IsTemplate() && IsOwnedByThis(*InstancedActorsData))
		{
			InstancedActorsData->SetSharedSettings(GetOrCompileSettingsForActorClass(InstancedActorsData->ActorClass));
		} 
	} 
}
#endif

void UInstancedActorsSubsystem::MarkInstanceRepresentationDirty(FInstancedActorsInstanceHandle InstanceHandle)
{
	if (!ensure(InstanceHandle.IsValid()))
	{
		return;
	}

	DirtyRepresentationInstances.Add(InstanceHandle);
}

void UInstancedActorsSubsystem::PopAllDirtyRepresentationInstances(TArray<FInstancedActorsInstanceHandle>& OutInstances)
{
	OutInstances.Append(DirtyRepresentationInstances);
	DirtyRepresentationInstances.Reset();
}

FInstancedActorsVisualizationDesc UInstancedActorsSubsystem::CreateVisualDescriptionFromActor(const AActor& ExemplarActor) const
{
	return FInstancedActorsVisualizationDesc::FromActor(ExemplarActor);
}

TArray<UInstancedActorsSubsystem::FNextTickSharedFragment>& UInstancedActorsSubsystem::GetTickableSharedFragments()
{	
	RegisterNewSharedFragmentsInternal();
	return SortedSharedFragments;
}

void UInstancedActorsSubsystem::UpdateAndResetTickTime(TConstStructView<FInstancedActorsDataSharedFragment> InstancedActorsDataSharedFragment)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(UInstancedActorsSubsystem_UpdateTickableSharedFragments);

	const bool bParamStructFound = RegisterNewSharedFragmentsInternal(InstancedActorsDataSharedFragment);
	if (bParamStructFound == false)
	{
		// we need to find the one. Naive implementation for now.
		// starting from back in assumption stuff has been removed and re-added so the relevant data should be closer 
		// to the back due to being at EMassLOD::Off level
		for (int32 Index = SortedSharedFragments.Num() - 1; Index >= 0; --Index)
		{
			if (SortedSharedFragments[Index].SharedStruct == InstancedActorsDataSharedFragment)
			{
				FNextTickSharedFragment TickFragment = SortedSharedFragments[Index];
				// setting to 0 will force update the very next time Batch LOD is being calculated. 
				TickFragment.NextTickTime = 0;
				Algo::HeapRemoveAt(SortedSharedFragments, Index);
				SortedSharedFragments.Pop(EAllowShrinking::No);
				SortedSharedFragments.Add(MoveTemp(TickFragment));
				Algo::HeapPush(SortedSharedFragments);
				break;
			}
		}
	}
}

void UInstancedActorsSubsystem::MarkIADDirtyWithEntitiesPendingDestruction(UInstancedActorsData& InstancedActorsData)
{
	FScopeLock Lock(&DirtyIadWithEntitiesPendingDestructionCS);
	DirtyIadWithEntitiesPendingDestruction.AddUnique(&InstancedActorsData);
}

void UInstancedActorsSubsystem::PopAllDirtyIADWithEntitiesPendingDestruction(TArray<TWeakObjectPtr<UInstancedActorsData>>& OutInstancedActorsData)
{
	FScopeLock Lock(&DirtyIadWithEntitiesPendingDestructionCS);
	OutInstancedActorsData.Append(MoveTemp(DirtyIadWithEntitiesPendingDestruction));
}

bool UInstancedActorsSubsystem::RegisterNewSharedFragmentsInternal(TConstStructView<FInstancedActorsDataSharedFragment> InstancedActorsDataSharedFragment)
{
	check(EntityManager);

	const bool bParamStructProvided = InstancedActorsDataSharedFragment.IsValid();
	// starting with !bParamStructProvided will result in short-circuiting the assignment operation below if InstancedActorsDataSharedFragment is empty
	bool bParamStructFound = !bParamStructProvided;
	TConstArrayView<FSharedStruct> AllSharedFragmentsOfType = EntityManager->GetSharedFragmentsOfType<FInstancedActorsDataSharedFragment>();
	
	if (SortedSharedFragments.Num() < AllSharedFragmentsOfType.Num())
	{
		// We add all of them at the front for immediate processing.
		const int32 StartingIndex = SortedSharedFragments.Num();
		const int32 NewItemsCount = (AllSharedFragmentsOfType.Num() - SortedSharedFragments.Num());
		SortedSharedFragments.InsertDefaulted(0, NewItemsCount);
		for (int32 NewIndex = 0; NewIndex < NewItemsCount; ++NewIndex)
		{
			SortedSharedFragments[NewIndex].SharedStruct = AllSharedFragmentsOfType[StartingIndex + NewIndex];
			bParamStructFound = bParamStructFound || (AllSharedFragmentsOfType[StartingIndex + NewIndex] == InstancedActorsDataSharedFragment);
		}
		Algo::Heapify(SortedSharedFragments);
	}
	check(SortedSharedFragments.Num() == AllSharedFragmentsOfType.Num());

	return bParamStructFound;
}
