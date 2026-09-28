// Copyright Epic Games, Inc. All Rights Reserved.

#include "PCGComponentExecutionState.h"

#include "PCGComponent.h"
#include "PCGSubsystem.h"
#include "Grid/PCGPartitionActor.h"

#include "GameFramework/Actor.h"

FPCGComponentExecutionState::FPCGComponentExecutionState(UPCGComponent* InComponent)
	: FPCGComponentBaseExecutionState(InComponent)
{
}

UPCGComponent* FPCGComponentExecutionState::GetComponent() const
{
	// Only UPCGComponent instantiates this adapter.
	return static_cast<UPCGComponent*>(Component);
}

UPCGData* FPCGComponentExecutionState::GetSelfData() const
{
	return GetComponent()->GetActorPCGData();
}

FTransform FPCGComponentExecutionState::GetOriginalTransform() const
{
	if (IPCGGraphExecutionSource* OriginalSource = GetOriginalSource())
	{
		return OriginalSource->GetExecutionState().GetTransform();
	}
	else
	{
		return GetTransform();
	}
}

bool FPCGComponentExecutionState::IsActive() const
{
	return GetComponent()->bActivated;
}

FBox FPCGComponentExecutionState::GetOriginalBounds() const
{
	return GetComponent()->GetOriginalGridBounds();
}

FBox FPCGComponentExecutionState::GetLocalSpaceBounds() const
{
	return GetComponent()->GetLocalSpaceBounds();
}

FBox FPCGComponentExecutionState::GetOriginalLocalSpaceBounds() const
{
	return GetComponent()->GetOriginalLocalSpaceBounds();
}

FBox FPCGComponentExecutionState::GetTotalBounds() const
{
	return GetComponent()->GetTotalBounds();
}

bool FPCGComponentExecutionState::Use2DGrid() const
{
	return GetComponent()->Use2DGrid();
}

bool FPCGComponentExecutionState::IsManagedByRuntimeGenSystem() const
{
	return GetComponent()->IsManagedByRuntimeGenSystem();
}

const UPCGSchedulingPolicyBase* FPCGComponentExecutionState::GetRuntimeGenSchedulingPolicy() const
{
	return GetComponent()->GetRuntimeGenSchedulingPolicy();
}

const FPCGRuntimeGenerationRadii& FPCGComponentExecutionState::GetGenerationRadii() const
{
	return GetComponent()->GetGenerationRadii();
}

double FPCGComponentExecutionState::GetGenerationRadiusFromGrid(uint32 InGrid) const
{
	return GetComponent()->GetGenerationRadiusFromGrid(InGrid);
}

double FPCGComponentExecutionState::GetCleanupRadiusFromGrid(uint32 InGrid) const
{
	return GetComponent()->GetCleanupRadiusFromGrid(InGrid);
}

IPCGGraphExecutionSource* FPCGComponentExecutionState::GetOriginalSource() const
{
	return GetComponent()->GetOriginalComponent();
}

IPCGGraphExecutionSource* FPCGComponentExecutionState::GetLocalSource(const FPCGGridDescriptor& GridDescriptor, const FIntVector& CellCoords) const
{
	if (UPCGSubsystem* Subsystem = Cast<UPCGSubsystem>(GetSubsystem()))
	{
		if (UPCGComponent* OriginalComponent = Cast<UPCGComponent>(GetOriginalSource()))
		{
			return Subsystem->GetLocalComponent(GridDescriptor, CellCoords, OriginalComponent);
		}
	}

	return nullptr;
}

bool FPCGComponentExecutionState::IsPartitioned() const
{
	return GetComponent()->IsPartitioned();
}

bool FPCGComponentExecutionState::IsLocalSource() const
{
	return GetComponent()->IsLocalComponent();
}

FPCGGridDescriptor FPCGComponentExecutionState::GetGridDescriptor(uint32 InGridSize) const
{
	return GetComponent()->GetGridDescriptor(InGridSize);
}

uint32 FPCGComponentExecutionState::GetGenerationGridSize() const
{
	return (IsPartitioned() || IsLocalSource()) ? GetComponent()->GetGenerationGridSize() : PCGHiGenGrid::UninitializedGridSize();
}

FIntVector FPCGComponentExecutionState::GetGenerationGridCoords() const
{
	if (APCGPartitionActor* PartitionActor = Cast<APCGPartitionActor>(GetComponent()->GetOwner()))
	{
		return PartitionActor->GetGridCoord();
	}

	return FIntVector::ZeroValue;
}

bool FPCGComponentExecutionState::IsInPreviewMode() const
{
	return GetComponent()->IsInPreviewMode();
}

void FPCGComponentExecutionState::StoreOutputDataForPin(const FString& InResourceKey, const FPCGDataCollection& InData) const
{
	GetComponent()->StoreOutputDataForPin(InResourceKey, InData);
}

const FPCGDataCollection* FPCGComponentExecutionState::RetrieveOutputDataForPin(const FString& InResourceKey) const
{
	return GetComponent()->RetrieveOutputDataForPin(InResourceKey);
}

// UE_DEPRECATED(5.8)
FPCGTaskId FPCGComponentExecutionState::GenerateLocalGetTaskId(EPCGHiGenGrid Grid)
{
	FGenerateParams GenerateParams;
	GenerateParams.bEvenIfAlreadyGenerated = true;
	GenerateParams.bGenerateLocalSources = Grid == EPCGHiGenGrid::Uninitialized;

	return Generate(GenerateParams);
}

#if WITH_EDITOR
void FPCGComponentExecutionState::RegisterDynamicTracking(const UPCGSettings* InSettings, const TArrayView<TPair<FPCGSelectionKey, bool>>& InDynamicKeysAndCulling)
{
	GetComponent()->RegisterDynamicTracking(InSettings, InDynamicKeysAndCulling);
}

void FPCGComponentExecutionState::RegisterDynamicTracking(const FPCGSelectionKeyToSettingsMap& InKeysToSettings)
{
	GetComponent()->RegisterDynamicTracking(InKeysToSettings);
}

TArray<FPCGSelectionKey> FPCGComponentExecutionState::GatherTrackingKeys() const
{
	return GetComponent()->GatherTrackingKeys();
}

bool FPCGComponentExecutionState::IsKeyTrackedAndCulled(const FPCGSelectionKey& Key, bool& bOutIsCulled) const
{
	return GetComponent()->IsKeyTrackedAndCulled(Key, bOutIsCulled);
}

void FPCGComponentExecutionState::ForEachSettingTrackingKey(const FPCGSelectionKey& InKey, const TFunctionRef<void(const FPCGSelectionKey&, const FPCGSettingsAndCulling&)> InCallback) const
{
	GetComponent()->ApplyToEachSettings(InKey, InCallback);
}

void FPCGComponentExecutionState::AddLocalSourceDynamicTrackingKeys(const FPCGSelectionKeyToSettingsMap& LocalSourceDynamicTrackingKeys)
{
	GetComponent()->ChangeTracker.AddLocalSourceDynamicTrackingKeys(LocalSourceDynamicTrackingKeys);
}

void FPCGComponentExecutionState::AddLocalSourceCurrentTrackingKeys(const FPCGSelectionKeyToSettingsMap& LocalSourceCurrentExecutionTrackingKeys, const TSet<const UPCGSettings*>& LocalSourceCurrentExecutionTrackingSettings)
{
	GetComponent()->ChangeTracker.AddLocalSourceCurrentTrackingKeys(LocalSourceCurrentExecutionTrackingKeys, LocalSourceCurrentExecutionTrackingSettings);
}

bool FPCGComponentExecutionState::IsRefreshInProgress() const
{
	return GetComponent()->IsRefreshInProgress();
}

FPCGDynamicTrackingPriority FPCGComponentExecutionState::GetDynamicTrackingPriority() const
{
	const UPCGComponent* PCGComponent = GetComponent();

	// Hash [0, 1]
	double Fraction = static_cast<double>(GetTypeHash(PCGComponent->GetPathName())) / std::numeric_limits<uint32>::max();
	// Divide Fraction by 2^14 so that max value most significant decimal is the 5th (1.0 / 16384 -> 0.00006103515625)
	// TrackingPriority is rounded to 4 decimals so that Fraction (Hash) doesn't interfere with it (or almost never, in which case difference in value would be minimal).
	Fraction /= 16384;

	// So that leading integer and fractional user part stay the same add or subtract the hash based fraction based on sign
	return PCGComponent->TrackingPriority >= 0 ? (double)PCGComponent->TrackingPriority + Fraction : (double)PCGComponent->TrackingPriority - Fraction;
}

#endif // WITH_EDITOR
