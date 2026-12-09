// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "PCGComponentBase.h"

#include "PCGContext.h"
#include "PCGCustomVersion.h"
#include "PCGGraph.h"
#include "PCGInputOutputSettings.h"
#include "PCGManagedResource.h"
#include "PCGManagedActors.h"
#include "PCGManagedComponent.h"
#include "PCGModule.h"
#include "PCGNode.h"
#include "PCGSubgraph.h"
#include "PCGSubsystem.h"
#include "Graph/PCGGraphPerExecutionCache.h"
#include "Graph/PCGStackContext.h"
#include "Grid/PCGPartitionActor.h"
#include "Helpers/PCGActorHelpers.h"
#include "Helpers/PCGBlueprintHelpers.h"
#include "Helpers/PCGHelpers.h"
#include "Subsystems/IPCGBaseSubsystem.h"
#include "Utils/PCGGeneratedResourcesLogging.h"
#include "Utils/PCGGraphExecutionLogging.h"

#include "Algo/Transform.h"
#include "Containers/Ticker.h"
#include "CoreGlobals.h"
#include "Engine/Level.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Misc/ScopeLock.h"
#include "Templates/UnrealTemplate.h"
#include "UObject/Package.h"
#include "UObject/UObjectGlobals.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(PCGComponentBase)

#if WITH_EDITOR
#include "Editor.h"
#include "EditorActorFolders.h"
#include "Misc/ITransactionObjectAnnotation.h"
#include "UObject/UnrealType.h"
#endif

#define LOCTEXT_NAMESPACE "UPCGComponentBase"

namespace PCGComponentBase
{
	static TAutoConsoleVariable<bool> CVarDisableStealingForFlattenInPostProcessGraph(
		TEXT("pcg.Advanced.DisableStealingForFlattenInPostProcessGraph"),
		false,
		TEXT("At the end of execution, generated output data is flattened in place if it can be stolen, but it can be disabled if it has unwanted side effects."));

	static TAutoConsoleVariable<bool> CVarDeletePreviewResourcesWhenUnloading(
		TEXT("pcg.Advanced.DeletePreviewResourcesWhenUnloading"),
		true,
		TEXT("Delete generated preview resources (actors) when PCG Component gets unloaded."));

#if WITH_EDITOR
	static TAutoConsoleVariable<bool> CVarEnableLocalRefreshForPCGComponentDependencies(
		TEXT("pcg.EnableLocalRefreshForPCGComponentDependencies"),
		true,
		TEXT("When a partitioned component depends on another partitioned component, only react to local changes. Can be disabled if it has unwanted side effects."));
#endif // WITH_EDITOR

#if WITH_EDITORONLY_DATA
	[[nodiscard]] double RoundTrackingPriority(double InTrackingPriority)
	{
		// Round to 4 decimals (10^4)
		constexpr double Factor = 10000;
		return FMath::RoundToDouble(InTrackingPriority * Factor) / Factor;
	}
#endif // WITH_EDITORONLY_DATA

#if WITH_EDITOR
	void CaptureTrackedKeys(const FPCGSelectionKeyToSettingsMap& InKeysToSettings, TArray<FPCGTrackedKeyInstanceData>& OutTrackedKeys)
	{
		for (const TPair<FPCGSelectionKey, TArray<FPCGSettingsAndCulling>>& KeyToSettings : InKeysToSettings)
		{
			for (const FPCGSettingsAndCulling& SettingsAndCulling : KeyToSettings.Value)
			{
				OutTrackedKeys.Add(FPCGTrackedKeyInstanceData{ KeyToSettings.Key, SettingsAndCulling.Key, SettingsAndCulling.Value });
			}
		}
	}

	FPCGSelectionKeyToSettingsMap RestoreTrackedKeys(const TArray<FPCGTrackedKeyInstanceData>& InTrackedKeys)
	{
		FPCGSelectionKeyToSettingsMap KeysToSettings;
		for (const FPCGTrackedKeyInstanceData& TrackedKey : InTrackedKeys)
		{
			KeysToSettings.FindOrAdd(TrackedKey.SelectionKey).Add({ TrackedKey.Settings, TrackedKey.bValue });
		}

		return KeysToSettings;
	}
#endif // WITH_EDITOR
}

UPCGComponentBase::UPCGComponentBase(const FObjectInitializer& InObjectInitializer)
	: Super(InObjectInitializer)
{
	SetFlags(RF_Transactional);
	GraphInstance = InObjectInitializer.CreateDefaultSubobject<UPCGGraphInstance>(this, TEXT("PCGGraphInstance"));
}

#if WITH_EDITOR
void UPCGComponentBase::AddReferencedObjects(UObject* InThis, FReferenceCollector& Collector)
{
	UPCGComponentBase* This = CastChecked<UPCGComponentBase>(InThis);

	This->ExecutionInspection.AddReferencedObjects(Collector);

	Super::AddReferencedObjects(This, Collector);
}
#endif // WITH_EDITOR

void UPCGComponentBase::Serialize(FArchive& Ar)
{
	LLM_SCOPE_BYTAG(PCG);

	Ar.UsingCustomVersion(FPCGCustomVersion::GUID);

#if WITH_EDITOR
	// Preview generation must not overwrite the persistent saved result: the loaded content is what gets written.
	// The abstract CDO has no execution state and nothing to swap.
	const bool bIsPreviewSave = !Ar.IsLoading() && !HasAnyFlags(RF_ClassDefaultObject) && GetExecutionState().IsInPreviewMode();

	TArray<TObjectPtr<UPCGManagedResource>> GeneratedResourcesCopy;
	FPCGDataCollection GeneratedGraphOutputCopy;

	if (bIsPreviewSave)
	{
		FPCGManagedResourceContainerHelper ContainerHelper(this);
		ContainerHelper.BeginPreviewSave(GeneratedResourcesCopy);

		GeneratedGraphOutputCopy = GeneratedGraphOutput;
		GeneratedGraphOutput = LoadedPreviewGeneratedGraphOutput;
	}
#endif // WITH_EDITOR

	Super::Serialize(Ar);

#if WITH_EDITOR
	if (bIsPreviewSave)
	{
		FPCGManagedResourceContainerHelper ContainerHelper(this);
		ContainerHelper.EndPreviewSave(GeneratedResourcesCopy);
		GeneratedGraphOutput = MoveTemp(GeneratedGraphOutputCopy);
	}
#endif // WITH_EDITOR

#if WITH_EDITORONLY_DATA
	if (!Ar.IsCooking() && !Ar.IsLoadingFromCookedPackage() && Ar.CustomVer(FPCGCustomVersion::GUID) >= FPCGCustomVersion::DynamicTrackingKeysSerializedInComponent)
	{
		ChangeTracker.Serialize(Ar);
	}
#endif // WITH_EDITORONLY_DATA
}

void UPCGComponentBase::PostLoad()
{
	LLM_SCOPE_BYTAG(PCG);
	Super::PostLoad();

#if WITH_EDITOR
	// Debug resources are transient and will generate null entries on save, clean them up here
	FPCGManagedResourceContainerHelper ContainerHelper(this);
	ContainerHelper.RemoveManagedResourceNoLock(nullptr);

	// We can never be generated if we have no graph
	if (!GetGraph())
	{
		bGenerated = false;
	} // We can never be generated if we are a CDO
	else if (IsTemplate())
	{
		// It is possible to create a Blueprint from an Actor containing a generated PCG Component.
		// Eventually this shouldn't be possible but for data that has already been saved, we fix it up here.
		bGenerated = false;
		GeneratedGraphOutput.Reset();
	}

	MigrateDeprecatedManagedResources();
	UpdateTrackingCache();
	BindGraphInstanceCallbacks();

	// Force dirty to be false on load. We should never refresh on load.
	bDirtyGenerated = false;

	CurrentEditingMode = ResolveEditingModeOnLoad();

	if (CurrentEditingMode == EPCGEditorDirtyMode::Preview)
	{
		// Forced into preview by the leaf policy: the loaded content becomes transient.
		if (CurrentEditingMode != SerializedEditingMode)
		{
			ChangeTransientState(CurrentEditingMode);
		}

		bGenerated = false;
	}
	else if (CurrentEditingMode == EPCGEditorDirtyMode::LoadAsPreview && !PCGHelpers::IsRuntimeOrPIE() && bGenerated)
	{
		CurrentEditingMode = EPCGEditorDirtyMode::Preview;
		MarkResourcesAsTransientOnLoad();
		LoadedPreviewGeneratedGraphOutput = GeneratedGraphOutput;
		bDirtyGenerated = PCGSystemSwitches::CVarDirtyLoadAsPreviewOnLoad.GetValueOnAnyThread();
	}
#endif // WITH_EDITOR

	bGeneratedOffline = bGenerated;
}

void UPCGComponentBase::PostInitProperties()
{
	LLM_SCOPE_BYTAG(PCG);
	Super::PostInitProperties();

#if WITH_EDITOR
	// During loading, GraphInstance can still reference the archetype's subobject.
	// Bind in PostLoad once the component's own instance has been resolved.
	if (!HasAnyFlags(RF_NeedLoad | RF_NeedPostLoad))
	{
		BindGraphInstanceCallbacks();
	}
#endif // WITH_EDITOR
}

void UPCGComponentBase::BeginDestroy()
{
	// BeginDestroy will end up calling OnComponentDestroyed and in this specific case we don't want to rename our Outputs to transient package.
	// Known case where GeneratedGraphOutput can be non empty here is the editor exit purge.
	GeneratedGraphOutput.Reset();
	PerPinGeneratedOutput.Reset();

#if WITH_EDITOR
	if (GraphInstance)
	{
		GraphInstance->OnGraphChangedDelegate.RemoveAll(this);
	}

	// For the special case where a component is part of a reconstruction script (from a BP),
	// but gets destroyed immediately, we need to force the unregistering.
	if (UPCGSubsystem* PCGSubsystem = GetSubsystem())
	{
		PCGSubsystem->UnregisterExecutionSource(this, /*bForce=*/true);
	}
#endif // WITH_EDITOR

	Super::BeginDestroy();
}

#if WITH_EDITOR
bool UPCGComponentBase::Modify(const bool bAlwaysMarkDirty)
{
	const bool bResult = Super::Modify(bAlwaysMarkDirty);

	// UActorComponent::Modify forwards BP construction-script components to the owner, which would skip recording the component.
	// Implementation Note: SaveObject is idempotent, so this should be okay.
	SaveToTransactionBuffer(this, /*bMarkDirty=*/false);

	return bResult;
}

void UPCGComponentBase::PostEditImport()
{
	LLM_SCOPE_BYTAG(PCG);
	Super::PostEditImport();

	BindGraphInstanceCallbacks();
	UpdateTrackingCache();
}

void UPCGComponentBase::PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent)
{
	LLM_SCOPE_BYTAG(PCG);

	if (!PropertyChangedEvent.Property || !IsValidChecked(this))
	{
		Super::PostEditChangeProperty(PropertyChangedEvent);
		return;
	}

	// The editing mode is transient: apply it before Super, whose construction script re-run may replace this component.
	// An edit from the user's point of view changes the serialized mode too.
	if (PropertyChangedEvent.Property->GetFName() == GET_MEMBER_NAME_CHECKED(UPCGComponentBase, CurrentEditingMode))
	{
		SetEditingMode(CurrentEditingMode, CurrentEditingMode);
		ChangeTransientState(CurrentEditingMode);
	}

	// A construction script re-run inside Super replaces this component; the replacement inherits the flag so that it regenerates.
	const bool bWasDirtyGenerated = bDirtyGenerated;
	bDirtyGenerated = true;

	Super::PostEditChangeProperty(PropertyChangedEvent);

	if (!IsValidChecked(this))
	{
		return;
	}

	bDirtyGenerated = bWasDirtyGenerated;

	OnEditorPropertyChanged(PropertyChangedEvent);
}

void UPCGComponentBase::OnEditorPropertyChanged(const FPropertyChangedEvent& PropertyChangedEvent)
{
	const FName PropName = PropertyChangedEvent.Property->GetFName();

	if (PropName == GET_MEMBER_NAME_CHECKED(UPCGComponentBase, GraphInstance))
	{
		// Changes to the graph instance are notified through OnGraphChanged.
	}
	else if (PropName == GET_MEMBER_NAME_CHECKED(UPCGComponentBase, Seed))
	{
		DirtyGenerated();
		Refresh();
	}
	else if (PropName == GET_MEMBER_NAME_CHECKED(UPCGComponentBase, TrackingPriority))
	{
		TrackingPriority = PCGComponentBase::RoundTrackingPriority(TrackingPriority);

		DirtyGenerated();
		Refresh();
	}
	else if (PropName == GET_MEMBER_NAME_CHECKED(UPCGComponentBase, CurrentEditingMode))
	{
		// Applied in PostEditChangeProperty, before the edit could replace the component.
	}
	else
	{
		Refresh();
	}
}

void UPCGComponentBase::PreEditUndo()
{
	Super::PreEditUndo();

	// The bounds must survive the undo so the restored resources and the mapping stay consistent.
	LastGeneratedBoundsPriorToUndo = LastGeneratedBounds;

	// The transient state is not transacted: the editing mode the undo restores is compared with this one and reapplied.
	LastEditingModePriorToUndo = CurrentEditingMode;
}

void UPCGComponentBase::PostEditUndo()
{
	LastGeneratedBounds = LastGeneratedBoundsPriorToUndo;

	// Undo could have restored references to resources that got cleaned up, so drop any dead entries.
	{
		FPCGManagedResourceContainerHelper ContainerHelper(this);
		UE::TScopeLock ResourcesLock(GeneratedResourcesLock);
		if (ContainerHelper.AreResourcesAccessible())
		{
			const TArray<TObjectPtr<UPCGManagedResource>>& ManagedResources = ContainerHelper.GetConstManagedResourcesNoLock();
			for (int32 ResourceIndex = ManagedResources.Num() - 1; ResourceIndex >= 0; --ResourceIndex)
			{
				const UPCGManagedResource* Resource = ManagedResources[ResourceIndex];
				if (!IsValid(Resource) || Resource->GetOuter() != this)
				{
					ContainerHelper.RemoveManagedResourceAtNoLock(ResourceIndex);
				}
			}
		}
	}

	if (LastEditingModePriorToUndo != CurrentEditingMode)
	{
		ChangeTransientState(CurrentEditingMode);
		LastEditingModePriorToUndo = CurrentEditingMode;
	}

	RestoreStateAfterUndo();

	if (IsValid(GraphInstance))
	{
		if (IsValid(this))
		{
			// An instance-added component can be restored without its graph instance participating in the transaction.
			GraphInstance->SetupCallbacks();
			if (!GraphInstance->OnGraphChangedDelegate.IsBoundToObject(this))
			{
				BindGraphInstanceCallbacks();
			}
		}
		else
		{
			// Undoing creation or redoing deletion does not call OnComponentDestroyed.
			GraphInstance->OnGraphChangedDelegate.RemoveAll(this);
			GraphInstance->TeardownCallbacks();
		}
	}

	UpdateTrackingCache();
	DirtyGenerated(EPCGComponentDirtyFlag::All);

	if (UPCGSubsystem* Subsystem = GetSubsystem())
	{
		Subsystem->UpdateTracking(this);
	}

	if (bGenerated)
	{
		// Cancel existing means a refresh will always be scheduled even if another refresh was pending. If an undo
		// operation removes the component, a valid refresh task ID is set but the refresh task itself will fail
		// and leave the valid task ID hanging on the component. Forcing here means if we later retrieve this state
		// from the undo/redo buffer, the refresh will be forced which will reset the state.
		Refresh(EPCGChangeType::Structural | EPCGChangeType::GenerationGrid, /*bCancelExistingRefresh=*/true);
	}

	Super::PostEditUndo();
}

void UPCGComponentBase::PostEditUndo(TSharedPtr<ITransactionObjectAnnotation> TransactionAnnotation)
{
	PCG::Transaction::RestoreFromAnnotation(*this, TransactionAnnotation);

	// Preserve annotation dispatch without invoking a derived parameterless override.
	UPCGComponentBase::PostEditUndo();
}

TSharedPtr<ITransactionObjectAnnotation> UPCGComponentBase::FactoryTransactionAnnotation(const ETransactionAnnotationCreationMode InCreationMode) const
{
	return InCreationMode == ETransactionAnnotationCreationMode::DefaultInstance ? PCG::Transaction::CreateAnnotation() : PCG::Transaction::CreateAnnotation(*this);
}
#endif // WITH_EDITOR

void UPCGComponentBase::BeginPlay()
{
	LLM_SCOPE_BYTAG(PCG);
	Super::BeginPlay();

#if WITH_EDITOR
	// Disable auto-refreshing on preview actors until we have something more robust on the execution side.
	if (IsOwnedByEditorPreviewActor())
	{
		return;
	}
#endif

	// Register itself to the PCGSubsystem, to map the component to all its corresponding PartitionActors if it is partition among other things.
	if (UPCGSubsystem* Subsystem = GetSubsystem())
	{
		ensure(!bGenerated || LastGeneratedBounds.IsValid);
		Subsystem->RegisterOrUpdateExecutionSource(this);
	}
}

void UPCGComponentBase::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	// General comment: we shouldn't usually be cleaning up resources in the EndPlay call.
	// There might be an exception currently with unregistering of Local components (UE-215065) which needs fixing.

	// Always try to unregister itself, if it doesn't exist, it will early out.
	// Just making sure that we don't left some resources registered while dead.
	if (UPCGSubsystem* Subsystem = GetSubsystem())
	{
		Subsystem->CancelGeneration(this);
		Subsystem->UnregisterExecutionSource(this);
	}

	FPCGManagedResourceContainerHelper ContainerHelper(this);
	ContainerHelper.EndPlay();

	Super::EndPlay(EndPlayReason);
}

void UPCGComponentBase::OnRegister()
{
	LLM_SCOPE_BYTAG(PCG);
	Super::OnRegister();

#if WITH_EDITOR
	bUnregisteredThroughUnloading = false;

	// Disable auto-refreshing on preview actors until we have something more robust on the execution side.
	if (IsOwnedByEditorPreviewActor())
	{
		return;
	}

	// We can't register to the subsystem in OnRegister if we are at runtime because
	// the landscape can be not loaded yet.
	// It will be done in BeginPlay at runtime.
	if (!PCGHelpers::IsRuntimeOrPIE() && GetWorld())
	{
		if (UPCGSubsystem* Subsystem = GetSubsystem())
		{
			ensure(!bGenerated || LastGeneratedBounds.IsValid);
			Subsystem->RegisterOrUpdateExecutionSource(this, bGenerated);
		}
	}
	
	// Editing the owning actor can cancel a grid refresh while re-registering its components.
	if (bPendingGenerationGridChange && GetWorld() && GetWorld()->WorldType == EWorldType::Editor)
	{
		Refresh(EPCGChangeType::GenerationGrid);
	}
#endif // WITH_EDITOR
}

void UPCGComponentBase::OnUnregister()
{
#if WITH_EDITOR
	if (UPCGSubsystem* Subsystem = GetSubsystem())
	{
		// Track if Component got unregistered through unloading (not property changes / blueprint construction)
		bUnregisteredThroughUnloading = Subsystem->IsComponentBeingUnloaded(this);

		if (!PCGHelpers::IsRuntimeOrPIE())
		{
			Subsystem->CancelGeneration(this);
		}

		// Always unregister here if we are being unloaded (we are not being re-registered)
		if (bUnregisteredThroughUnloading)
		{
			Subsystem->UnregisterExecutionSource(this, /*bForce=*/true);
		}
	}

	// We shouldn't cleanup resources in OnUnregister in most persistent cases.
	// This specific case is to handle World Partition unloading of actors where our actor might have a PCG Component which generated some Preview Resources.
	// In this case we do want to release those resources and the actors they might hold on to. If we don't those actors become orphaned and we might end up with duplicates when reloading the component.
	TSet<TSoftObjectPtr<AActor>> ActorsToDelete;
	{
		FPCGManagedResourceContainerHelper ContainerHelper(this);
		UE::TScopeLock ResourcesLock(GeneratedResourcesLock);
		if (ensure(ContainerHelper.AreResourcesAccessible()))
		{
			const bool bCleanupPersistentResources = bUnregisteredThroughUnloading && PCGComponentBase::CVarDeletePreviewResourcesWhenUnloading.GetValueOnAnyThread() && GetExecutionState().IsInPreviewMode();

			for (UPCGManagedResource* ManagedResource : ContainerHelper.GetConstManagedResourcesNoLock())
			{
				if (ManagedResource)
				{
					// Make sure resource is indeed a transient/preview resource
					const bool bReleasePersistent = bCleanupPersistentResources &&
						!ManagedResource->IsMarkedTransientOnLoad() &&
						!ContainerHelper.GetConstLoadedPreviewResourcesNoLock().Contains(ManagedResource);

					if (bReleasePersistent || ManagedResource->ReleaseOnTeardown())
					{
						ManagedResource->Release(/*bHardRelease=*/true, ActorsToDelete);
					}
				}
			}
		}
	}

	if (!ActorsToDelete.IsEmpty())
	{
		// Dispatch delete of actors to next tick
		::ExecuteOnGameThread(UE_SOURCE_LOCATION, [WeakWorld = TWeakObjectPtr<UWorld>(GetWorld()), InActorsToDelete = MoveTemp(ActorsToDelete)]()
		{
			LLM_SCOPE_BYTAG(PCG);

			if (UWorld* World = WeakWorld.Get())
			{
				UPCGActorHelpers::DeleteActors(World, InActorsToDelete.Array());
			}
		});
	}
#endif // WITH_EDITOR

	Super::OnUnregister();
}

void UPCGComponentBase::OnComponentDestroyed(bool bDestroyingHierarchy)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(UPCGComponentBase::OnComponentDestroyed);
#if WITH_EDITOR
	// BeginDestroy is not called immediately when a component is destroyed. Therefore callbacks are not cleaned
	// until GC is ran, and can stack up with BP reconstruction scripts. Force the removal of callbacks here. If the component
	// is dead, we don't want to react to callbacks anyway.
	if (GraphInstance)
	{
		GraphInstance->OnGraphChangedDelegate.RemoveAll(this);
		GraphInstance->TeardownCallbacks();
	}

	// Ignore cases where the component is destroyed but generated content should not be deleted (e.g. construction scripts, WP unload, etc.).
	const UWorld* World = GetWorld();
	const bool bShouldDestroyResources = World
		&& World->WorldType == EWorldType::Editor
		&& !World->IsBeingCleanedUp()
		&& !PCGHelpers::IsRuntimeOrPIE()
		&& !IsRunningCommandlet()
		&& !GIsTransacting
		&& !GIsReconstructingBlueprintInstances
		&& !bUnregisteredThroughUnloading
		&& !HasAnyFlags(RF_ClassDefaultObject | RF_ArchetypeObject | RF_BeginDestroyed);

	if (bShouldDestroyResources)
	{
		Modify();

		// Releasing resources must stay out of the transaction buffer.
		TGuardValue<ITransaction*> SuppressTransaction(GUndo, nullptr);

		if (UPCGSubsystem* Subsystem = GetSubsystem(); Subsystem && IsGenerating())
		{
			Subsystem->CancelGeneration(this);
		}

		FPCGManagedResourceContainerHelper ContainerHelper(this);
		if (ContainerHelper.AreResourcesAccessible())
		{
			ContainerHelper.Cleanup(/*bReleaseManagedResources=*/true);
		}
	}

#endif // WITH_EDITOR

	OnComponentDestroyedBeforeUnregister();

#if WITH_EDITOR
	// Don't do the unregister in OnUnregister, because we have flows where the component gets Unregistered/Registered without getting destroyed.
	if (UPCGSubsystem* Subsystem = GetSubsystem())
	{
		if (!PCGHelpers::IsRuntimeOrPIE())
		{
			Subsystem->UnregisterExecutionSource(this);
		}

		if (IsCreatedByConstructionScript())
		{
			Subsystem->SetConstructionScriptSourceComponent(this);
		}
	}
#endif // WITH_EDITOR

	Super::OnComponentDestroyed(bDestroyingHierarchy);
}

void UPCGComponentBase::OnComponentDestroyedBeforeUnregister()
{
	if (APCGPartitionActor* PartitionActor = Cast<APCGPartitionActor>(GetOwner()))
	{
		PartitionActor->RemoveLocalComponent(this);
	}
}

const UPCGComponentBase* UPCGComponentBase::FindConstructionScriptSourceComponent(const UPCGComponentBase* InFallback) const
{
#if WITH_EDITOR
	if (UPCGSubsystem* Subsystem = GetSubsystem())
	{
		UPCGComponentBase* RecordedSourceComponent = nullptr;
		if (Subsystem->RemoveAndCopyConstructionScriptSourceComponent(GetOwner(), GetFName(), RecordedSourceComponent))
		{
			return RecordedSourceComponent;
		}
	}
#endif // WITH_EDITOR

	return InFallback;
}

void UPCGComponentBase::CompleteReconstruction(const UPCGComponentBase* InConstructionSourceComponent)
{
	if (InConstructionSourceComponent)
	{
		const FPCGManagedResourceConstContainerHelper ConstructionContainerHelper(InConstructionSourceComponent);

		// Critical: LastGeneratedBounds
		LastGeneratedBounds = InConstructionSourceComponent->LastGeneratedBounds;

		// Duplicate generated resources + retarget them
#if WITH_EDITOR
		TMap<TObjectPtr<UPCGManagedResource>, TObjectPtr<UPCGManagedResource>> GeneratedResourceMapping;
#endif
		TArray<TObjectPtr<UPCGManagedResource>> DuplicatedResources;
		for (const TObjectPtr<UPCGManagedResource>& Resource : ConstructionContainerHelper.GetConstManagedResourcesNoLock())
		{
			if (Resource)
			{
				UPCGManagedResource* DuplicatedResource = CastChecked<UPCGManagedResource>(StaticDuplicateObject(Resource, this, FName()));
				DuplicatedResource->PostApplyToComponent();
				DuplicatedResources.Add(DuplicatedResource);

#if WITH_EDITOR
				GeneratedResourceMapping.Add(Resource, DuplicatedResource);
#endif
			}
		}

		if (DuplicatedResources.Num() > 0)
		{
			SetManagedResources(MoveTemp(DuplicatedResources));
		}

#if WITH_EDITOR
		TArray<TObjectPtr<UPCGManagedResource>> DuplicateLoadedPreviewResources;
		for (const TObjectPtr<UPCGManagedResource>& Resource : ConstructionContainerHelper.GetConstLoadedPreviewResourcesNoLock())
		{
			if (Resource)
			{
				UPCGManagedResource* DuplicatedResource = nullptr;
				if (TObjectPtr<UPCGManagedResource>* FoundDuplicate = GeneratedResourceMapping.Find(Resource))
				{
					DuplicatedResource = *FoundDuplicate;
				}
				else
				{
					DuplicatedResource = CastChecked<UPCGManagedResource>(StaticDuplicateObject(Resource, this, FName()));
					DuplicatedResource->PostApplyToComponent();
				}
				DuplicateLoadedPreviewResources.Add(DuplicatedResource);
			}
		}

		if (DuplicateLoadedPreviewResources.Num() > 0)
		{
			FPCGManagedResourceContainerHelper ContainerHelper(this);
			ContainerHelper.SetLoadedPreviewResourcesNoLock(MoveTemp(DuplicateLoadedPreviewResources));
		}

		LoadedPreviewGeneratedGraphOutput = InConstructionSourceComponent->LoadedPreviewGeneratedGraphOutput;

		for (FPCGTaggedData& LoadedPreviewTaggedData : LoadedPreviewGeneratedGraphOutput.TaggedData)
		{
			if (LoadedPreviewTaggedData.Data)
			{
				LoadedPreviewTaggedData.Data = CastChecked<UPCGData>(StaticDuplicateObject(LoadedPreviewTaggedData.Data.Get(), this));
			}
		}

		bWasGeneratedThisSession = InConstructionSourceComponent->bWasGeneratedThisSession;

		ExecutionInspection.InspectionCounter = InConstructionSourceComponent->ExecutionInspection.InspectionCounter;
#endif // WITH_EDITOR

		SourceDataContainer = InConstructionSourceComponent->SourceDataContainer;
	}

#if WITH_EDITOR
	// Reconnect callbacks
	if (GraphInstance)
	{
		GraphInstance->SetupCallbacks();
		BindGraphInstanceCallbacks();
	}
#endif // WITH_EDITOR

	if (InConstructionSourceComponent)
	{
		if (UPCGSubsystem* Subsystem = GetSubsystem())
		{
			const bool bDoActorMapping = bGenerated || PCGHelpers::IsRuntimeOrPIE();
			Subsystem->RemapExecutionSource(InConstructionSourceComponent, this, bDoActorMapping);
		}

#if WITH_EDITOR
		// Disconnect callbacks on source.
		if (InConstructionSourceComponent->GraphInstance)
		{
			InConstructionSourceComponent->GraphInstance->TeardownCallbacks();
		}
#endif // WITH_EDITOR
	}
}

#if WITH_EDITOR
void UPCGComponentBase::RestoreConstructionScriptEditorState(const UPCGComponentBase* InConstructionSourceComponent)
{
	if (InConstructionSourceComponent)
	{
		bDirtyGenerated = InConstructionSourceComponent->bDirtyGenerated;
		TrackingPriority = PCGComponentBase::RoundTrackingPriority(TrackingPriority);
	}
}

bool UPCGComponentBase::IsOwnedByEditorPreviewActor() const
{
	const AActor* Owner = GetOwner();
	return Owner && Owner->bIsEditorPreviewActor;
}

void UPCGComponentBase::BindGraphInstanceCallbacks()
{
	if (GraphInstance)
	{
		GraphInstance->OnGraphChangedDelegate.RemoveAll(this);
		GraphInstance->OnGraphChangedDelegate.AddUObject(this, &UPCGComponentBase::OnGraphChanged);
	}
}

void UPCGComponentBase::MarkResourcesAsTransientOnLoad()
{
	FPCGManagedResourceContainerHelper ContainerHelper(this);
	ContainerHelper.MarkResourcesAsTransientOnLoad();

	// Force duplicate owner for PIE so that transient changes are reflected in game
	if (AActor* Owner = GetOwner())
	{
		Owner->bForceDuplicateInPIE = true;
	}
}

bool UPCGComponentBase::ChangeGeneratedContentTransientState(EPCGEditorDirtyMode NewEditingMode)
{
	FPCGManagedResourceContainerHelper ContainerHelper(this);
	bool bShouldMarkDirty = ContainerHelper.ChangeTransientState(NewEditingMode);

	if (NewEditingMode != EPCGEditorDirtyMode::Preview)
	{
		bShouldMarkDirty |= (LoadedPreviewGeneratedGraphOutput != GeneratedGraphOutput);
		LoadedPreviewGeneratedGraphOutput.Reset();
	}

	return bShouldMarkDirty;
}

void UPCGComponentBase::ChangeTransientState(EPCGEditorDirtyMode NewEditingMode)
{
	TGuardValue<ITransaction*> SuppressTransaction(GUndo, nullptr);

	const bool bGeneratedContentChanged = ChangeGeneratedContentTransientState(NewEditingMode);
	OnTransientStateChanged(NewEditingMode, bGeneratedContentChanged);
}

void UPCGComponentBase::OnTransientStateChanged(EPCGEditorDirtyMode NewEditingMode, bool bGeneratedContentChanged)
{
	if (IsLocalComponent())
	{
		// A preview local component is not saved with its partition actor. The package is dirtied before the component turns transient, as a transient object cannot dirty it anymore.
		if (NewEditingMode == EPCGEditorDirtyMode::Preview)
		{
			MarkPackageDirty();
			SetFlags(RF_Transient);
		}
		else
		{
			ClearFlags(RF_Transient);
		}

		ForEachObjectWithOuter(this, [NewEditingMode](UObject* Object)
		{
			if (NewEditingMode == EPCGEditorDirtyMode::Preview)
			{
				Object->SetFlags(RF_Transient);
			}
			else
			{
				Object->ClearFlags(RF_Transient);
			}
		});

		if (NewEditingMode != EPCGEditorDirtyMode::Preview)
		{
			MarkPackageDirty();
		}
	}
	else if (bGeneratedContentChanged)
	{
		MarkPackageDirty();
	}
	
	// Un-transient PAs if needed and propagate the call
	if (IsPartitioned())
	{
		if (UPCGSubsystem* Subsystem = GetSubsystem())
		{
			Subsystem->PropagateEditingModeToLocalComponents(this, NewEditingMode);
		}
	}
}
#endif // WITH_EDITOR

bool UPCGComponentBase::CanPartition() const
{
	return Cast<APCGPartitionActor>(GetOwner()) == nullptr;
}

bool UPCGComponentBase::HasPartitionStateChanged() const
{
	const UPCGSubsystem* Subsystem = GetSubsystem();
	return Subsystem && Subsystem->IsExecutionSourceRegistered(this) && Subsystem->IsPartitionedExecutionSourceRegistered(this) != IsPartitioned();
}

void UPCGComponentBase::ApplyPartitionStateChange()
{
	UPCGSubsystem* Subsystem = GetSubsystem();
	if (!Subsystem)
	{
		return;
	}

	const bool bWasGenerated = bGenerated || IsGenerating();
	const bool bDoActorMapping = bWasGenerated || PCGHelpers::IsRuntimeOrPIE();

	// The generated content belongs to the previous path: released before the registration moves this component.
	if (bWasGenerated)
	{
		CleanupImmediate(/*bReleaseManagedResources=*/true);
	}

	Subsystem->RegisterOrUpdateExecutionSource(this, bDoActorMapping);

#if WITH_EDITOR
	if (bWasGenerated && GetExecutionState().IsActive())
	{
		// Deferred like the flag change, so that nothing the edit still runs cancels it. Forced, since the content was just released, and
		// the refreshes requested by the same change coalesce with it instead of running unforced on a component that no longer looks generated.
		if (CurrentRefreshTask != InvalidPCGTaskId)
		{
			Subsystem->CancelGeneration(this, /*bCleanupUnusedResources=*/false);
		}

		CurrentRefreshTask = ScheduleRefreshTask(/*bForceRefresh=*/true);
	}
#endif // WITH_EDITOR
}

UPCGComponentBase* UPCGComponentBase::GetOriginalComponentBase() const
{
	if (!IsLocalComponent())
	{
		return const_cast<UPCGComponentBase*>(this);
	}

	const APCGPartitionActor* PartitionActor = Cast<APCGPartitionActor>(GetOwner());
	return ensure(PartitionActor) ? PartitionActor->GetOriginalComponentBase(this) : const_cast<UPCGComponentBase*>(this);
}

UPCGData* UPCGComponentBase::GetOriginalSelfData() const
{
	if (!IsLocalComponent())
	{
		return GetExecutionState().GetSelfData();
	}

	// Resolved from the local component's execution, which is the one running: the original is not necessarily generating.
	return IPCGBaseSubsystem::GetOrCreateExecutionCacheValue(this, PCGPerExecutionCacheGuids::OriginalSelfData, [this]()
	{
		const UPCGComponentBase* OriginalComponent = GetOriginalComponentBase();
		return OriginalComponent ? OriginalComponent->GetExecutionState().GetSelfData() : nullptr;
	}, /*bValidateWritable=*/false);
}

void UPCGComponentBase::ForEachLocalComponent(TFunctionRef<void(UPCGComponentBase*)> InFunc)
{
	UPCGSubsystem* Subsystem = GetSubsystem();
	if (Subsystem && IsPartitioned())
	{
		Subsystem->ForAllRegisteredLocalComponentBases(this, InFunc);
	}
}

void UPCGComponentBase::SynchronizeFromOriginal(const UPCGComponentBase* InOriginalComponent)
{
	check(InOriginalComponent);

	if (!ensure(GraphInstance))
	{
		return;
	}

	ComponentTags = InOriginalComponent->ComponentTags;
	Seed = InOriginalComponent->Seed;

	const bool bGraphInstanceIsDifferent = !GraphInstance->IsEquivalent(InOriginalComponent->GraphInstance);
	EPCGComponentDirtyFlag DirtyFlag = EPCGComponentDirtyFlag::None;
	bool bIsDirty = SynchronizeLeafStateFromOriginal(InOriginalComponent, DirtyFlag) || bGraphInstanceIsDifferent;

	UPCGGraphInterface* OriginalGraph = InOriginalComponent->GraphInstance ? InOriginalComponent->GraphInstance->Graph : nullptr;
	if (OriginalGraph != GraphInstance->Graph)
	{
		GraphInstance->SetGraph(OriginalGraph);
	}

	if (bGraphInstanceIsDifferent && OriginalGraph)
	{
		GraphInstance->CopyParameterOverrides(InOriginalComponent->GraphInstance);
	}

	bIsDirty |= FinalizeSynchronizationFromOriginal(InOriginalComponent);

#if WITH_EDITOR
	// SetGraph can already have notified observers; no additional refresh is needed here.
	if (bIsDirty)
	{
		Modify(!IsInPreviewMode());
		DirtyGenerated(DirtyFlag);
	}
#endif
}

bool UPCGComponentBase::Use2DGrid() const
{
	const UPCGGraph* Graph = GetGraph();
	return Graph ? Graph->Use2DGrid() : GetDefault<UPCGGraph>()->Use2DGrid();
}

FPCGGridDescriptor UPCGComponentBase::GetGridDescriptor(uint32 InGridSize) const
{
	return MakeGridDescriptor(InGridSize, /*bIgnoreRuntimeHash=*/false);
}

FPCGGridDescriptor UPCGComponentBase::MakeGridDescriptor(uint32 InGridSize, bool bIgnoreRuntimeHash) const
{
	if (const APCGPartitionActor* PartitionActorOwner = Cast<APCGPartitionActor>(GetOwner()))
	{
		const FPCGGridDescriptor GridDescriptor = PartitionActorOwner->GetGridDescriptor();
		// A local component only serves grid descriptors of its own grid size.
		check(InGridSize == GridDescriptor.GetGridSize());

		return GridDescriptor;
	}

	const bool bIsRuntime = GetExecutionState().IsManagedByRuntimeGenSystem();

	FPCGGridDescriptor GridDescriptor = FPCGGridDescriptor()
		.SetGridSize(InGridSize)
		.SetIs2DGrid(Use2DGrid())
		.SetIsRuntime(bIsRuntime)
		.SetGridOffset(GetGridCellOffset());

	// Runtime-generated partition actors are managed by PCG rather than World Partition, so they carry no WP targeting settings.
	if (!bIsRuntime)
	{
#if WITH_EDITORONLY_DATA
		if (GetWorld() && GetWorld()->IsPlayInEditor() && !bIgnoreRuntimeHash)
		{
			GridDescriptor.SetRuntimeHash(GetRuntimeGridDescriptorHash());
		}
		else
		{
			GridDescriptor.SetDataLayerAssets(GetOwner()->GetDataLayerAssets());
			GridDescriptor.SetHLODLayer(GetOwner()->GetHLODLayer());
			GridDescriptor.SetRuntimeGrid(UWorld::IsPartitionedWorld(GetWorld()) ? GetOwner()->GetRuntimeGrid() : NAME_None);
		}
#else
		GridDescriptor.SetRuntimeHash(GetRuntimeGridDescriptorHash());
#endif
	}

	return GridDescriptor;
}

void UPCGComponentBase::StoreOutputDataForPin(const FString& InResourceKey, const FPCGDataCollection& InData)
{
	UE::TWriteScopeLock ScopedWriteLock(PerPinGeneratedOutputLock);

	InData.MarkUsage(EPCGDataUsage::ComponentPerPinOutputData);

	FPCGDataCollection* FoundExistingData = PerPinGeneratedOutput.Find(InResourceKey);

	// For all existing data items, clear their usage which may release transient resources if the data is not present in the new data collection.
	if (FoundExistingData)
	{
		for (const FPCGTaggedData& ExistingData : FoundExistingData->TaggedData)
		{
			if (ExistingData.Data && !InData.TaggedData.FindByPredicate([&ExistingData](const FPCGTaggedData& NewData) { return ExistingData.Data == NewData.Data; }))
			{
				ExistingData.Data->ClearUsage(EPCGDataUsage::ComponentPerPinOutputData);
			}
		}

		*FoundExistingData = InData;
	}
	else
	{
		PerPinGeneratedOutput.Add(InResourceKey, InData);
	}
}

const FPCGDataCollection* UPCGComponentBase::RetrieveOutputDataForPin(const FString& InResourceKey)
{
	UE::TReadScopeLock ScopedReadLock(PerPinGeneratedOutputLock);
	return PerPinGeneratedOutput.Find(InResourceKey);
}

void UPCGComponentBase::ClearPerPinGeneratedOutput()
{
	UE::TWriteScopeLock ScopedWriteLock(PerPinGeneratedOutputLock);

	for (TPair<FString, FPCGDataCollection>& Entry : PerPinGeneratedOutput)
	{
		Entry.Value.ClearUsage(EPCGDataUsage::ComponentPerPinOutputData);
	}

	PerPinGeneratedOutput.Reset();
}

FVector UPCGComponentBase::GetGridCellOffset() const
{
	return FVector::ZeroVector;
}

bool UPCGComponentBase::HasLocalSourcesToCleanup() const
{
	UPCGSubsystem* Subsystem = GetSubsystem();
	return Subsystem && !Subsystem->GetPCGComponentPartitionActorMappings(this).IsEmpty();
}

#if WITH_EDITOR
TOptional<FBox> UPCGComponentBase::UpdateLocalChangedBounds()
{
	if (!PCGComponentBase::CVarEnableLocalRefreshForPCGComponentDependencies.GetValueOnAnyThread())
	{
		return {};
	}

	// The graph can be gone by the time the generation completes (an undo, for example); the whole bounds are used then, as before this optimization.
	const UPCGGraph* Graph = GetGraph();
	if (!Graph)
	{
		return {};
	}

	// A partitioned original only executes itself when the graph has unbounded nodes; otherwise its locals report the changed bounds.
	const bool bOriginalExecuted = !IsPartitioned() || (Graph->IsHierarchicalGenerationEnabled() && Graph->GetDefaultGridSize() == PCGHiGenGrid::UnboundedGridSize());
	if (IsLocalComponent() || bOriginalExecuted)
	{
		LocalChangedBounds = GetExecutionState().GetTotalBounds();
	}

	if (UPCGComponentBase* OriginalComponent = GetOriginalComponentBase(); OriginalComponent && OriginalComponent != this)
	{
		PCG::TScopeLock Lock(OriginalComponent->LocalChangedBoundsLock);
		OriginalComponent->LocalChangedBounds += LocalChangedBounds;
	}

	return LocalChangedBounds;
}

void UPCGComponentBase::ResetLocalChangedBounds()
{
	LocalChangedBounds = FBox(EForceInit::ForceInit);
}
#endif // WITH_EDITOR

UPCGGraph* UPCGComponentBase::GetGraph() const
{
	return GraphInstance ? GraphInstance->GetGraph() : nullptr;
}

void UPCGComponentBase::SetEditingMode(EPCGEditorDirtyMode InEditingMode, EPCGEditorDirtyMode InSerializedEditingMode)
{
	CurrentEditingMode = InEditingMode;
	SerializedEditingMode = InSerializedEditingMode;
}

void UPCGComponentBase::SetGraphInterface(UPCGGraphInterface* InGraphInterface)
{
	if (ensure(GraphInstance))
	{
		GraphInstance->SetGraph(InGraphInterface);
		OnGraphChanged(GraphInstance, EPCGChangeType::Structural | EPCGChangeType::GenerationGrid);
	}
}

TStructOnScope<FActorComponentInstanceData> UPCGComponentBase::GetComponentInstanceData() const
{
#if WITH_EDITOR
	// Cache copies must survive undo of the transaction that captures them.
	TGuardValue<ITransaction*> SuppressTransaction(GUndo, nullptr);
#endif

	return MakeStructOnScope<FActorComponentInstanceData, FPCGComponentBaseInstanceData>(this);
}

UPCGSubsystem* UPCGComponentBase::GetSubsystem() const
{
	return GetOwner() ? UPCGSubsystem::GetInstance(GetOwner()->GetWorld()) : nullptr;
}

void UPCGComponentBase::AddToManagedResources(UPCGManagedResource* InResource)
{
	FPCGManagedResourceContainerHelper ContainerHelper(this);
	ContainerHelper.AddManagedResource(InResource);
}

void UPCGComponentBase::OnManagedResourceAdded(UPCGManagedResource* InResource)
{
	if (InResource)
	{
		if (!ensure(InResource->GetOuter() == this))
		{
			UPCGBlueprintHelpers::ThrowBlueprintException(LOCTEXT("ResourceNotOutered", "Managed resources need to be outered to their PCG component."));
		}
	}
}

void UPCGComponentBase::AddComponentsToManagedResources(const TArray<UActorComponent*>& InComponents)
{
	if (InComponents.IsEmpty())
	{
		return;
	}

	for (UActorComponent* Component : InComponents)
	{
		if (Component && !Component->ComponentHasTag(PCGHelpers::DefaultPCGTag))
		{
			Component->Modify();
			Component->ComponentTags.Add(PCGHelpers::DefaultPCGTag);
		}
	}

	FPCGManagedResourceContainerHelper ContainerHelper(this);
	UE::TScopeLock ResourcesLock(GeneratedResourcesLock);
	ensure(ContainerHelper.AreResourcesAccessible());

	UPCGManagedComponentDefaultList* DefaultList = nullptr;
	for (const TObjectPtr<UPCGManagedResource>& ManagedResource : ContainerHelper.GetConstManagedResourcesNoLock())
	{
		if (UPCGManagedComponentDefaultList* ExistingList = Cast<UPCGManagedComponentDefaultList>(ManagedResource))
		{
			DefaultList = ExistingList;
			break;
		}
	}

	if (!DefaultList)
	{
		DefaultList = NewObject<UPCGManagedComponentDefaultList>(this);
		ContainerHelper.AddManagedResourceNoLock(DefaultList);
	}

	check(DefaultList);
	// Implementation note: we call the AddGeneratedComponentsFromBP method to make sure that if this is done from BP, the construction method is properly updated

	TArray<TSoftObjectPtr<UActorComponent>> Components;
	Algo::Transform(InComponents, Components, [](UActorComponent* Component) { return TSoftObjectPtr<UActorComponent>(Component); });

	DefaultList->AddGeneratedComponentsFromBP(Components);
}

void UPCGComponentBase::AddActorsToManagedResources(const TArray<AActor*>& InActors)
{
	TArray<TSoftObjectPtr<AActor>> ValidActors;

	for (AActor* Actor : InActors)
	{
		if (Actor)
		{
			if (!Actor->Tags.Contains(PCGHelpers::DefaultPCGActorTag))
			{
				Actor->Modify();
				Actor->Tags.Add(PCGHelpers::DefaultPCGActorTag);
			}

			ValidActors.AddUnique(Actor);
		}
	}

	if (ValidActors.IsEmpty())
	{
		return;
	}

	UPCGManagedActors* ManagedResource = NewObject<UPCGManagedActors>(this);
	ManagedResource->GetMutableGeneratedActors() = MoveTemp(ValidActors);

	AddToManagedResources(ManagedResource);
}

bool UPCGComponentBase::AreManagedResourcesAccessible() const
{
	const FPCGManagedResourceConstContainerHelper ContainerHelper(this);
	return ContainerHelper.AreResourcesAccessible();
}

void UPCGComponentBase::ForEachManagedResource(TFunctionRef<void(UPCGManagedResource*)> InFunction)
{
	FPCGManagedResourceContainerHelper ContainerHelper(this);
	ContainerHelper.ForEachManagedResource(InFunction);
}

void UPCGComponentBase::ForEachConstManagedResource(TFunctionRef<void(const UPCGManagedResource*)> InFunction) const
{
	const FPCGManagedResourceConstContainerHelper ContainerHelper(this);
	ContainerHelper.ForEachConstManagedResource(InFunction);
}

bool UPCGComponentBase::IsAnyObjectManagedByResource(const TArrayView<const UObject*> InObjects) const
{
	const FPCGManagedResourceConstContainerHelper ContainerHelper(this);
	return ContainerHelper.IsAnyObjectManagedByResource(InObjects);
}

void UPCGComponentBase::CleanupUnusedManagedResources()
{
	FPCGManagedResourceContainerHelper ContainerHelper(this);
	ContainerHelper.CleanupUnusedManagedResources();
}

AActor* UPCGComponentBase::ClearPCGLink(const FPCGMoveResourceParams& InParams)
{
	if (!bGenerated || !GetOwner() || !GetWorld())
	{
		return nullptr;
	}

	FPCGMoveResourceParams Params = InParams; // copied so we can affect the actor

	// TODO: Perhaps remove this part if we want to do it in the PCG Graph.
	if (IsGenerating() || IsCleaningUp())
	{
		return nullptr;
	}

	// Create target actor if needed.
	UWorld* World = GetWorld();
	AActor* NewActor = nullptr;

	if (!Params.Target)
	{
		FActorSpawnParameters ActorSpawnParams;
		UClass* SpawnClass = Params.GetTemplateClass<AActor>() ? Params.GetTemplateClass<AActor>().Get() : AActor::StaticClass();

#if WITH_EDITOR
		if (!UPCGActorHelpers::IsClassAllowedToSpawn(SpawnClass))
		{
			return nullptr;
		}
#endif // WITH_EDITOR

		const FName DefaultName = Params.DefaultName == NAME_None ? TEXT("PCGStamp") : Params.DefaultName;

		ActorSpawnParams.Name = DefaultName;
		ActorSpawnParams.NameMode = FActorSpawnParameters::ESpawnActorNameMode::Requested;
		ActorSpawnParams.OverrideLevel = GetOwner()->GetLevel();

		UPCGActorHelpers::FSpawnDefaultActorParams SpawnDefaultActorParams(World, SpawnClass, GetOwner()->GetTransform(), ActorSpawnParams);

		if (Params.bAttachToParent)
		{
			SpawnDefaultActorParams.Parent = GetOwner();
		}

#if WITH_EDITOR
		SpawnDefaultActorParams.DataLayerInstances = GetOwner()->GetDataLayerInstances();
		SpawnDefaultActorParams.HLODLayer = GetOwner()->GetHLODLayer();
#endif

		// First create a new actor that will be the new owner of all the resources
		NewActor = UPCGActorHelpers::SpawnDefaultActor(SpawnDefaultActorParams);
#if WITH_EDITOR
		if (NewActor)
		{
			FActorLabelUtilities::SetActorLabelUnique(NewActor, GetOwner()->GetActorLabel() + TEXT("_") + DefaultName.ToString());
			NewActor->SetFolderPath(GetOwner()->GetFolderPath());
		}
#endif

		// Affect newly created actor as the target actor for the subsequent resource move.
		Params.Target = NewActor;
	}

	// Then move all resources linked to this component to this actor
	const bool bHasMovedResources = MoveResourcesToNewActor(Params, /*bCreateChild=*/false);

	// And finally, if we are partitioned, we need to do the same for all PCGActors, in Editor only.
	if (GetExecutionState().IsPartitioned())
	{
#if WITH_EDITOR
		if (UPCGSubsystem* Subsystem = GetSubsystem())
		{
			Subsystem->ClearPCGLink(this, LastGeneratedBounds, Params);
		}
#endif // WITH_EDITOR
	}
	else
	{
		if (bHasMovedResources)
		{
#if WITH_EDITOR
			DirtyGenerated(EPCGComponentDirtyFlag::Input, /*bDispatchToLocalSources=*/true);
#endif
		}
		else if (NewActor)
		{
			NewActor->Destroy();
			NewActor = nullptr;
		}
	}

#if WITH_EDITOR
	// If there is an associated generated folder from this actor, rename it according to the stamp name
	if (World && NewActor)
	{
		FString GeneratedFolderPath;
		PCGHelpers::GetGeneratedActorsFolderPath(GetOwner(), GeneratedFolderPath);

		FString GeneratedStampFolder;
		PCGHelpers::GetGeneratedActorsFolderPath(NewActor, GeneratedStampFolder);

		if (!GeneratedFolderPath.IsEmpty() && !GeneratedStampFolder.IsEmpty())
		{
			FFolder GeneratedFolder(FFolder::GetWorldRootFolder(World).GetRootObject(), *GeneratedFolderPath);
			FFolder StampFolder(FFolder::GetWorldRootFolder(World).GetRootObject(), *GeneratedStampFolder);

			const bool bGeneratedFolderExists = GeneratedFolder.IsValid() && FActorFolders::Get().ContainsFolder(*World, GeneratedFolder);
			const bool bStampFolderExists = FActorFolders::Get().ContainsFolder(*World, StampFolder);

			// TODO: improve behavior when target stamp folder would exist
			if (bGeneratedFolderExists && !bStampFolderExists)
			{
				FActorFolders::Get().RenameFolderInWorld(*World, GeneratedFolder, StampFolder);
			}
		}
	}
#endif

	OnPCGLinkCleared(NewActor);

	return NewActor;
}

bool UPCGComponentBase::MoveResourcesToNewActor(const FPCGMoveResourceParams& InParams, bool bCreateChild)
{
	// Don't move resources if we are generating or cleaning up
	if (IsGenerating() || IsCleaningUp())
	{
		return false;
	}

	const AActor* Owner = GetOwner();
	if (!Owner)
	{
		UE_LOGF(LogPCG, Error, "[UPCGComponentBase::MoveResourcesToNewActor] Owner is null, child actor not created.");
		return false;
	}

	AActor* TargetActor = InParams.GetTarget<AActor>();
	check(TargetActor);
	AActor* ParentActor = TargetActor;
	AActor* CreatedChildActor = nullptr;

	bool bHasMovedResources = false;

	Modify(!IsInPreviewMode());

#if WITH_EDITOR
	FName FolderPath;
#endif

	if (bCreateChild)
	{
		FActorSpawnParameters ActorSpawnParams;
		const FString DefaultName(TEXT("PCGStampChild"));
		ActorSpawnParams.Name = *DefaultName;
		ActorSpawnParams.NameMode = FActorSpawnParameters::ESpawnActorNameMode::Requested;
		ActorSpawnParams.OverrideLevel = Owner->GetLevel();

		UPCGActorHelpers::FSpawnDefaultActorParams SpawnDefaultActorParams(GetWorld(), ParentActor->GetClass(), Owner->GetTransform(), ActorSpawnParams);
		SpawnDefaultActorParams.Parent = ParentActor;

#if WITH_EDITOR
		SpawnDefaultActorParams.DataLayerInstances = Owner->GetDataLayerInstances();
		SpawnDefaultActorParams.HLODLayer = Owner->GetHLODLayer();
#endif

		CreatedChildActor = UPCGActorHelpers::SpawnDefaultActor(SpawnDefaultActorParams);
#if WITH_EDITOR
		if (CreatedChildActor)
		{
			FActorLabelUtilities::SetActorLabelUnique(CreatedChildActor, DefaultName);
		}

		if (TargetActor->GetFolderPath() != NAME_None)
		{
			FolderPath = FName(*(ParentActor->GetFolderPath().ToString() / ParentActor->GetActorLabel()));
		}
		else
		{
			FolderPath = FName(*ParentActor->GetActorLabel());
		}
#endif
	}

	// Create a new move param set so we can retarget to the newly created actor.
	FPCGMoveResourceParams PotentiallyRetargetedParams = InParams;
	PotentiallyRetargetedParams.Target = CreatedChildActor ? CreatedChildActor : ParentActor;
	PotentiallyRetargetedParams.ExpectedPreviousOwner = Owner;

#if WITH_EDITOR
	// Trying to move all resources for now. Perhaps in the future we won't want that.
	TSet<TSoftObjectPtr<AActor>> MovedActors;

	// Do not rely on CVar to load actors when Clearing PCG Link
	FPCGManagedActorLoadingScope Scope(/*bInShouldLoadActors=*/true);
#endif
	{
		UE::TScopeLock ResourcesLock(GeneratedResourcesLock);
		FPCGManagedResourceContainerHelper ContainerHelper(this);
		ensure(ContainerHelper.AreResourcesAccessible());
#if WITH_EDITOR
		Scope.AddResources(this, ContainerHelper.GetConstManagedResourcesNoLock());
#endif
		TArray<TSoftObjectPtr<AActor>> TentativeMovedGeneratedActors;
		const TArray<TObjectPtr<UPCGManagedResource>>& ManagedResources = ContainerHelper.GetConstManagedResourcesNoLock();

		for (int ResourceIndex = ManagedResources.Num() - 1; ResourceIndex >= 0; --ResourceIndex)
		{
			TObjectPtr<UPCGManagedResource> GeneratedResource = ManagedResources[ResourceIndex];
			TentativeMovedGeneratedActors.Reset();

			if (GeneratedResource)
			{
#if WITH_EDITOR
				if (UPCGManagedActors* ManagedActors = Cast<UPCGManagedActors>(GeneratedResource))
				{
					TentativeMovedGeneratedActors = ManagedActors->GetConstGeneratedActors();
				}
#endif
				if (GeneratedResource->MoveResource(PotentiallyRetargetedParams))
				{
					TSet<TSoftObjectPtr<AActor>> Dummy;
					GeneratedResource->ReleaseIfUnused(Dummy);
					bHasMovedResources = true;

#if WITH_EDITOR
					if (!TentativeMovedGeneratedActors.IsEmpty())
					{
						MovedActors.Append(TentativeMovedGeneratedActors);
					}
#endif

					ContainerHelper.RemoveManagedResourceAtNoLock(ResourceIndex);
				}
			}
			else
			{
				UE_LOGF(LogPCG, Error, "[UPCGComponentBase::MoveResourcesToNewActor] Null generated resource encountered on actor \"%ls\" and will be skipped.", *Owner->GetFName().ToString());
			}
		}
	}

	// Move generated output if the params indicate to do so.
	if (InParams.TargetDataCollection)
	{
		for (int DataIndex = GeneratedGraphOutput.TaggedData.Num() - 1; DataIndex >= 0; --DataIndex)
		{
			FPCGTaggedData OutputData = GeneratedGraphOutput.TaggedData[DataIndex];

			if (InParams.Accepts(OutputData))
			{
				check(OutputData.Data);
				// Remove it from the generated graph output (incl. cache)
				OutputData.Data->ClearUsage(EPCGDataUsage::ComponentOutputData);
				GeneratedGraphOutput.TaggedData.RemoveAt(DataIndex);
				InParams.TargetDataCollection->TaggedData.Add(OutputData);

				bHasMovedResources = true;
			}
		}
	}

	if (CreatedChildActor)
	{
		// No resources moved destroy stamp actor
		if (!bHasMovedResources)
		{
			GetWorld()->DestroyActor(CreatedChildActor);
			return false;
		}

		USceneComponent* RootComponent = CreatedChildActor->GetRootComponent();
		check(RootComponent);

		TArray<AActor*> AttachedActors;
		CreatedChildActor->GetAttachedActors(AttachedActors);

		// Set Folder Path if actor is not going to be deleted or if we have moved actors
		const bool bDestroyActor = RootComponent->GetNumChildrenComponents() == 0 && AttachedActors.IsEmpty();

#if WITH_EDITOR
		const bool bSetFolderPath = !MovedActors.IsEmpty() || !bDestroyActor;
		if (bSetFolderPath)
		{
			CreatedChildActor->SetFolderPath(FolderPath);
		}

		// Move Generated Actors
		if (!MovedActors.IsEmpty())
		{
			FString OutGeneratedFolderStr;
			PCGHelpers::GetGeneratedActorsFolderPath(CreatedChildActor, OutGeneratedFolderStr);
			FName GeneratedFolder(*OutGeneratedFolderStr);

			for (const TSoftObjectPtr<AActor>& MovedActorPtr : MovedActors)
			{
				if (AActor* MovedActor = MovedActorPtr.Get())
				{
					MovedActor->SetFolderPath(GeneratedFolder);
				}
			}
		}
#endif

		// No moved components destroy stamp actor
		if (bDestroyActor)
		{
			GetWorld()->DestroyActor(CreatedChildActor);
			return false;
		}
	}

	return bHasMovedResources;
}

void UPCGComponentBase::PurgeUnlinkedResources(const AActor* InActor)
{
	if (!InActor)
	{
		return;
	}

	TSet<TSoftObjectPtr<AActor>> ActorsToDelete;
	TArray<AActor*> AttachedActors;
	TArray<UActorComponent*> ActorComponentList;

	InActor->GetAttachedActors(AttachedActors);

	for (AActor* Actor : AttachedActors)
	{
		if (Actor && Actor->ActorHasTag(PCGHelpers::DefaultPCGActorTag))
		{
			ActorsToDelete.Add(Actor);
		}
	}

	// Cleanup any actor components with tag and not managed by any other components
	InActor->ForEachComponent(/*bIncludeFromChildActors=*/true, [&ActorComponentList](UActorComponent* ActorComponent)
	{
		if (ActorComponent && ActorComponent->ComponentHasTag(PCGHelpers::DefaultPCGTag))
		{
			ActorComponentList.Add(ActorComponent);
		}
	});

	bool bCanPurge = true;

	InActor->ForEachComponent<UPCGComponentBase>(/*bIncludeFromChildActors=*/true, [&ActorComponentList, &ActorsToDelete, &bCanPurge](UPCGComponentBase* Component)
	{
		if (!bCanPurge)
		{
			return;
		}

		UE::TScopeLock ResourcesLock(Component->GeneratedResourcesLock);
		FPCGManagedResourceContainerHelper ContainerHelper(Component);
		if (ensure(ContainerHelper.AreResourcesAccessible()))
		{
			for (UPCGManagedResource* ManagedResource : ContainerHelper.GetConstManagedResourcesNoLock())
			{
				if (UPCGManagedComponent* ManagedComponent = Cast<UPCGManagedComponent>(ManagedResource))
				{
					ActorComponentList.RemoveSwap(ManagedComponent->GeneratedComponent.Get());
				}
				else if (UPCGManagedActors* ManagedActors = Cast<UPCGManagedActors>(ManagedResource))
				{
					for (const TSoftObjectPtr<AActor>& GeneratedActor : ManagedActors->GetConstGeneratedActors())
					{
						ActorsToDelete.Remove(GeneratedActor);
					}
				}
			}
		}
		else
		{
			bCanPurge = false;
		}
	});

	if (!bCanPurge)
	{
		UE_LOGF(LogPCG, Error, "[UPCGComponentBase::PurgeUnlinkedResources] Could not purge resources because some were inaccessible.");
		return;
	}

	for (UActorComponent* ActorComponent : ActorComponentList)
	{
		ActorComponent->DestroyComponent();
	}

	if (UWorld* World = InActor->GetWorld())
	{
		UPCGActorHelpers::DeleteActors(World, ActorsToDelete.Array());
	}
}

void UPCGComponentBase::CleanupAndPurgeUnlinkedResources(const TArray<FPCGTaskId>& InDependencies)
{
	UPCGSubsystem* Subsystem = GetSubsystem();
	if (!Subsystem)
	{
		return;
	}

	TArray<FPCGTaskId> TaskIds;

	auto SchedulePurge = [this, Subsystem, &TaskIds, &InDependencies](UPCGComponentBase* Component)
	{
		TWeakObjectPtr<UPCGComponentBase> ScheduledComponent(Component);

		const FPCGTaskId TaskId = Subsystem->ScheduleGeneric([this, ScheduledComponent]()
		{
			if (UPCGComponentBase* Component = ScheduledComponent.Get(); IsValid(Component))
			{
				PurgeUnlinkedResources(this->GetOwner());
			}

			return true;
		},
		this, InDependencies);

		if (TaskId != InvalidPCGTaskId)
		{
			TaskIds.Add(TaskId);
		}
	};

	SchedulePurge(this);
	ForEachLocalComponent(SchedulePurge);

	ScheduleCleanup(/*bReleaseManagedResources=*/true, TaskIds);
}

void UPCGComponentBase::SetManagedResources(const TArray<TObjectPtr<UPCGManagedResource>>& Resources)
{
	FPCGManagedResourceContainerHelper ContainerHelper(this);
	ContainerHelper.SetManagedResources(Resources);
}

bool UPCGComponentBase::RetainGeneratedOutputData(FPCGTaggedData& InOutTaggedData, FPCGContext* Context)
{
	// Proxies should never get cached on the component output. These can hold onto large chunks of video memory and are not
	// directly serializable.
	if (!ensure(InOutTaggedData.Data && InOutTaggedData.Data->CanBeSerialized()))
	{
		return false;
	}

	const bool bIsInPreviewMode = GetExecutionState().IsInPreviewMode();

	// Visit the generated data; if the outer is the transient package or this component for all data, then
	// we don't need to duplicate the data and can change the outer & flatten the data without any additional copies.
	// Caveat: since that data could be in the cache currently, we shouldn't reouter it to a component that's not in the persistent level, otherwise when the
	// sublevel is unloaded, it could leak references.
	// We also need to duplicate the data if the data is used multiple times.
	bool bDataCanBeStolen = !InOutTaggedData.bIsUsedMultipleTimes && !PCGComponentBase::CVarDisableStealingForFlattenInPostProcessGraph.GetValueOnAnyThread();
#if WITH_EDITOR
	bDataCanBeStolen &= (GetOwner() && GetOwner()->GetWorld() && (GetOwner()->GetLevel() == GetOwner()->GetWorld()->PersistentLevel));
#endif

	if (bDataCanBeStolen)
	{
		InOutTaggedData.Data->VisitDataNetwork([this, &bDataCanBeStolen](const UPCGData* InData)
		{
			if (InData && InData->GetOuter() != GetTransientPackage() && InData->GetOuter() != this)
			{
				bDataCanBeStolen = false;
			}
		});
	}

	if (!bDataCanBeStolen)
	{
		UPCGData* DuplicatedData = InOutTaggedData.Data->DuplicateData(Context);
		if (!DuplicatedData)
		{
			UE_LOGF(LogPCG, Warning, "Failed data duplication in the PostProcessGraph - will be missing from the generated output data.");
			return false;
		}

		InOutTaggedData.Data = DuplicatedData;
	}
	// TODO: instead of doing this (moving to transient then moving back), it might be better to flow down a 'bMarkDirty' in the Flatten call.
	else if (bIsInPreviewMode)
	{
		// As a safety procedure, we're going to move all the data back to the transient package prior to doing the flatten,
		// since it will dirty the source package otherwise
		InOutTaggedData.Data->VisitDataNetwork([](const UPCGData* InData)
		{
			if (InData)
			{
				const_cast<UPCGData*>(InData)->Rename(nullptr, GetTransientPackage(), REN_DoNotDirty);
			}
		});
	}

	// Flatten data
	InOutTaggedData.Data->VisitDataNetwork([](const UPCGData* InData)
	{
		if (InData)
		{
			const_cast<UPCGData*>(InData)->Flatten();
		}
	});

	// Reouter data
	InOutTaggedData.Data->VisitDataNetwork([this, bIsInPreviewMode](const UPCGData* InData)
	{
		if (InData)
		{
			InData->MarkUsage(EPCGDataUsage::ComponentOutputData);

			const_cast<UPCGData*>(InData)->Rename(nullptr, this, bIsInPreviewMode ? REN_DoNotDirty : REN_None);
		}
	});

	return true;
}

void UPCGComponentBase::ClearGraphGeneratedOutput(bool bClearLoadedPreviewData)
{
	GeneratedGraphOutput.ClearUsage(EPCGDataUsage::ComponentOutputData);

#if WITH_EDITOR
	// Do not re-outer loaded preview data if bClearLoadedPreviewData is false
	auto IsLoadedPreviewData = [this, bClearLoadedPreviewData](const UPCGData* InData)
	{
		return !bClearLoadedPreviewData && LoadedPreviewGeneratedGraphOutput.TaggedData.ContainsByPredicate([InData](const FPCGTaggedData& TaggedData) { return TaggedData.Data == InData; });
	};
#endif

	for (FPCGTaggedData& GeneratedData : GeneratedGraphOutput.TaggedData)
	{
		if (GeneratedData.Data
			&& GeneratedData.Data->GetOuter() == this
#if WITH_EDITOR
			&& !IsLoadedPreviewData(GeneratedData.Data.Get())
#endif
			)
		{
			const_cast<UPCGData*>(GeneratedData.Data.Get())->Rename(nullptr, GetTransientPackage(), REN_DoNotDirty | REN_DontCreateRedirectors | REN_NonTransactional);
		}
	}

#if WITH_EDITOR
	if (bClearLoadedPreviewData)
	{
		LoadedPreviewGeneratedGraphOutput.Reset();
	}
#endif

	GeneratedGraphOutput.Reset();
}

void UPCGComponentBase::CancelGeneration()
{
	if (IsGenerating())
	{
		if (IPCGBaseSubsystem* Subsystem = GetExecutionState().GetSubsystem())
		{
			Subsystem->CancelGeneration(this);
		}
	}
}

FPCGTaskId UPCGComponentBase::ScheduleGeneration(bool bForce, uint32 Grid, const TArray<FPCGTaskId>& InDependencies)
{
	if (IsGenerating() || !GetExecutionState().GetSubsystem() || !GetGraph())
	{
		return InvalidPCGTaskId;
	}

	Modify(!GetExecutionState().IsInPreviewMode());

	CurrentGenerationTask = ScheduleGenerationTasks(bForce, Grid, InDependencies);

	if (CurrentGenerationTask != InvalidPCGTaskId)
	{
		PCG_EXECUTION_CACHE_VALIDATION_CREATE_SCOPE(this);
#if WITH_EDITOR
		if (UPCGSubsystem* Subsystem = GetSubsystem())
		{
			Subsystem->OnPCGGraphStartGenerating(this);
		}
#endif // WITH_EDITOR
		OnGenerationStarted();
	}

	return CurrentGenerationTask;
}

FPCGTaskId UPCGComponentBase::ScheduleCleanup(bool bReleaseManagedResources, const TArray<FPCGTaskId>& InDependencies)
{
	if (!GetExecutionState().GetSubsystem() || IsCleaningUp())
	{
		return InvalidPCGTaskId;
	}

	const FPCGManagedResourceConstContainerHelper ContainerHelper(this);
	const bool bNeedsLocalCleanup = bGenerated || IsGenerating() || !ContainerHelper.IsEmpty();
	if (!bNeedsLocalCleanup && !HasLocalSourcesToCleanup())
	{
		return InvalidPCGTaskId;
	}

	PCGGeneratedResourcesLogging::LogCleanupLocal(this, bReleaseManagedResources);

	Modify(!GetExecutionState().IsInPreviewMode() && bNeedsLocalCleanup);

#if WITH_EDITOR
	ExtraCapture.ResetCapturedMessages();
#endif // WITH_EDITOR

	CurrentCleanupTask = ScheduleCleanupTasks(bReleaseManagedResources, InDependencies);
	return CurrentCleanupTask;
}

void UPCGComponentBase::CleanupImmediate(bool bReleaseManagedResources, bool bCleanupLocalSources)
{
	FPCGManagedResourceContainerHelper ContainerHelper(this);
	PCGGeneratedResourcesLogging::LogCleanupLocalImmediate(this, bReleaseManagedResources, ContainerHelper.GetManagedResourcesCopy());

	CancelGeneration();
	ContainerHelper.Cleanup(bReleaseManagedResources);
	PostCleanupGraph(bReleaseManagedResources);

	PCGGeneratedResourcesLogging::LogCleanupLocalImmediateFinished(this, ContainerHelper.GetManagedResourcesCopy());

	if (bCleanupLocalSources && IsPartitioned())
	{
		if (UPCGSubsystem* Subsystem = GetSubsystem())
		{
			Subsystem->CleanupLocalComponentsImmediate(this, bReleaseManagedResources);
		}
	}
}

FPCGTaskId UPCGComponentBase::CreateGenerateTask(const TArray<FPCGTaskId>& InDependencies)
{
	if (IsGenerating())
	{
		return InvalidPCGTaskId;
	}

	if (bGenerated)
	{
		ScheduleCleanup(/*bReleaseManagedResources=*/false, InDependencies);
	}

	TArray<FPCGTaskId> AdditionalDependencies;
	const TArray<FPCGTaskId>* AllDependencies = &InDependencies;

	if (IsCleaningUp())
	{
		AdditionalDependencies.Reserve(InDependencies.Num() + 1);
		AdditionalDependencies.Append(InDependencies);
		AdditionalDependencies.Add(CurrentCleanupTask);
		AllDependencies = &AdditionalDependencies;
	}

	if (!GetExecutionState().GetBounds().IsValid)
	{
		OnProcessGraphAborted();
		return InvalidPCGTaskId;
	}

#if WITH_EDITOR
	ChangeTracker.ResetCurrentExecution();
#endif // WITH_EDITOR

	IPCGBaseSubsystem* Subsystem = GetExecutionState().GetSubsystem();
	if (!Subsystem)
	{
		return InvalidPCGTaskId;
	}

	return Subsystem->ScheduleGraph(FPCGScheduleGraphParams(GetGraph(), this, /*InPreGraphElement=*/nullptr, CreateInputElement(), *AllDependencies, /*InFromStack=*/nullptr, /*bInAllowHierarchicalGeneration=*/true));
}

FPCGTaskId UPCGComponentBase::CreateCleanupTask(bool bReleaseManagedResources, const TArray<FPCGTaskId>& InDependencies)
{
	IPCGBaseSubsystem* Subsystem = GetExecutionState().GetSubsystem();
	if (Subsystem && Subsystem->IsGraphCacheDebuggingEnabled())
	{
		UE_LOGF(LogPCG, Log, "[%ls] --- CLEANUP COMPONENT ---", GetOwner() ? *GetOwner()->GetName() : TEXT("MissingComponent"));
	}

	FPCGManagedResourceContainerHelper ContainerHelper(this);
	if (!Subsystem || (!bGenerated && ContainerHelper.IsEmpty() && !IsGenerating()) || IsCleaningUp())
	{
		return InvalidPCGTaskId;
	}

	PCGGeneratedResourcesLogging::LogCreateCleanupTask(this, bReleaseManagedResources);

	TArray<FPCGTaskId> AdditionalDependencies;
	const TArray<FPCGTaskId>* AllDependencies = &InDependencies;

	if (IsGenerating())
	{
		AdditionalDependencies.Reserve(InDependencies.Num() + 1);
		AdditionalDependencies.Append(InDependencies);
		AdditionalDependencies.Add(CurrentGenerationTask);
		AllDependencies = &AdditionalDependencies;
	}

	TSharedPtr<FPCGManagedResourceContainerHelper::FCleanupTask> ContainerCleanup = ContainerHelper.CreateCleanupTask();

	auto CleanupTask = [ContainerCleanup, bReleaseManagedResources](FPCGContext*)
	{
		return ContainerCleanup->Execute(bReleaseManagedResources);
	};

	auto AbortCleanup = [ContainerCleanup](FPCGContext*)
	{
		ContainerCleanup->Abort();
	};

	return Subsystem->ScheduleGeneric(FPCGScheduleGenericParams(CleanupTask, AbortCleanup, this, *AllDependencies));
}

FPCGTaskId UPCGComponentBase::ScheduleGenerationCompletion(FPCGTaskId InGraphTask, const TArray<FPCGTaskId>& InLocalSourceTasks)
{
	IPCGBaseSubsystem* Subsystem = GetExecutionState().GetSubsystem();
	if (!Subsystem || (InGraphTask == InvalidPCGTaskId && InLocalSourceTasks.IsEmpty()))
	{
		UE_LOGF(LogPCG, Error, "[ScheduleComponent] Didn't schedule any task.");
		OnProcessGraphAborted();
		return InvalidPCGTaskId;
	}

	// Only the graph task's output is consumed: local sources retain their own.
	TArray<FPCGTaskId> DataDependencies;
	if (InGraphTask != InvalidPCGTaskId)
	{
		DataDependencies.Add(InGraphTask);
	}

	TWeakObjectPtr<UPCGComponentBase> WeakThis(this);
	return Subsystem->ScheduleGeneric(FPCGScheduleGenericParams([WeakThis](FPCGContext* Context)
	{
		if (UPCGComponentBase* Component = WeakThis.Get(); Component && IsValid(Component))
		{
			Component->PostProcessGraph(Component->GetExecutionState().GetBounds(), Context);
		}

		return true;
	}, this, InLocalSourceTasks, DataDependencies, /*bInSupportBasePointDataInput=*/true));
}

FPCGTaskId UPCGComponentBase::ScheduleCleanupCompletion(bool bReleaseManagedResources, const TArray<FPCGTaskId>& InCleanupTasks)
{
	TWeakObjectPtr<UPCGComponentBase> WeakThis(this);
	auto PostCleanup = [WeakThis, bReleaseManagedResources](FPCGContext*)
	{
		if (UPCGComponentBase* Component = WeakThis.Get(); Component && IsValid(Component))
		{
			Component->PostCleanupGraph(bReleaseManagedResources);
		}

		return true;
	};

	if (InCleanupTasks.IsEmpty())
	{
		PostCleanup(nullptr);
		return InvalidPCGTaskId;
	}

	IPCGBaseSubsystem* Subsystem = GetExecutionState().GetSubsystem();
	return Subsystem ? Subsystem->ScheduleGeneric(FPCGScheduleGenericParams(PostCleanup, this, InCleanupTasks, /*InDataDependencies=*/{}, /*bInSupportBasePointDataInput=*/false)) : InvalidPCGTaskId;
}

void UPCGComponentBase::PostProcessGraph(const FBox& InNewBounds, FPCGContext* InContext)
{
	const bool bHadGeneratedOutput = !GeneratedGraphOutput.TaggedData.IsEmpty();

	BeginPostProcessGraph(InNewBounds);
	RetainGeneratedOutput(InContext);

#if WITH_EDITOR
	bDirtyGenerated = false;

	const TOptional<FBox> ChangedBounds = UpdateLocalChangedBounds();

	if (UPCGSubsystem* Subsystem = GetSubsystem())
	{
		Subsystem->OnPCGGraphGenerated(this, ChangedBounds);
	}

	UpdateDynamicTracking();

	if (IsValidChecked(this))
	{
		BroadcastGeneratedOutputChanged(bHadGeneratedOutput);
	}

	StopGenerationInProgress();
#endif // WITH_EDITOR

	NotifyGenerationDone(EPCGGenerationStatus::Completed);

#if WITH_EDITOR
	ResetLocalChangedBounds();
#endif // WITH_EDITOR
}

void UPCGComponentBase::BeginPostProcessGraph(const FBox& InNewBounds)
{
	PCGGraphExecutionLogging::LogPostProcessGraph(this);

	LastGeneratedBounds = InNewBounds;

	CleanupUnusedManagedResources();
	ClearGraphGeneratedOutput();

#if WITH_EDITOR
	ResetIgnoredChangeOrigins(/*bLogIfAnyPresent=*/true);
#endif // WITH_EDITOR
}

void UPCGComponentBase::RetainGeneratedOutput(FPCGContext* InContext)
{
	bGenerated = true;
#if WITH_EDITOR
	bWasGeneratedThisSession = true;
#endif // WITH_EDITOR

	CurrentGenerationTask = InvalidPCGTaskId;

	if (!InContext)
	{
		return;
	}

	for (const FPCGTaggedData& TaggedData : InContext->InputData.TaggedData)
	{
		FPCGTaggedData OutputTaggedData = TaggedData;
		if (RetainGeneratedOutputData(OutputTaggedData, InContext))
		{
			GeneratedGraphOutput.TaggedData.Add(OutputTaggedData);
		}
	}

	// Forwarded unconditionally: a local source cannot tell whether a partitioned original will gather its output.
	InContext->OutputData = InContext->InputData;
}

void UPCGComponentBase::AbortExecution(bool bQuiet, bool bCleanupUnusedResources)
{
	if (!bQuiet)
	{
		UE_LOGF(LogPCG, Warning, "Process Graph was called but aborted, check for errors in log if you expected a result.");
	}

	if (bCleanupUnusedResources)
	{
		CleanupUnusedManagedResources();
	}

	CurrentGenerationTask = InvalidPCGTaskId;
	// A cancelled generation also drops the cleanup chained to it.
	CurrentCleanupTask = InvalidPCGTaskId;

#if WITH_EDITOR
	// The cancellation also dropped the pending refresh task. The dirty flag stays: the content is still stale.
	CurrentRefreshTask = InvalidPCGTaskId;
	StopGenerationInProgress();
#endif // WITH_EDITOR
}

void UPCGComponentBase::NotifyGenerationDone(EPCGGenerationStatus InStatus)
{
	if (IPCGBaseSubsystem* Subsystem = GetExecutionState().GetSubsystem())
	{
		// A component discarded by a completion callback is reported as a null source.
		Subsystem->OnPCGSourceGenerationDone(IsValidChecked(this) ? this : nullptr, InStatus);
	}
}

#if WITH_EDITOR
void UPCGComponentBase::BroadcastGeneratedOutputChanged(bool bHadGeneratedOutputBefore)
{
	if (!bHadGeneratedOutputBefore && GeneratedGraphOutput.TaggedData.IsEmpty())
	{
		return;
	}

	// Tracking reacts to the retained output changing like to any other property change.
	FProperty* GeneratedOutputProperty = FindFProperty<FProperty>(UPCGComponentBase::StaticClass(), GET_MEMBER_NAME_CHECKED(UPCGComponentBase, GeneratedGraphOutput));
	check(GeneratedOutputProperty);
	FPropertyChangedEvent GeneratedOutputChangedEvent(GeneratedOutputProperty, EPropertyChangeType::ValueSet);
	FCoreUObjectDelegates::OnObjectPropertyChanged.Broadcast(this, GeneratedOutputChangedEvent);
}
#endif // WITH_EDITOR

void UPCGComponentBase::PostCleanupGraph(bool bReleaseManagedResources)
{
	CurrentCleanupTask = InvalidPCGTaskId;

	// A soft cleanup only readies the resources for reuse by the generation that follows.
	if (!bReleaseManagedResources)
	{
		return;
	}

	bGenerated = false;
	const bool bHadGeneratedOutput = !GeneratedGraphOutput.TaggedData.IsEmpty();
	ClearGraphGeneratedOutput();
	ClearPerPinGeneratedOutput();

#if WITH_EDITOR
	ChangeTracker.ResetDynamicTracking();

	if (UPCGSubsystem* Subsystem = GetSubsystem())
	{
		Subsystem->OnPCGGraphCleaned(this);
	}

	bDirtyGenerated = false;

	BroadcastGeneratedOutputChanged(bHadGeneratedOutput);
#endif // WITH_EDITOR
}

void UPCGComponentBase::OnProcessGraphAborted(bool bQuiet, bool bCleanupUnusedResources)
{
#if WITH_EDITOR
	ResetIgnoredChangeOrigins(/*bLogIfAnyPresent=*/false);
	ResetLocalChangedBounds();
#endif // WITH_EDITOR

	AbortExecution(bQuiet, bCleanupUnusedResources);

#if WITH_EDITOR
	if (UPCGSubsystem* Subsystem = GetSubsystem())
	{
		Subsystem->OnPCGGraphCancelled(this);
	}
#endif // WITH_EDITOR

	NotifyGenerationDone(EPCGGenerationStatus::Aborted);
}

void UPCGComponentBase::OnPendingTasksCancelled()
{
	CurrentCleanupTask = InvalidPCGTaskId;
#if WITH_EDITOR
	CurrentRefreshTask = InvalidPCGTaskId;
#endif // WITH_EDITOR
}

FPCGTaskId UPCGComponentBase::RequestGeneration(const IPCGGraphExecutionState::FGenerateParams& InGenerateParams)
{
	// A component being cleaned up is about to lose its generated state: the request is honored and chained after the cleanup.
	// Procedural instances only live in the GPU scene and are never persisted, so a component that produced some is never considered generated.
	bool bConsiderGenerated = bGenerated && !IsCleaningUp() && !AreProceduralInstancesInUse();
#if WITH_EDITORONLY_DATA
	bConsiderGenerated &= !bDirtyGenerated;
#endif // WITH_EDITORONLY_DATA

	if (bConsiderGenerated && !InGenerateParams.bEvenIfAlreadyGenerated)
	{
		// A partitioned original must dispatch regeneration when a local's GPU-only instances need to be restored.
		if (InGenerateParams.bGenerateLocalSources && IsPartitioned())
		{
			ForEachLocalComponent([&bConsiderGenerated](UPCGComponentBase* LocalComponent)
			{
				bConsiderGenerated &= !LocalComponent->AreProceduralInstancesInUse();
			});
		}

		if (bConsiderGenerated)
		{
			return InvalidPCGTaskId;
		}
	}

	const uint32 Grid = InGenerateParams.bGenerateLocalSources ? PCGHiGenGrid::UninitializedGridSize() : GetExecutionState().GetGenerationGridSize();
	return ScheduleGeneration(InGenerateParams.bEvenIfAlreadyGenerated, Grid, InGenerateParams.Dependencies);
}

FPCGTaskId UPCGComponentBase::RequestCleanup(const IPCGGraphExecutionState::FCleanupParams& InCleanupParams)
{
	if (InCleanupParams.bImmediate)
	{
		CleanupImmediate(InCleanupParams.bReleaseManagedResources, InCleanupParams.bCleanupLocalSources);
		return InvalidPCGTaskId;
	}

	if (!InCleanupParams.bCleanupLocalSources && IsPartitioned())
	{
		UE_LOGF(LogPCG, Warning, "Tried to schedule cleanup on a partitioned original execution source with bCleanupLocalSources=false, but that is not supported. Local components will be cleaned up.");
	}

	return ScheduleCleanup(InCleanupParams.bReleaseManagedResources, InCleanupParams.Dependencies);
}

FPCGTaskId UPCGComponentBase::ScheduleGenerationTasks(bool bForce, uint32 Grid, const TArray<FPCGTaskId>& InDependencies)
{
#if WITH_EDITOR
	// Explicit generation bypasses OnRefresh when automatic regeneration is disabled.
	if (bPendingGenerationGridChange && !GetExecutionState().IsManagedByRuntimeGenSystem() && GetWorld()->WorldType == EWorldType::Editor)
	{
		bPendingGenerationGridChange = false;

		if (IsPartitioned())
		{
			GetSubsystem()->CleanupObsoletePartitionActors(this, LastGeneratedBounds);
		}
	}

	ResetLocalChangedBounds();
#endif // WITH_EDITOR

	ClearProceduralInstancesInUse();

	const FPCGTaskId GenerationTask = GetSubsystem()->ScheduleComponent(this, Grid, bForce, InDependencies);

	if (GenerationTask != InvalidPCGTaskId)
	{
		ClearPerPinGeneratedOutput();
	}

	return GenerationTask;
}

FPCGTaskId UPCGComponentBase::ScheduleCleanupTasks(bool bReleaseManagedResources, const TArray<FPCGTaskId>& InDependencies)
{
	return GetSubsystem()->ScheduleCleanup(this, bReleaseManagedResources, InDependencies);
}

FPCGElementPtr UPCGComponentBase::CreateInputElement() const
{
#if WITH_EDITOR
	LogImplicitInputUsage();
#endif

	return MakeShared<FPCGInputForwardingElement>(FPCGDataCollection());
}

void UPCGComponentBase::ExecutePreGraph(FPCGContext* InContext)
{
	ensureMsgf(GetGenerationTaskId() != InvalidPCGTaskId, TEXT("Component was Scheduled for generation without having its CurrentGenerationTask assigned"));

	// Elements query the bounds from worker threads; prime the per-execution cache while on the game thread.
	// StartGenerationInProgress observers see all bounds primed, before the leaf primes its self data.
	const IPCGGraphExecutionState& State = GetExecutionState();
	State.GetBounds();
	State.GetOriginalBounds();
	State.GetLocalSpaceBounds();
	State.GetOriginalLocalSpaceBounds();
	State.GetTotalBounds();

#if WITH_EDITOR
	StartGenerationInProgress();
#endif // WITH_EDITOR
}

void UPCGComponentBase::OnGraphChanged(UPCGGraphInterface* InGraph, EPCGChangeType ChangeType)
{
	if (InGraph != GraphInstance)
	{
		return;
	}

	// Graph recompilation can classify a partition policy change as cosmetic when its compiled tasks are unchanged.
	const bool bPartitionStateChanged = HasPartitionStateChanged();
	const bool bIsTrivial = (ChangeType & ~(EPCGChangeType::Cosmetic | EPCGChangeType::GraphCustomization)) == EPCGChangeType::None;
	if (bIsTrivial && !bPartitionStateChanged)
	{
		return;
	}

	const bool bHasGraph = (InGraph && InGraph->GetGraph());

#if WITH_EDITOR
	if (!PCGHelpers::IsRuntimeOrPIE())
	{
		// The graph change might have changed the tracked keys.
		UpdateTracking();

		const bool bIsStructural = ((ChangeType & (EPCGChangeType::Edge | EPCGChangeType::Structural)) != EPCGChangeType::None);
		const bool bDirtyInputs = bIsStructural || ((ChangeType & EPCGChangeType::Input) != EPCGChangeType::None);
		DirtyGenerated(bDirtyInputs ? (EPCGComponentDirtyFlag::Actor | EPCGComponentDirtyFlag::Landscape) : EPCGComponentDirtyFlag::None);

		if (bPartitionStateChanged)
		{
			ApplyPartitionStateChange();
		}
		// A runtime-managed component refreshes even without a graph, so that the runtime scheduler flushes its resources.
		else if (bHasGraph || GetExecutionState().IsManagedByRuntimeGenSystem())
		{
			Refresh(ChangeType);
		}
		else
		{
			ScheduleCleanup(/*bReleaseManagedResources=*/true, {});
		}

		GetExecutionState().GetInspection().ClearInspectionData();
		return;
	}
#endif // WITH_EDITOR

	if (bPartitionStateChanged)
	{
		ApplyPartitionStateChange();
	}

	OnGraphChangedAtRuntime(bHasGraph, ChangeType);
}

#if WITH_EDITOR
void UPCGComponentBase::Refresh(EPCGChangeType ChangeType, bool bCancelExistingRefresh)
{
	// Disable auto-refreshing on preview actors until we have something more robust on the execution side.
	if (IsOwnedByEditorPreviewActor() || ProcessRefreshRequest(ChangeType) != EPCGRefreshRequestResult::Continue)
	{
		return;
	}

	if (PCGSystemSwitches::CVarGlobalDisableRefresh.GetValueOnAnyThread() || IsRunningCommandlet())
	{
		return;
	}

	IPCGBaseSubsystem* Subsystem = GetExecutionState().GetSubsystem();
	if (!Subsystem)
	{
		return;
	}

	// A generation that has not started executing picks the change up by itself, unless the graph has to be recompiled.
	const bool bGenerationWasInProgress = IsGenerationInProgress();
	const bool bStructural = !!(ChangeType & EPCGChangeType::Structural);
	bool bNeedToCancelCurrentTasks = (CurrentGenerationTask != InvalidPCGTaskId && (bStructural || bGenerationWasInProgress));

	if (bCancelExistingRefresh && CurrentRefreshTask != InvalidPCGTaskId)
	{
		bNeedToCancelCurrentTasks = true;
		CurrentRefreshTask = InvalidPCGTaskId;
	}

	// A pending refresh or cleanup already leads to the regeneration.
	const bool bScheduleRefresh = CurrentRefreshTask == InvalidPCGTaskId && CurrentCleanupTask == InvalidPCGTaskId;

	if (bNeedToCancelCurrentTasks)
	{
		Subsystem->CancelGeneration(this, /*bCleanupUnusedResources=*/!bScheduleRefresh);
	}

	// Calling a new refresh here might not be sufficient; if the current component was generating but was not previously generated,
	// then the bGenerated flag will be false, which will prevent a subsequent update here
	if (bScheduleRefresh)
	{
		CurrentRefreshTask = ScheduleRefreshTask(bGenerationWasInProgress);
	}
}

FPCGTaskId UPCGComponentBase::ScheduleRefreshTask(bool bForceRefresh)
{
	IPCGBaseSubsystem* Subsystem = GetExecutionState().GetSubsystem();
	if (!Subsystem)
	{
		return InvalidPCGTaskId;
	}

	TWeakObjectPtr<UPCGComponentBase> WeakThis(this);
	return Subsystem->ScheduleGeneric(FPCGScheduleGenericParams([WeakThis, bForceRefresh](FPCGContext*)
	{
		if (UPCGComponentBase* Component = WeakThis.Get())
		{
			Component->OnRefresh(bForceRefresh);
		}

		return true;
	}, this));
}

void UPCGComponentBase::OnRefresh(bool bForceRefresh)
{
	CurrentRefreshTask = InvalidPCGTaskId;

	const bool bWasGeneratedOrGenerating = bGenerated || bForceRefresh || IsGenerating();

	// A component that became partitioned still holds the resources of its own generation; they belong to the local components now.
	if (IsPartitioned() && !FPCGManagedResourceConstContainerHelper(this).IsEmpty())
	{
		CleanupImmediate(/*bReleaseManagedResources=*/true);
	}
	
	const bool bGenerationGridChanged = bPendingGenerationGridChange;
	bPendingGenerationGridChange = false;

	// The bounds might have changed; the mapping is only worth redoing when there is generated content to map.
	if (UPCGSubsystem* Subsystem = GetSubsystem())
	{
		if (bGenerationGridChanged && IsPartitioned())
		{
			Subsystem->CleanupObsoletePartitionActors(this, LastGeneratedBounds);
		}

		Subsystem->RegisterOrUpdateExecutionSource(this, /*bDoPartitionMapping=*/bWasGeneratedOrGenerating);
	}

	// A local component regenerates through its original.
	if (bWasGeneratedOrGenerating && !IsLocalComponent())
	{
		IPCGGraphExecutionState::FGenerateParams GenerateParams;
		GenerateParams.bEvenIfAlreadyGenerated = bForceRefresh;
		RequestGeneration(GenerateParams);
	}
}

void UPCGComponentBase::DirtyGenerated(EPCGComponentDirtyFlag DirtyFlag, bool bDispatchToLocalSources)
{
	UPCGSubsystem* Subsystem = GetSubsystem();
	if (Subsystem && Subsystem->IsGraphCacheDebuggingEnabled())
	{
		UE_LOGF(LogPCG, Log, "[%ls] --- DIRTY GENERATED ---", *GetOwner()->GetName());
	}

	bDirtyGenerated = true;
	InvalidateCachedData(DirtyFlag);

	if (Subsystem && bDispatchToLocalSources && IsPartitioned() && GetExecutionState().IsActive())
	{
		Subsystem->DirtyGraph(this, LastGeneratedBounds, DirtyFlag);
	}
}

void UPCGComponentBase::StartGenerationInProgress()
{
	bGenerationInProgress = true;

	// The original of a local component is not guaranteed to execute anything itself, so its locals mark it; its own PostProcessGraph clears it.
	if (IsLocalComponent())
	{
		if (UPCGComponentBase* OriginalComponent = GetOriginalComponentBase(); OriginalComponent && OriginalComponent != this)
		{
			OriginalComponent->bGenerationInProgress = true;
		}
	}
}

void UPCGComponentBase::RegisterDynamicTracking(const UPCGSettings* InSettings, const TArrayView<TPair<FPCGSelectionKey, bool>>& InDynamicKeysAndCulling)
{
	ChangeTracker.RegisterDynamicTracking(InSettings, InDynamicKeysAndCulling);
}

void UPCGComponentBase::RegisterDynamicTracking(const FPCGSelectionKeyToSettingsMap& InKeysToSettings)
{
	ChangeTracker.RegisterDynamicTracking(InKeysToSettings);
}

bool UPCGComponentBase::UpdateTrackingCache(TArray<FPCGSelectionKey>* OptionalChangedKeys)
{
	// Without an owner, it probably means we are in a BP template, so no need to update the tracking cache.
	// Same for local components, as we will use the cache of the original component.
	if (!GetOwner() || GetExecutionState().IsLocalSource())
	{
		return false;
	}

	const UPCGGraph* Graph = GetGraph();

	FPCGSelectionKeyToSettingsMap AdditionalKeysToSettings;
	if (Graph)
	{
		AppendTrackedKeys(AdditionalKeysToSettings);
	}

	return ChangeTracker.UpdateTrackingCache(Graph, OptionalChangedKeys, MoveTemp(AdditionalKeysToSettings));
}

void UPCGComponentBase::UpdateTracking()
{
	if (UPCGSubsystem* Subsystem = GetSubsystem())
	{
		TArray<FPCGSelectionKey> ChangedKeys;
		if (UpdateTrackingCache(&ChangedKeys))
		{
			Subsystem->UpdateTracking(this, &ChangedKeys);
		}
	}
}

void UPCGComponentBase::UpdateDynamicTracking()
{
	ChangeTracker.UpdateDynamicTracking(this);
}

void UPCGComponentBase::StartIgnoringChangeOriginDuringGeneration(const UObject* InChangeOriginToIgnore)
{
	StartIgnoringChangeOriginsDuringGeneration(TArrayView<const UObject*>(&InChangeOriginToIgnore, 1));
}

void UPCGComponentBase::StartIgnoringChangeOriginsDuringGeneration(const TArrayView<const UObject*> InChangeOriginsToIgnore)
{
	UE::TWriteScopeLock Lock(IgnoredChangeOriginsLock);
	for (const UObject* InChangeOriginToIgnore : InChangeOriginsToIgnore)
	{
		if (int32* FoundCounter = IgnoredChangeOriginsToCounters.Find(InChangeOriginToIgnore))
		{
			int32& Counter = *FoundCounter; // Put in local variable to evade SA warnings.
			ensure(Counter >= 0);

			Counter = FMath::Max(0, Counter) + 1;
		}
		else
		{
			IgnoredChangeOriginsToCounters.Add(InChangeOriginToIgnore, 1);
		}
	}
}

void UPCGComponentBase::StopIgnoringChangeOriginDuringGeneration(const UObject* InChangeOriginToIgnore)
{
	StopIgnoringChangeOriginsDuringGeneration(TArrayView<const UObject*>(&InChangeOriginToIgnore, 1));
}

void UPCGComponentBase::StopIgnoringChangeOriginsDuringGeneration(const TArrayView<const UObject*> InChangeOriginsToIgnore)
{
	UE::TWriteScopeLock Lock(IgnoredChangeOriginsLock);

	for (const UObject* InChangeOriginToIgnore : InChangeOriginsToIgnore)
	{
		int32* FoundCounter = IgnoredChangeOriginsToCounters.Find(InChangeOriginToIgnore);
		if (ensure(FoundCounter))
		{
			int32& Counter = *FoundCounter; // Put in local variable to evade SA warnings.
			ensure(Counter > 0);

			if (--Counter <= 0)
			{
				IgnoredChangeOriginsToCounters.Remove(InChangeOriginToIgnore);
			}
		}
	}
}

bool UPCGComponentBase::IsIgnoringChangeOrigin(const UObject* InChangeOrigin) const
{
	const UObject* Dummy = nullptr;
	return IsIgnoringAnyChangeOrigins(TArrayView<const UObject*>(&InChangeOrigin, 1), Dummy);
}

bool UPCGComponentBase::IsIgnoringAnyChangeOrigins(const TArrayView<const UObject*> InChangeOrigins, const UObject*& OutFirstObjectFound) const
{
	EPCGIgnoreChangeOriginReason Reason;
	return IsIgnoringAnyChangeOrigins(InChangeOrigins, OutFirstObjectFound, Reason);
}

bool UPCGComponentBase::IsIgnoringAnyChangeOrigins(const TArrayView<const UObject*> InChangeOrigins, const UObject*& OutFirstObjectFound, EPCGIgnoreChangeOriginReason& OutReason) const
{
	OutReason = EPCGIgnoreChangeOriginReason::None;

	if (IsChangeOriginIgnoredByPolicy(InChangeOrigins, OutFirstObjectFound, OutReason))
	{
		return true;
	}

	{
		UE::TReadScopeLock Lock(IgnoredChangeOriginsLock);
		for (const UObject* ChangeOrigin : InChangeOrigins)
		{
			const int32* Counter = IgnoredChangeOriginsToCounters.Find(ChangeOrigin);
			if (Counter && ensure(*Counter > 0))
			{
				OutFirstObjectFound = ChangeOrigin;
				OutReason = EPCGIgnoreChangeOriginReason::GenerationIgnoredObject;
				return true;
			}
		}
	}

	if (UPCGGraph* Graph = GetGraph())
	{
		for (UClass* ChangeTrackingIgnoredClass : Graph->GetChangeTrackingIgnoredClasses())
		{
			for (const UObject* ChangeOrigin : InChangeOrigins)
			{
				if (ChangeOrigin && ChangeOrigin->IsA(ChangeTrackingIgnoredClass))
				{
					OutFirstObjectFound = ChangeOrigin;
					OutReason = EPCGIgnoreChangeOriginReason::GraphIgnoredClass;
					return true;
				}
			}
		}
	}

	return false;
}

void UPCGComponentBase::ResetIgnoredChangeOrigins(bool bLogIfAnyPresent)
{
	UE::TWriteScopeLock Lock(IgnoredChangeOriginsLock);

	if (bLogIfAnyPresent && !IgnoredChangeOriginsToCounters.IsEmpty())
	{
		UE_LOGF(LogPCG, Warning, "[%ls/%ls] ResetIgnoredChangeOrigins: IgnoredChangeOrigins should be empty but %d found, purged.",
			GetOwner() ? *GetOwner()->GetName() : TEXT("MISSINGACTOR"),
			*GetName(),
			IgnoredChangeOriginsToCounters.Num());
	}

	IgnoredChangeOriginsToCounters.Reset();
}

bool UPCGComponentBase::GetStackContext(FPCGStackContext& OutStackContext) const
{
	UPCGSubsystem* Subsystem = GetSubsystem();
	if (Subsystem && Subsystem->GetStackContext(this, OutStackContext))
	{
		FPCGStack ComponentStack;
		ComponentStack.PushFrame(this);
		OutStackContext.PrependParentStack(&ComponentStack);
		return true;
	}

	return false;
}

void UPCGComponentBase::LogImplicitInputUsage() const
{
	const UPCGGraph* Graph = GetGraph();
	const UPCGNode* InputNode = Graph ? Graph->GetInputNode() : nullptr;
	if (!InputNode || !Graph->HasDefaultConstructedInputs())
	{
		return;
	}

	TArray<FString> ConnectedPins;
	for (const FName Label : { PCGPinConstants::DefaultInputLabel, PCGInputOutputConstants::DefaultInputLabel, PCGInputOutputConstants::DefaultActorLabel, PCGInputOutputConstants::DefaultOriginalActorLabel, PCGInputOutputConstants::DefaultLandscapeLabel, PCGInputOutputConstants::DefaultLandscapeHeightLabel })
	{
		if (InputNode->IsOutputPinConnected(Label))
		{
			ConnectedPins.Add(Label.ToString());
		}
	}

	if (!ConnectedPins.IsEmpty())
	{
		UE_LOGF(LogPCG, Warning, "[%ls] Graph '%ls' reads the implicit input pins (%ls) of its input node, which this component leaves empty. Use explicit getter nodes instead, such as Get Actor Data or Get Landscape Data.", *GetExecutionState().GetDebugName(), *Graph->GetName(), *FString::Join(ConnectedPins, TEXT(", ")));
	}
}
#endif // WITH_EDITOR

FPCGComponentBaseInstanceData::FPCGComponentBaseInstanceData(const UPCGComponentBase* InSourceComponent)
	: FActorComponentInstanceData(InSourceComponent)
	, SourceComponent(InSourceComponent)
#if WITH_EDITOR
	, bGeneratedOffline(InSourceComponent->bGeneratedOffline)
	, CurrentEditingMode(InSourceComponent->CurrentEditingMode)
#endif
{
#if WITH_EDITOR
	PCGComponentBase::CaptureTrackedKeys(InSourceComponent->ChangeTracker.GetDynamicallyTrackedKeysToSettings(), DynamicallyTrackedKeysToSettings);
	PCGComponentBase::CaptureTrackedKeys(InSourceComponent->ChangeTracker.GetStaticallyTrackedKeysToSettings(), StaticallyTrackedKeysToSettings);
#endif
}

void FPCGComponentBaseInstanceData::ApplyToComponent(UActorComponent* Component, const ECacheApplyPhase CacheApplyPhase)
{
	Super::ApplyToComponent(Component, CacheApplyPhase);

	if (CacheApplyPhase != ECacheApplyPhase::PostUserConstructionScript)
	{
		return;
	}

	UPCGComponentBase* PCGComponent = CastChecked<UPCGComponentBase>(Component);

	// Forward-only state comes from the instance the construction script replaced; during undo/redo the annotated SourceComponent stands in for it.
	const UPCGComponentBase* ConstructionSourceComponent = PCGComponent->FindConstructionScriptSourceComponent(SourceComponent);

#if WITH_EDITOR
	// Properties without specifiers, transient properties and plain members are not carried over by the construction script.
	PCGComponent->bGeneratedOffline = bGeneratedOffline;
	PCGComponent->CurrentEditingMode = CurrentEditingMode;
	PCGComponent->ChangeTracker.RestoreTrackedKeysToSettings(PCGComponentBase::RestoreTrackedKeys(StaticallyTrackedKeysToSettings), PCGComponentBase::RestoreTrackedKeys(DynamicallyTrackedKeysToSettings));
	PCGComponent->RestoreConstructionScriptEditorState(ConstructionSourceComponent);
#endif

	RestoreLeafStateBeforeReconstruction(PCGComponent);

	PCGComponent->CompleteReconstruction(ConstructionSourceComponent);

#if WITH_EDITOR
	// The inherited content takes the restored editing mode.
	PCGComponent->ChangeTransientState(PCGComponent->CurrentEditingMode);
#endif

	FinalizeLeafStateAfterReconstruction(PCGComponent);

#if WITH_EDITOR
	// The refresh is delayed: a construction script cannot spawn partition actors itself. A load has nothing to refresh.
	if (!ConstructionSourceComponent || !ConstructionSourceComponent->HasAllFlags(RF_WasLoaded))
	{
		PCGComponent->Refresh();
	}
#endif
}

void FPCGComponentBaseInstanceData::AddReferencedObjects(FReferenceCollector& Collector)
{
	Super::AddReferencedObjects(Collector);

	Collector.AddReferencedObject(SourceComponent);
}

#undef LOCTEXT_NAMESPACE
