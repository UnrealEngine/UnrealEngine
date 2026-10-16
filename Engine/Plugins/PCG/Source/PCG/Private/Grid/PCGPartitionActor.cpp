// Copyright Epic Games, Inc. All Rights Reserved.

#include "Grid/PCGPartitionActor.h"

#include "PCGComponent.h"
#include "PCGComponentBase.h"
#include "PCGModule.h"
#include "PCGSubsystem.h"
#include "PCGWorldActor.h"
#include "Editor/IPCGEditorModule.h"
#include "Helpers/PCGActorHelpers.h"
#include "Helpers/PCGHelpers.h"

#include "Components/BoxComponent.h"
#include "Engine/World.h"
#include "UObject/FortniteMainBranchObjectVersion.h"

#if WITH_EDITOR
#include "Engine/Level.h"
#include "Grid/PCGPartitionActorDesc.h"
#endif

#include UE_INLINE_GENERATED_CPP_BY_NAME(PCGPartitionActor)

constexpr uint32 InvalidPCGGridSizeValue = 0u;

namespace PCGPartitionActor
{
	void CleanupLocalComponentImmediate(UPCGComponentBase* InLocalComponent)
	{
		IPCGGraphExecutionState::FCleanupParams CleanupParams;
		CleanupParams.bImmediate = true;
		CleanupParams.bReleaseManagedResources = true;
		CleanupParams.bCleanupLocalSources = false;
		InLocalComponent->GetExecutionState().Cleanup(CleanupParams);
	}
}

APCGPartitionActor::APCGPartitionActor(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	PCGGridSize = InvalidPCGGridSizeValue;

#if WITH_EDITORONLY_DATA
	bActorLabelEditable = false;
#endif // WITH_EDITORONLY_DATA

#if WITH_EDITOR
	// Setup bounds component
	BoundsComponent = ObjectInitializer.CreateEditorOnlyDefaultSubobject<UBoxComponent>(this, TEXT("BoundsComponent"));
	if (BoundsComponent)
	{
		BoundsComponent->SetCollisionObjectType(ECC_WorldStatic);
		BoundsComponent->SetCollisionResponseToAllChannels(ECR_Ignore);
		BoundsComponent->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		BoundsComponent->SetGenerateOverlapEvents(false);
		BoundsComponent->SetupAttachment(GetRootComponent());
		BoundsComponent->bDrawOnlyIfSelected = true;
	}
#endif // WITH_EDITOR
}

void APCGPartitionActor::PostLoad()
{
	Super::PostLoad();

#if WITH_EDITOR
PRAGMA_DISABLE_DEPRECATION_WARNINGS
	// Local PostLoad can query its original, so migrate before initializing any local components.
	for (const TPair<TObjectPtr<UPCGComponent>, TSoftObjectPtr<UPCGComponent>>& Record : LocalToOriginal_DEPRECATED)
	{
		if (Record.Key && !LocalToOriginalBase.Contains(Record.Key))
		{
			LocalToOriginalBase.Emplace(Record.Key, TSoftObjectPtr<UPCGComponentBase>(Record.Value));
		}
	}
	LocalToOriginal_DEPRECATED.Empty();
PRAGMA_ENABLE_DEPRECATION_WARNINGS
#endif // WITH_EDITOR

	// If the grid size is not set, set it to the default value.
	if (PCGGridSize == InvalidPCGGridSizeValue)
	{
		PCGGridSize = APCGWorldActor::DefaultPartitionGridSize;
	}

#if WITH_EDITOR
	if (GetGridSize() != PCGGridSize)
	{
		SetGridSize(PCGGridSize);
	}
#endif

#if WITH_EDITORONLY_DATA
	// Prior to this version bUse2DGrid was dependant of the PCGWorldActor so make sure we update it one last time upon registration
	if (GetLinkerCustomVersion(FFortniteMainBranchObjectVersion::GUID) < FFortniteMainBranchObjectVersion::PCGGridDescriptor)
	{
		bRequiresUse2DGridFixup = true;
	}
#endif

	// Safe guard if we ever load a local that was deleted but not removed (like if the user deleted themselves the component)
	RemoveNullRecords();

	// Mark all our local components as local
	TArray<TObjectPtr<UPCGComponentBase>> LocalComponents;
	LocalToOriginalBase.GetKeys(LocalComponents);

	for (UPCGComponentBase* LocalComponent : LocalComponents)
	{
		LocalComponent->MarkAsLocalComponent();
		LocalComponent->SetGenerationGridSize(PCGGridSize);
		LocalComponent->ConditionalPostLoad();
	}

	bWasPostCreatedLoaded = true;
}

void APCGPartitionActor::BeginDestroy()
{
	UnregisterPCG();

	Super::BeginDestroy();
}

void APCGPartitionActor::Serialize(FArchive& Ar)
{
	LLM_SCOPE_BYTAG(PCG);

#if WITH_EDITOR
	TMap<TObjectPtr<UPCGComponentBase>, TSoftObjectPtr<UPCGComponentBase>> TransientBaseRecords;
	TArray<TObjectPtr<UPCGComponentBase>> AddedLoadedPreviewKeys;

	if (Ar.IsSaving())
	{
		// Split out the map into persistent and transient components. Keep the persistent ones in LocalToOriginalBase
		// for serialization purposes (saving, linker fixup of SOPs).
		TMap<TObjectPtr<UPCGComponentBase>, TSoftObjectPtr<UPCGComponentBase>> LocalToOriginalCopy = MoveTemp(LocalToOriginalBase);

		LocalToOriginalBase.Reset();
		for (const auto& It : LocalToOriginalCopy)
		{
			if (!ensure(It.Key))
			{
				continue;
			}

			if (!It.Key->HasAnyFlags(RF_Transient))
			{
				LocalToOriginalBase.Add(It);
			}
			else
			{
				TransientBaseRecords.Add(It);
			}
		}

		// For components that were cleared but marked as load-as-preview
		// we need to keep those around only if the original is still in its original state,
		// i.e. the serialization mode is load on preview and the current mode is preview.
		for (const auto& It : LoadedPreviewComponents)
		{
			if (UPCGComponentBase* OriginalComponent = It.Value.Get())
			{
				if (OriginalComponent->GetSerializedEditingMode() == EPCGEditorDirtyMode::LoadAsPreview && OriginalComponent->GetEditingMode() == EPCGEditorDirtyMode::Preview)
				{
					if (ensure(!LocalToOriginalBase.Contains(It.Key)))
					{
						LocalToOriginalBase.Add(It);
						AddedLoadedPreviewKeys.Add(It.Key);
					}
				}
			}
		}
	}
#endif

	Super::Serialize(Ar);

#if WITH_EDITOR
	if (Ar.IsSaving())
	{
		// Remove added loaded preview components.
		for (const TObjectPtr<UPCGComponentBase>& Key : AddedLoadedPreviewKeys)
		{
			LocalToOriginalBase.Remove(Key);
		}

		// Restore removed transient components.
		for (const auto& It : TransientBaseRecords)
		{
			LocalToOriginalBase.Add(It);
		}
	}
#endif
}

void APCGPartitionActor::PostRegisterAllComponents()
{
	Super::PostRegisterAllComponents();

#if WITH_EDITOR
	UpdateBoundsComponentExtents();
#endif // WITH_EDITOR

	RebuildOriginalToLocal();

	// Make the Partition actor register itself to the PCG Subsystem. RuntimeGen components should only register in the PostCreation path.
	if (PCGGridSize != InvalidPCGGridSizeValue && !IsRuntimeGenerated())
	{
		RegisterPCG();
	}
}

void APCGPartitionActor::RebuildOriginalToLocal()
{
	// Reset the OriginalToLocal and build it from the local records
	OriginalToLocal.Reset();
	OriginalToLocal.Reserve(LocalToOriginalBase.Num());
	for (const TPair<TObjectPtr<UPCGComponentBase>, TSoftObjectPtr<UPCGComponentBase>>& Record : LocalToOriginalBase)
	{
		if (UPCGComponentBase* OriginalComponent = Record.Value.Get())
		{
			OriginalToLocal.Add(OriginalComponent, Record.Key);
		}
	}
}

void APCGPartitionActor::PostUnregisterAllComponents()
{
	UnregisterPCG();

	Super::PostUnregisterAllComponents();
}

void APCGPartitionActor::BeginPlay()
{
	// bIsRuntimeGenerated is not set yet, so we also need to check if the PA is transient.
	if (!IsRuntimeGenerated() && !HasAnyFlags(RF_Transient))
	{
		// Pass through all the pcg components, to verify if we need to generate them. Generation triggers exist on the legacy component only.
		for (auto& It : OriginalToLocal)
		{
			UPCGComponent* OriginalComponent = Cast<UPCGComponent>(It.Key.ResolveObjectPtr());
			UPCGComponent* LocalComponent = Cast<UPCGComponent>(It.Value.Get());
			if (OriginalComponent && LocalComponent)
			{
				// If OriginalComponent was already generated when loading then our LocalComponent should be in the same situation, we want to avoid generating and instead warn.
				if (OriginalComponent->GenerationTrigger == EPCGComponentGenerationTrigger::GenerateOnDemand && OriginalComponent->IsGeneratedOffline())
				{
					LocalComponent->GenerationTrigger = OriginalComponent->GenerationTrigger;
					UE_CLOGF(!LocalComponent->bGenerated, LogPCG, Warning, "PartitionActor '%ls' has a Local component '%ls' which should have been generated offline", *GetName(), *LocalComponent->GetName());
				}
				// If we have an original component that is generated (or generating), this one is automatically generated => GenerateOnLoad.
				// But if its runtime generated then it's handled by the runtime generation scheduler.
				else if ((OriginalComponent->bGenerated || OriginalComponent->IsGenerating()) && ensure(!OriginalComponent->IsManagedByRuntimeGenSystem()))
				{
					LocalComponent->GenerationTrigger = EPCGComponentGenerationTrigger::GenerateOnLoad;
				}
				// Otherwise, make them match
				else
				{
					LocalComponent->GenerationTrigger = OriginalComponent->GenerationTrigger;
				}
			}
		}
	}

	Super::BeginPlay();
}

void APCGPartitionActor::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	// It is possible for a PA to get called EndPlay before its original volume actor so make sure to cleanup properly here
	if (IsRuntimeGenerated())
	{
		TMap<TObjectKey<UPCGComponentBase>, TObjectPtr<UPCGComponentBase>> OriginalToLocalCopy(OriginalToLocal);
		for (const TTuple<TObjectKey<UPCGComponentBase>, TObjectPtr<UPCGComponentBase>>& OriginalToLocalItem : OriginalToLocalCopy)
		{
			RemoveGraphInstance(OriginalToLocalItem.Key.ResolveObjectPtrEvenIfGarbage());
		}
	}

	UnregisterPCG();

	Super::EndPlay(EndPlayReason);
}

#if WITH_EDITOR
uint32 APCGPartitionActor::GetDefaultGridSize(UWorld* InWorld) const
{
	if (APCGWorldActor* PCGActor = PCGHelpers::GetPCGWorldActor(InWorld))
	{
		return PCGActor->PartitionGridSize;
	}

	UE_LOGF(LogPCG, Error, "[APCGPartitionActor::InternalGetDefaultGridSize] PCG World Actor was null. Returning default value");
	return APCGWorldActor::DefaultPartitionGridSize;
}

TUniquePtr<class FWorldPartitionActorDesc> APCGPartitionActor::CreateClassActorDesc() const
{
	return TUniquePtr<FWorldPartitionActorDesc>(new FPCGPartitionActorDesc());
}

bool APCGPartitionActor::IsUserManaged() const
{
	// Allows actor to be deleted
	if (IsInvalidForPCG())
	{
		return true;
	}

	return Super::IsUserManaged();
}

void APCGPartitionActor::UpdateUse2DGridIfNeeded(bool bInUse2DGrid)
{
	if (bRequiresUse2DGridFixup)
	{
		bUse2DGrid = bInUse2DGrid;
		bRequiresUse2DGridFixup = false;
	}
}

void APCGPartitionActor::SetInvalidForPCG()
{
	if (!bIsInvalidForPCG)
	{
		bIsInvalidForPCG = true;
		SetActorLabel(TEXT("TO_DELETE_") + GetActorLabel());
	}
}

TSoftObjectPtr<UPCGComponent> APCGPartitionActor::GetOriginalComponentSoftObjectPtr(UPCGComponent* LocalComponent) const
{
	const TSoftObjectPtr<UPCGComponentBase>* OriginalComponent = LocalToOriginalBase.Find(LocalComponent);
	return OriginalComponent ? TSoftObjectPtr<UPCGComponent>(OriginalComponent->ToSoftObjectPath()) : TSoftObjectPtr<UPCGComponent>();
}
#endif

FBox APCGPartitionActor::GetFixedBounds() const
{
	const FVector Center = GetActorLocation();
	const FVector::FReal HalfGridSize = PCGGridSize / 2.0;

	FVector Extent(HalfGridSize, HalfGridSize, HalfGridSize);

	// In case of 2D grid, it's like the actor has infinite bounds on the Z axis
	if (bUse2DGrid)
	{
		Extent.Z = HALF_WORLD_MAX1;
	}

	return FBox(Center - Extent, Center + Extent);
}

FIntVector APCGPartitionActor::GetGridCoord() const
{
	const FPCGGridDescriptor Descriptor = FPCGGridDescriptor().SetGridSize(PCGGridSize).SetIs2DGrid(bUse2DGrid).SetGridOffset(PCGGridOffset);
	return UPCGActorHelpers::GetCellCoord(GetActorLocation(), Descriptor);
}

FPCGGridDescriptor APCGPartitionActor::GetGridDescriptor() const
{
	FPCGGridDescriptor GridDescriptor = FPCGGridDescriptor()
		.SetGridSize(GetPCGGridSize())
		.SetIs2DGrid(bUse2DGrid)
		.SetIsRuntime(IsRuntimeGenerated())
		.SetGridOffset(PCGGridOffset);

	// Runtime-generated partition actors are managed by PCG rather than World Partition.
	if (!IsRuntimeGenerated())
	{
#if WITH_EDITORONLY_DATA
		if (GetWorld() && GetWorld()->IsPlayInEditor())
		{
			GridDescriptor.SetRuntimeHash(RuntimeGridDescriptorHash);
		}
		else
		{
			GridDescriptor.SetDataLayerAssets(GetDataLayerAssets());
			GridDescriptor.SetHLODLayer(GetHLODLayer());
			GridDescriptor.SetRuntimeGrid(UWorld::IsPartitionedWorld(GetWorld()) ? GetRuntimeGrid() : NAME_None);
		}
#else
		GridDescriptor.SetRuntimeHash(RuntimeGridDescriptorHash);
#endif
	}

	return GridDescriptor;
}

bool APCGPartitionActor::Teleport(const FVector& NewLocation)
{
	// We should not be teleporting a PA that is in use. We only teleport empty RuntimeGen PAs to their grid cell before initialization.
	ensureMsgf(bIsRuntimeGenerated, TEXT("Teleporting a non-RuntimeGenerated partition actor '%s'."), *GetActorNameOrLabel());
	ensureMsgf(LocalToOriginalBase.Num() == 0, TEXT("Teleporting partition actor '%s' with %d local components."), *GetActorNameOrLabel(), LocalToOriginalBase.Num());
	ensureMsgf(OriginalToLocal.IsEmpty(), TEXT("Teleporting partition actor '%s' with %d entries in OriginalToLocal (stale derived map)."), *GetActorNameOrLabel(), OriginalToLocal.Num());

	RootComponent->SetMobility(EComponentMobility::Movable);
	bool bResult = Super::SetActorLocation(NewLocation, /*bSweep=*/false, nullptr, ETeleportType::TeleportPhysics);
	RootComponent->SetMobility(EComponentMobility::Static);

	return bResult;
}

void APCGPartitionActor::RegisterPCG()
{
	if (UPCGSubsystem* Subsystem = GetSubsystem())
	{
		if (!bIsRegistered)
		{
			Subsystem->RegisterPartitionActor(this);
			bIsRegistered = true;
		}
	}
}

void APCGPartitionActor::UnregisterPCG()
{
	if (UPCGSubsystem* Subsystem = GetSubsystem())
	{
		if (bIsRegistered)
		{
			Subsystem->UnregisterPartitionActor(this);
			bIsRegistered = false;
		}
	}
}

void APCGPartitionActor::GetActorBounds(bool bOnlyCollidingComponents, FVector& Origin, FVector& BoxExtent, bool bIncludeFromChildActors) const
{
	Super::GetActorBounds(bOnlyCollidingComponents, Origin, BoxExtent, bIncludeFromChildActors);

	// To keep consistency with the other GetBounds functions, transform our result into an origin / extent formatting
	FBox Bounds(Origin - BoxExtent, Origin + BoxExtent);
	Bounds += GetFixedBounds();
	Bounds.GetCenterAndExtents(Origin, BoxExtent);
}

UPCGComponent* APCGPartitionActor::GetLocalComponent(const UPCGComponent* OriginalComponent) const
{
	return Cast<UPCGComponent>(GetLocalComponentBase(OriginalComponent));
}

UPCGComponentBase* APCGPartitionActor::GetLocalComponentBase(const UPCGComponentBase* OriginalComponent) const
{
	return GetLocalComponentBase(OriginalComponent, /*bRebuildMappingOnNullEntries=*/true);
}

UPCGComponentBase* APCGPartitionActor::GetLocalComponentBase(const UPCGComponentBase* OriginalComponent, bool bRebuildMappingOnNullEntries) const
{
	if (const TObjectPtr<UPCGComponentBase>* LocalComponent = OriginalToLocal.Find(OriginalComponent))
	{
		return *LocalComponent;
	}
	else if (bRebuildMappingOnNullEntries)
	{
		bool bNeedsRebuild = OriginalToLocal.Num() != LocalToOriginalBase.Num();
		if (!bNeedsRebuild)
		{
			for (const auto& OriginalToLocalItem : OriginalToLocal)
			{
				if (!OriginalToLocalItem.Key.ResolveObjectPtr())
				{
					bNeedsRebuild = true;
					break;
				}
			}
		}

		if(bNeedsRebuild)
		{
			const_cast<APCGPartitionActor*>(this)->RebuildOriginalToLocal();
			return GetLocalComponentBase(OriginalComponent, /*bRebuildMappingOnNullEntries=*/false);
		}
	}

	return nullptr;
}

UPCGComponent* APCGPartitionActor::GetOriginalComponent(const UPCGComponent* LocalComponent) const
{
	return Cast<UPCGComponent>(GetOriginalComponentBase(LocalComponent));
}

UPCGComponentBase* APCGPartitionActor::GetOriginalComponentBase(const UPCGComponentBase* LocalComponent) const
{
	const TSoftObjectPtr<UPCGComponentBase>* OriginalComponent = LocalToOriginalBase.Find(LocalComponent);
	return OriginalComponent ? OriginalComponent->Get() : nullptr;
}

void APCGPartitionActor::RemoveNullRecords()
{
	// We can have multiple nullptr entries (if multiple components were removed), hence the while.
	while (LocalToOriginalBase.Contains(nullptr))
	{
		LocalToOriginalBase.Remove(nullptr);
	}
}

// deprecated
void APCGPartitionActor::CleanupDeadGraphInstances(bool bRemoveNonNullOnly)
{
	CleanupDeadGraphInstancesInternal();
}

bool APCGPartitionActor::CleanupDeadGraphInstancesInternal(bool bCleanupTest, TArray<UPCGComponentBase*>* OutRemovedLocalComponents)
{
	bool bModified = false;

	// First find if we have any local dead instance (= nullptr) hooked to an original component.
	TSet<TObjectKey<UPCGComponentBase>> DeadOriginalInstances;
	for (const auto& OriginalToLocalItem : OriginalToLocal)
	{
		if (!OriginalToLocalItem.Value)
		{
			DeadOriginalInstances.Add(OriginalToLocalItem.Key);
		}
	}

	if (!DeadOriginalInstances.IsEmpty())
	{
		bModified = true;

		if (!bCleanupTest)
		{
			Modify();

			for (const TObjectKey<UPCGComponentBase>& DeadInstance : DeadOriginalInstances)
			{
				OriginalToLocal.Remove(DeadInstance);
			}

			RemoveNullRecords();
		}
	}

	// And do the same with dead original ones.
	TSet<TObjectPtr<UPCGComponentBase>> DeadLocalInstances;
	for (const TPair<TObjectPtr<UPCGComponentBase>, TSoftObjectPtr<UPCGComponentBase>>& Record : LocalToOriginalBase)
	{
		if (IsValid(Record.Key) && !Record.Value.IsLoaded())
		{
			DeadLocalInstances.Add(Record.Key);
		}
	}

	if (!DeadLocalInstances.IsEmpty())
	{
		bModified = true;

		if (bCleanupTest)
		{
			if (OutRemovedLocalComponents)
			{
				OutRemovedLocalComponents->Append(DeadLocalInstances.Array());
			}

			return true;
		}

		Modify();

		for (const TObjectPtr<UPCGComponentBase>& DeadInstance : DeadLocalInstances)
		{
			LocalToOriginalBase.Remove(DeadInstance);

			if (DeadInstance)
			{
				PCGPartitionActor::CleanupLocalComponentImmediate(DeadInstance);
				DeadInstance->DestroyComponent();
			}
		}

		// Remove all dead entries.
		for (auto It = OriginalToLocal.CreateIterator(); It; ++It)
		{
			UPCGComponentBase* ResolvedKey = It.Key().ResolveObjectPtr();
			if (!ResolvedKey || !IsValid(ResolvedKey))
			{
				It.RemoveCurrent();
			}
		}
	}

	return bModified;
}

void APCGPartitionActor::AddGraphInstance(UPCGComponentBase* OriginalComponent)
{
	if (!OriginalComponent)
	{
		return;
	}

	// Make sure we don't have that graph twice;
	// Here we'll check if there has been some changes worth propagating or not
	UPCGComponentBase* LocalComponent = GetLocalComponentBase(OriginalComponent);

	if (LocalComponent)
	{
		// Update properties as needed and early out
		LocalComponent->SetEditingMode(OriginalComponent->GetEditingMode(), OriginalComponent->GetSerializedEditingMode());
		LocalComponent->SynchronizeFromOriginal(OriginalComponent);
		LocalComponent->MarkAsLocalComponent();
		LocalComponent->SetGenerationGridSize(PCGGridSize);
		return;
	}

	const TSubclassOf<UPCGComponentBase> LocalComponentClass = OriginalComponent->GetClass();
	if (!ensureMsgf(LocalComponentClass, TEXT("Partitioned component '%s' designates no local component class."), *OriginalComponent->GetPathName()))
	{
		return;
	}

	Modify(!OriginalComponent->IsInPreviewMode());

	// Create a new local component
	LocalComponent = NewObject<UPCGComponentBase>(this, LocalComponentClass, NAME_None, OriginalComponent->IsInPreviewMode() ? RF_Transient | RF_NonPIEDuplicateTransient : RF_NoFlags);
	LocalComponent->MarkAsLocalComponent();
	LocalComponent->SetGenerationGridSize(PCGGridSize);

	// Note: we'll place the local component prior to the synchronization so that any code that relies on the parent-child relationship works here
	OriginalToLocal.Emplace(OriginalComponent, LocalComponent);
	LocalToOriginalBase.Emplace(LocalComponent, TSoftObjectPtr<UPCGComponentBase>(OriginalComponent));

	// Implementation note: since this is a new component, we need to use the current editing mode only for both the current & serialized editing modes
	LocalComponent->SetEditingMode(/*InEditingMode=*/OriginalComponent->GetEditingMode(), /*InSerializedEditingMode=*/OriginalComponent->GetEditingMode());
	LocalComponent->SynchronizeFromOriginal(OriginalComponent);

	LocalComponent->RegisterComponent();

	// TODO: check if we should use a non-instanced component?
	AddInstanceComponent(LocalComponent);
}

void APCGPartitionActor::RemapGraphInstance(const UPCGComponentBase* OldOriginalComponent, UPCGComponentBase* NewOriginalComponent)
{
	check(OldOriginalComponent && NewOriginalComponent);

	UPCGComponentBase* LocalComponent = GetLocalComponentBase(OldOriginalComponent);

	if (!LocalComponent)
	{
		return;
	}

	// If the old original component was loaded, we can assume we are in a loading phase.
	// In this case, we don't want to dirty or register a transaction
	const bool bIsLoading = OldOriginalComponent->HasAnyFlags(RF_WasLoaded);

	if (!bIsLoading)
	{
		Modify(!LocalComponent->IsInPreviewMode());
	}

	OriginalToLocal.Remove(OldOriginalComponent);
	LocalToOriginalBase.Remove(LocalComponent);

	LocalComponent->SetEditingMode(NewOriginalComponent->GetEditingMode(), NewOriginalComponent->GetSerializedEditingMode());
	LocalComponent->SynchronizeFromOriginal(NewOriginalComponent);
	OriginalToLocal.Emplace(NewOriginalComponent, LocalComponent);
	LocalToOriginalBase.Emplace(LocalComponent, TSoftObjectPtr<UPCGComponentBase>(NewOriginalComponent));

#if WITH_EDITOR
	// When changing original data, it means that the data we have might point to newly stale data, hence we need to force dirty here
	if (!bIsLoading)
	{
		LocalComponent->DirtyGenerated(EPCGComponentDirtyFlag::Actor);
	}
#endif
}

void APCGPartitionActor::RemapLocalComponent(UPCGComponentBase* OldLocalComponent, UPCGComponentBase* NewLocalComponent)
{
	check(OldLocalComponent && NewLocalComponent);

	// The records are keyed by the local component, so a reinstanced local leaves a stale key.
	// Repoint it to the new local and rebuild the derived OriginalToLocal map.
	TSoftObjectPtr<UPCGComponentBase> OriginalComponent;
	if (!LocalToOriginalBase.RemoveAndCopyValue(OldLocalComponent, OriginalComponent))
	{
		return;
	}

	LocalToOriginalBase.Emplace(NewLocalComponent, OriginalComponent);
	RebuildOriginalToLocal();
}

bool APCGPartitionActor::RemoveGraphInstance(UPCGComponentBase* OriginalComponent)
{
	UPCGComponentBase* LocalComponent = GetLocalComponentBase(OriginalComponent);

	if (!LocalComponent)
	{
		// If we don't have a local component, perhaps the original component is already dead,
		// so do some clean up
		CleanupDeadGraphInstancesInternal();
		return false;
	}

#if !WITH_EDITOR
	// When in a cooked build, we have to make sure that we are not removing the graph instance if we were generated offline.
	// Otherwise we can end up in a situation where the original component gets unloaded and the PA is not (because original's bounds are smaller).
	// This would trigger a cleanup, the PA would lose its generated resources, but would still be alive. When the original gets streamed in again,
	// we won't try to regenerate (and throw a warning saying that we have a mismatch between the generated flag on the original and local)
	// NOTE: This is only in a cooked build and not in PIE, because in PIE it is less clear about what should happen when the original dies and the
	// PA does not. Technically, we support tracking and so if the original changes we should update the PAs. This is a flaw in our flow where we don't
	// make the difference between "generated in editor and immutable" and "generated in editor but can change".
	// There is also another check when unregistering PCG Component to know if it is an unload unregister, that happens only in Editor, which should
	// cover the exact case of the PCG Component being streamed out. But deleting the original PCG Component will cleanup the PAs.
	if (OriginalComponent && !OriginalComponent->GetExecutionState().IsManagedByRuntimeGenSystem() && OriginalComponent->IsGeneratedOffline())
	{
		const AActor* OriginalActor = OriginalComponent->GetOwner();
		UE_LOGF(LogPCG, Log, "Original component on actor '%ls' got unloaded but Partition actor '%ls' will not cleanup since it was generated offline. "
			"If it needs to be cleaned up, call Cleanup on the original component first.", OriginalActor ? *OriginalActor->GetName() : TEXT("UNKNOWN"), *GetName());
		return false;
	}
#endif // !WITH_EDITOR

	Modify(!LocalComponent->IsInPreviewMode());

	// Cancel any in-flight generation for the local component while the local<->original mapping is still valid.
	// CancelGeneration runs on the game thread and synchronously waits on active worker tasks, so once it returns
	// no worker thread can be mid-execution resolving this local's Original. Removing the mapping below is then safe.
	// Without this, a worker-thread task (e.g. a grid linkage retrieve) can resolve a null Original in the window
	// between the mapping removal and the cancel that the immediate cleanup performs later.
	LocalComponent->CancelGeneration();

	OriginalToLocal.Remove(OriginalComponent);
	LocalToOriginalBase.Remove(LocalComponent);

	// TODO Add option to not cleanup?
	PCGPartitionActor::CleanupLocalComponentImmediate(LocalComponent);

	// If the component is tagged as "preview-on-load" we shouldn't actually remove it, otherwise we'll cause a change on the actor.
	if (LocalComponent->GetEditingMode() == EPCGEditorDirtyMode::Preview && LocalComponent->GetSerializedEditingMode() == EPCGEditorDirtyMode::LoadAsPreview)
	{
		LocalComponent->UnregisterComponent();
		LoadedPreviewComponents.Emplace(LocalComponent, OriginalComponent);
	}
	else
	{
		LocalComponent->DestroyComponent();
	}

	return OriginalToLocal.IsEmpty() && LoadedPreviewComponents.IsEmpty();
}

void APCGPartitionActor::RemoveLocalComponent(UPCGComponentBase* LocalComponent)
{
	if (!LocalComponent)
	{
		return;
	}

	UPCGComponentBase* OriginalComponent = GetOriginalComponentBase(LocalComponent);

	LocalToOriginalBase.Remove(LocalComponent);
	OriginalToLocal.Remove(OriginalComponent);
}

#if WITH_EDITOR
AActor* APCGPartitionActor::GetSceneOutlinerParent() const
{
	APCGWorldActor* PCGWorldActor = PCGHelpers::FindPCGWorldActor(GetWorld());
	ULevel* Level = GetLevel();

	if (Level && Level->IsPersistentLevel() && PCGWorldActor)
	{
		return PCGWorldActor;
	}
	else
	{
		return Super::GetSceneOutlinerParent();
	}
}

bool APCGPartitionActor::CanEditChange(const FProperty* InProperty) const
{
	if (!Super::CanEditChange(InProperty))
	{
		return false;
	}

	if (InProperty && (InProperty->GetFName() == AActor::GetHLODLayerPropertyName() || InProperty->GetFName() == AActor::GetRuntimeGridPropertyName()))
	{
		return false;
	}

	return true;
}

bool APCGPartitionActor::IsSelectable() const
{
	return IPCGEditorModule::Get() ? IPCGEditorModule::Get()->CanSelectPartitionActors() : true;
}
#endif // WITH_EDITOR

void APCGPartitionActor::PostCreation(const FPCGGridDescriptor& GridDescriptor)
{
	PCGGridSize = GridDescriptor.GetGridSize();
	bUse2DGrid = GridDescriptor.Is2DGrid();
	PCGGridOffset = GridDescriptor.GetGridOffset();

#if WITH_EDITOR
	if (!GetWorld()->IsGameWorld() && !GridDescriptor.IsRuntime())
	{
		// Fetch Non External Assets and assign
		TArray<TSoftObjectPtr<UDataLayerAsset>> DescriptorDataLayerAssets;
		const UExternalDataLayerAsset* DescriptorExternalDataLayerAsset = nullptr;
		GridDescriptor.GetDataLayerAssets(DescriptorDataLayerAssets, DescriptorExternalDataLayerAsset);

		// External DataLayer should have been assigned on Spawn
		ensure(ExternalDataLayerAsset == DescriptorExternalDataLayerAsset);

		DataLayerAssets = DescriptorDataLayerAssets;

		SetHLODLayer(GridDescriptor.GetHLODLayer().LoadSynchronous());
		SetRuntimeGrid(UWorld::IsPartitionedWorld(GetWorld()) ? GridDescriptor.GetRuntimeGrid() : NAME_None);
	}

	// Set only once upon creation, can't change for a Partition Actor
	RuntimeGridDescriptorHash = GridDescriptor.GetRuntimeHash();
	SetGridSize(PCGGridSize);
	UpdateBoundsComponentExtents();

	ensure(GetGridDescriptor() == GridDescriptor);
#endif // WITH_EDITOR

	RegisterPCG();

	bWasPostCreatedLoaded = true;
}

bool APCGPartitionActor::IsSafeForDeletion() const
{
	ensure(IsInGameThread());
	for (const TObjectPtr<UPCGComponentBase>& OriginalComponent : GetAllOriginalComponentBases())
	{
		if (OriginalComponent && (OriginalComponent->IsGenerating() || OriginalComponent->IsCleaningUp()))
		{
			return false;
		}
	}

	return true;
}

bool APCGPartitionActor::HasLocalPCGComponents() const
{
	return LocalToOriginalBase.Num() > 0;
}

TSet<TObjectPtr<UPCGComponentBase>> APCGPartitionActor::GetAllLocalComponentBases() const
{
	TSet<TObjectPtr<UPCGComponentBase>> ResultComponents;
	LocalToOriginalBase.GetKeys(ResultComponents);

	return ResultComponents;
}

TSet<TObjectPtr<UPCGComponentBase>> APCGPartitionActor::GetAllOriginalComponentBases() const
{
	TSet<TObjectPtr<UPCGComponentBase>> ResultComponents;
	for (const TPair<TObjectKey<UPCGComponentBase>, TObjectPtr<UPCGComponentBase>>& OriginalPair : OriginalToLocal)
	{
		if (UPCGComponentBase* OriginalComponent = OriginalPair.Key.ResolveObjectPtr())
		{
			ResultComponents.Add(OriginalComponent);
		}
	}

	return ResultComponents;
}

TSet<TObjectPtr<UPCGComponent>> APCGPartitionActor::GetAllLocalPCGComponents() const
{
	TSet<TObjectPtr<UPCGComponent>> ResultComponents;
	for (const TPair<TObjectPtr<UPCGComponentBase>, TSoftObjectPtr<UPCGComponentBase>>& Record : LocalToOriginalBase)
	{
		if (UPCGComponent* LocalComponent = Cast<UPCGComponent>(Record.Key))
		{
			ResultComponents.Add(LocalComponent);
		}
	}

	return ResultComponents;
}

TSet<TObjectPtr<UPCGComponent>> APCGPartitionActor::GetAllOriginalPCGComponents() const
{
	TSet<TObjectPtr<UPCGComponent>> ResultComponents;
	for (const TPair<TObjectKey<UPCGComponentBase>, TObjectPtr<UPCGComponentBase>>& OriginalPair : OriginalToLocal)
	{
		if (UPCGComponent* OriginalComponent = Cast<UPCGComponent>(OriginalPair.Key.ResolveObjectPtr()))
		{
			ResultComponents.Add(OriginalComponent);
		}
	}

	return ResultComponents;
}

UPCGSubsystem* APCGPartitionActor::GetSubsystem() const
{
	return UPCGSubsystem::GetInstance(GetWorld());
}

#if WITH_EDITOR
bool APCGPartitionActor::ChangeTransientState(UPCGComponentBase* OriginalComponent, EPCGEditorDirtyMode EditingMode)
{
	check(OriginalComponent);

	// First, propagate the transient state to the matching local component if any
	if (UPCGComponentBase* LocalComponent = GetLocalComponentBase(OriginalComponent))
	{
		LocalComponent->SetEditingMode(/*CurrentEditingMode=*/EditingMode, /*SerializedEditingMode=*/EditingMode);
		LocalComponent->ChangeTransientState(EditingMode);
	}

	// Then, when switching to anything but preview, we must get rid of any still-loaded components that would have been removed otherwise
	if (EditingMode != EPCGEditorDirtyMode::Preview)
	{
		TArray<UPCGComponentBase*> LocalComponentsToDelete;

		for (const auto& LoadedPreviewLocalToOriginal : LoadedPreviewComponents)
		{
			if (LoadedPreviewLocalToOriginal.Value == OriginalComponent)
			{
				LocalComponentsToDelete.Add(LoadedPreviewLocalToOriginal.Key);
			}
		}

		// Streamlined version of RemoveGraphInstance
		Modify(!LocalComponentsToDelete.IsEmpty());

		for (UPCGComponentBase* LocalComponent : LocalComponentsToDelete)
		{
			LoadedPreviewComponents.Remove(LocalComponent);
			LocalComponent->ChangeTransientState(EditingMode);
			PCGPartitionActor::CleanupLocalComponentImmediate(LocalComponent);
			LocalComponent->DestroyComponent();
		}
	}

	return OriginalToLocal.IsEmpty() && LoadedPreviewComponents.IsEmpty();
}

void APCGPartitionActor::UpdateBoundsComponentExtents()
{
	// Disable BoundsComponent if in 2D
	if (BoundsComponent && !bUse2DGrid)
	{
		BoundsComponent->SetBoxExtent(GetFixedBounds().GetExtent());
	}
}
#endif // WITH_EDITOR

FString APCGPartitionActor::GetPCGPartitionActorName(uint32 GridSize, const FIntVector& GridCoords, bool bRuntimeGenerated)
{
	FPCGGridDescriptor GridDescriptor = FPCGGridDescriptor()
		.SetGridSize(GridSize)
		.SetIsRuntime(bRuntimeGenerated);
	return GetPCGPartitionActorName(GridDescriptor, GridCoords);
}

FString APCGPartitionActor::GetPCGPartitionActorName(const FPCGGridDescriptor& GridDescriptor, const FIntVector& GridCoords)
{
	return GridDescriptor.GetPartitionActorName(GridCoords);
}
