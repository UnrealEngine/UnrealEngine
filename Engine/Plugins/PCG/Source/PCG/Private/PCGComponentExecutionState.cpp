// Copyright Epic Games, Inc. All Rights Reserved.

#include "PCGComponentExecutionState.h"

#include "PCGComponent.h"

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

bool FPCGComponentExecutionState::IsActive() const
{
	return GetComponent()->bActivated;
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

// UE_DEPRECATED(5.8)
FPCGTaskId FPCGComponentExecutionState::GenerateLocalGetTaskId(EPCGHiGenGrid Grid)
{
	FGenerateParams GenerateParams;
	GenerateParams.bEvenIfAlreadyGenerated = true;
	GenerateParams.bGenerateLocalSources = Grid == EPCGHiGenGrid::Uninitialized;

	return Generate(GenerateParams);
}
