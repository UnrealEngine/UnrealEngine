// Copyright Epic Games, Inc. All Rights Reserved.

#include "PCGComponentBase.h"

#include "PCGContext.h"
#include "PCGGraph.h"
#include "PCGManagedResource.h"
#include "PCGModule.h"
#include "PCGSubsystem.h"
#include "Graph/PCGStackContext.h"
#include "Helpers/PCGActorHelpers.h"
#include "Helpers/PCGBlueprintHelpers.h"
#include "Helpers/PCGHelpers.h"

#include "Algo/Transform.h"
#include "Containers/Ticker.h"
#include "CoreGlobals.h"
#include "Engine/Level.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Misc/ScopeLock.h"
#include "UObject/Package.h"
#include "UObject/UObjectGlobals.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(PCGComponentBase)

#if WITH_EDITOR
#include "Misc/ITransactionObjectAnnotation.h"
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
#endif // WITH_EDITOR
}

void UPCGComponentBase::PostInitProperties()
{
	LLM_SCOPE_BYTAG(PCG);
	Super::PostInitProperties();

#if WITH_EDITOR
	BindGraphInstanceCallbacks();
#endif // WITH_EDITOR
}

void UPCGComponentBase::BeginDestroy()
{
	// BeginDestroy will end up calling OnComponentDestroyed and in this specific case we don't want to rename our Outputs to transient package.
	// Known case where GeneratedGraphOutput can be non empty here is the editor exit purge.
	GeneratedGraphOutput.Reset();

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
}

void UPCGComponentBase::PreEditUndo()
{
	Super::PreEditUndo();

	// The bounds must survive the undo so the restored resources and the mapping stay consistent.
	LastGeneratedBoundsPriorToUndo = LastGeneratedBounds;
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

	RefreshAfterUndo();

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
#endif // WITH_EDITOR

UPCGGraph* UPCGComponentBase::GetGraph() const
{
	return GraphInstance ? GraphInstance->GetGraph() : nullptr;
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

#if WITH_EDITOR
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
#endif // WITH_EDITOR

#undef LOCTEXT_NAMESPACE
