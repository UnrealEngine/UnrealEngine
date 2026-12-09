// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "PCGComponentBaseExecutionState.h"

#include "PCGComponentBase.h"
#include "PCGSubsystem.h"
#include "Graph/PCGGraphPerExecutionCache.h"
#include "Grid/PCGPartitionActor.h"
#include "Helpers/PCGHelpers.h"

#include "GameFramework/Actor.h"

FPCGComponentBaseExecutionState::FPCGComponentBaseExecutionState(UPCGComponentBase* InComponent)
	: Component(InComponent)
{
	check(Component);
}

int32 FPCGComponentBaseExecutionState::GetSeed() const
{
	return Component->Seed;
}

FString FPCGComponentBaseExecutionState::GetDebugName() const
{
	const AActor* Owner = Component->GetOwner();
	return Owner ? Owner->GetName() : Component->GetName();
}

FTransform FPCGComponentBaseExecutionState::GetTransform() const
{
	const AActor* Owner = Component->GetOwner();
	return Owner ? Owner->GetTransform() : FTransform::Identity;
}

FTransform FPCGComponentBaseExecutionState::GetOriginalTransform() const
{
	const IPCGGraphExecutionSource* OriginalSource = GetOriginalSource();
	return (OriginalSource && OriginalSource != Component) ? OriginalSource->GetExecutionState().GetTransform() : GetTransform();
}

UWorld* FPCGComponentBaseExecutionState::GetWorld() const
{
	return Component->GetWorld();
}

UObject* FPCGComponentBaseExecutionState::GetTarget() const
{
	return Component->GetOwner();
}

bool FPCGComponentBaseExecutionState::HasAuthority() const
{
	const AActor* Owner = Component->GetOwner();
	return Owner && Owner->HasAuthority();
}

FBox FPCGComponentBaseExecutionState::GetBounds() const
{
	return IPCGBaseSubsystem::GetOrCreateExecutionCacheValue(Component, PCGPerExecutionCacheGuids::Bounds, [this]()
	{
		return PCGHelpers::GetGridBounds(Component->GetOwner(), Component);
	});
}

FBox FPCGComponentBaseExecutionState::GetOriginalBounds() const
{
	if (!Component->IsLocalComponent())
	{
		return GetBounds();
	}

	return IPCGBaseSubsystem::GetOrCreateExecutionCacheValue(Component, PCGPerExecutionCacheGuids::OriginalBounds, [this]()
	{
		const UPCGComponentBase* OriginalComponent = Component->GetOriginalComponentBase();
		const UPCGComponentBase* ValidComponent = OriginalComponent ? OriginalComponent : Component;
		return PCGHelpers::GetGridBounds(ValidComponent->GetOwner(), ValidComponent);
	});
}

FBox FPCGComponentBaseExecutionState::GetLocalSpaceBounds() const
{
	return IPCGBaseSubsystem::GetOrCreateExecutionCacheValue(Component, PCGPerExecutionCacheGuids::LocalSpaceBounds, [this]()
	{
		return PCGHelpers::GetActorLocalBounds(Component->GetOwner());
	});
}

FBox FPCGComponentBaseExecutionState::GetOriginalLocalSpaceBounds() const
{
	if (!Component->IsLocalComponent())
	{
		return GetLocalSpaceBounds();
	}

	return IPCGBaseSubsystem::GetOrCreateExecutionCacheValue(Component, PCGPerExecutionCacheGuids::OriginalLocalSpaceBounds, [this]()
	{
		const UPCGComponentBase* OriginalComponent = Component->GetOriginalComponentBase();
		const UPCGComponentBase* ValidComponent = OriginalComponent ? OriginalComponent : Component;
		return PCGHelpers::GetActorLocalBounds(ValidComponent->GetOwner());
	});
}

FBox FPCGComponentBaseExecutionState::GetTotalBounds() const
{
	// Includes the generated components, so that the tracking knows what the previous generation covered.
	return IPCGBaseSubsystem::GetOrCreateExecutionCacheValue(Component, PCGPerExecutionCacheGuids::TotalBounds, [this]()
	{
		return PCGHelpers::GetActorBounds(Component->GetOwner(), /*bIgnorePCGCreatedComponents=*/false);
	});
}

UPCGData* FPCGComponentBaseExecutionState::GetSelfData() const
{
	return IPCGBaseSubsystem::GetOrCreateExecutionCacheValue(Component, PCGPerExecutionCacheGuids::SelfData, [this]()
	{
		return PCGHelpers::CreateActorSpatialData(Component->GetOwner(), Component);
	});
}

UPCGGraph* FPCGComponentBaseExecutionState::GetGraph() const
{
	return Component->GetGraph();
}

UPCGGraphInstance* FPCGComponentBaseExecutionState::GetGraphInstance() const
{
	return Component->GetGraphInstance();
}

void FPCGComponentBaseExecutionState::Cancel()
{
	Component->CancelGeneration();
}

void FPCGComponentBaseExecutionState::OnGraphExecutionAborted(bool bQuiet, bool bCleanupUnusedResources)
{
	// Cancelling an idle source only drops its queued refresh and cleanup tasks: there is no generation to clean up after or to report as aborted.
	if (Component->IsGenerating())
	{
		Component->OnProcessGraphAborted(bQuiet, bCleanupUnusedResources);
	}
	else
	{
		Component->OnPendingTasksCancelled();
	}
}

bool FPCGComponentBaseExecutionState::IsGenerating() const
{
	return Component->IsGenerating();
}

bool FPCGComponentBaseExecutionState::IsGenerated() const
{
	return Component->bGenerated;
}

FBox FPCGComponentBaseExecutionState::GetGeneratedBounds() const
{
	return Component->LastGeneratedBounds;
}

FPCGTaskId FPCGComponentBaseExecutionState::GetGenerationTaskId() const
{
	return Component->GetGenerationTaskId();
}

FPCGTaskId FPCGComponentBaseExecutionState::Generate(const FGenerateParams& InGenerateParams)
{
	return Component->RequestGeneration(InGenerateParams);
}

FPCGTaskId FPCGComponentBaseExecutionState::Cleanup(const FCleanupParams& InCleanupParams)
{
	return Component->RequestCleanup(InCleanupParams);
}

void FPCGComponentBaseExecutionState::ExecutePreGraph(FPCGContext* InContext)
{
	Component->ExecutePreGraph(InContext);
}

IPCGGraphExecutionSource* FPCGComponentBaseExecutionState::GetOriginalSource() const
{
	return Component->GetOriginalComponentBase();
}

IPCGGraphExecutionSource* FPCGComponentBaseExecutionState::GetLocalSource(const FPCGGridDescriptor& GridDescriptor, const FIntVector& CellCoords) const
{
	UPCGSubsystem* Subsystem = Component->GetSubsystem();
	const UPCGComponentBase* OriginalComponent = Component->GetOriginalComponentBase();
	return (Subsystem && OriginalComponent) ? Subsystem->GetLocalComponentBase(GridDescriptor, CellCoords, OriginalComponent) : nullptr;
}

bool FPCGComponentBaseExecutionState::IsPartitioned() const
{
	return Component->IsPartitioned();
}

bool FPCGComponentBaseExecutionState::IsLocalSource() const
{
	return Component->IsLocalComponent();
}

bool FPCGComponentBaseExecutionState::Use2DGrid() const
{
	return Component->Use2DGrid();
}

FPCGGridDescriptor FPCGComponentBaseExecutionState::GetGridDescriptor(uint32 InGridSize) const
{
	return Component->GetGridDescriptor(InGridSize);
}

uint32 FPCGComponentBaseExecutionState::GetGenerationGridSize() const
{
	return (IsPartitioned() || IsLocalSource()) ? Component->GetGenerationGridSize() : PCGHiGenGrid::UninitializedGridSize();
}

FIntVector FPCGComponentBaseExecutionState::GetGenerationGridCoords() const
{
	const APCGPartitionActor* PartitionActor = Cast<APCGPartitionActor>(Component->GetOwner());
	return PartitionActor ? PartitionActor->GetGridCoord() : FIntVector::ZeroValue;
}

void FPCGComponentBaseExecutionState::StoreOutputDataForPin(const FString& InResourceKey, const FPCGDataCollection& InData) const
{
	Component->StoreOutputDataForPin(InResourceKey, InData);
}

const FPCGDataCollection* FPCGComponentBaseExecutionState::RetrieveOutputDataForPin(const FString& InResourceKey) const
{
	return Component->RetrieveOutputDataForPin(InResourceKey);
}

bool FPCGComponentBaseExecutionState::IsInPreviewMode() const
{
	return Component->IsInPreviewMode();
}

FPCGManagedResourceContainer* FPCGComponentBaseExecutionState::GetManagedResourceContainer()
{
	return &Component->ManagedResourceContainer;
}

FTransactionallySafeCriticalSection* FPCGComponentBaseExecutionState::GetManagedResourceContainerLock()
{
	return &Component->GeneratedResourcesLock;
}

void FPCGComponentBaseExecutionState::OnManagedResourceAdded(UPCGManagedResource* InResource)
{
	Component->OnManagedResourceAdded(InResource);
}

FPCGSourceDataContainer* FPCGComponentBaseExecutionState::GetSourceDataContainer()
{
	return &Component->SourceDataContainer;
}

const FPCGSourceDataContainer* FPCGComponentBaseExecutionState::GetSourceDataContainer() const
{
	return &Component->SourceDataContainer;
}

IPCGBaseSubsystem* FPCGComponentBaseExecutionState::GetSubsystem() const
{
	return Component->GetSubsystem();
}

#if PCG_PROFILING_ENABLED
const PCGUtils::FExtraCapture& FPCGComponentBaseExecutionState::GetExtraCapture() const
{
	return Component->ExtraCapture;
}

PCGUtils::FExtraCapture& FPCGComponentBaseExecutionState::GetExtraCapture()
{
	return Component->ExtraCapture;
}

const FPCGGraphExecutionInspection& FPCGComponentBaseExecutionState::GetInspection() const
{
	return Component->ExecutionInspection;
}

FPCGGraphExecutionInspection& FPCGComponentBaseExecutionState::GetInspection()
{
	return Component->ExecutionInspection;
}
#endif // PCG_PROFILING_ENABLED

#if WITH_EDITOR
void FPCGComponentBaseExecutionState::RegisterDynamicTracking(const UPCGSettings* InSettings, const TArrayView<TPair<FPCGSelectionKey, bool>>& InDynamicKeysAndCulling)
{
	Component->RegisterDynamicTracking(InSettings, InDynamicKeysAndCulling);
}

void FPCGComponentBaseExecutionState::RegisterDynamicTracking(const FPCGSelectionKeyToSettingsMap& InKeysToSettings)
{
	Component->RegisterDynamicTracking(InKeysToSettings);
}

TArray<FPCGSelectionKey> FPCGComponentBaseExecutionState::GatherTrackingKeys() const
{
	return Component->ChangeTracker.GatherTrackingKeys();
}

bool FPCGComponentBaseExecutionState::IsKeyTrackedAndCulled(const FPCGSelectionKey& Key, bool& bOutIsCulled) const
{
	return Component->ChangeTracker.IsKeyTrackedAndCulled(Key, bOutIsCulled);
}

void FPCGComponentBaseExecutionState::ForEachSettingTrackingKey(const FPCGSelectionKey& InKey, const TFunctionRef<void(const FPCGSelectionKey&, const FPCGSettingsAndCulling&)> InCallback) const
{
	Component->ChangeTracker.ForEachSettingTrackingKey(InKey, InCallback);
}

void FPCGComponentBaseExecutionState::AddLocalSourceDynamicTrackingKeys(const FPCGSelectionKeyToSettingsMap& LocalSourceDynamicTrackingKeys)
{
	Component->ChangeTracker.AddLocalSourceDynamicTrackingKeys(LocalSourceDynamicTrackingKeys);
}

void FPCGComponentBaseExecutionState::AddLocalSourceCurrentTrackingKeys(const FPCGSelectionKeyToSettingsMap& LocalSourceCurrentExecutionTrackingKeys, const TSet<const UPCGSettings*>& LocalSourceCurrentExecutionTrackingSettings)
{
	Component->ChangeTracker.AddLocalSourceCurrentTrackingKeys(LocalSourceCurrentExecutionTrackingKeys, LocalSourceCurrentExecutionTrackingSettings);
}

bool FPCGComponentBaseExecutionState::IsRefreshInProgress() const
{
	return Component->IsRefreshInProgress();
}

FPCGDynamicTrackingPriority FPCGComponentBaseExecutionState::GetDynamicTrackingPriority() const
{
	// Hash [0, 1]
	double Fraction = static_cast<double>(GetTypeHash(Component->GetPathName())) / std::numeric_limits<uint32>::max();
	// Divide Fraction by 2^14 so that max value most significant decimal is the 5th (1.0 / 16384 -> 0.00006103515625)
	// TrackingPriority is rounded to 4 decimals so that Fraction (Hash) doesn't interfere with it (or almost never, in which case difference in value would be minimal).
	Fraction /= 16384;

	// So that leading integer and fractional user part stay the same add or subtract the hash based fraction based on sign
	return Component->TrackingPriority >= 0 ? Component->TrackingPriority + Fraction : Component->TrackingPriority - Fraction;
}

bool FPCGComponentBaseExecutionState::WasGeneratedThisSession() const
{
	return Component->bWasGeneratedThisSession;
}
#endif // WITH_EDITOR
