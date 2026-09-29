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
