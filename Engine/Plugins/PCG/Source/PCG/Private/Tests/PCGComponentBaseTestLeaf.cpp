// Copyright Epic Games, Inc. All Rights Reserved.

#include "Tests/PCGComponentBaseTestLeaf.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(PCGComponentBaseTestLeaf)

void UPCGComponentBaseTestSubsystem::AddReferencedObjects(UObject* InThis, FReferenceCollector& Collector)
{
	Super::AddReferencedObjects(InThis, Collector);

#if WITH_EDITOR
	CastChecked<UPCGComponentBaseTestSubsystem>(InThis)->IPCGBaseSubsystem::AddReferencedObjects(Collector);
#endif
}

void UPCGComponentBaseTestSubsystem::TickUntilIdle()
{
	do
	{
		Tick();
	} while (IsAnyGraphCurrentlyExecuting());
}

void UPCGComponentBaseTestSubsystem::OnPCGSourceGenerationDone(IPCGGraphExecutionSource* InExecutionSource, EPCGGenerationStatus InStatus)
{
	GenerationStatuses.Add(InStatus);
	IPCGBaseSubsystem::OnPCGSourceGenerationDone(InExecutionSource, InStatus);
}

FPCGComponentBaseTestLeafExecutionState::FPCGComponentBaseTestLeafExecutionState(UPCGComponentBaseTestLeaf* InComponent)
	: FPCGComponentBaseExecutionState(InComponent)
{
}

UPCGComponentBaseTestLeaf* FPCGComponentBaseTestLeafExecutionState::GetLeaf() const
{
	return static_cast<UPCGComponentBaseTestLeaf*>(Component);
}

FBox FPCGComponentBaseTestLeafExecutionState::GetBounds() const
{
	return GetLeaf()->Bounds;
}

bool FPCGComponentBaseTestLeafExecutionState::IsInPreviewMode() const
{
	return GetLeaf()->bIsInPreviewMode;
}

IPCGBaseSubsystem* FPCGComponentBaseTestLeafExecutionState::GetSubsystem() const
{
	return GetLeaf()->ExecutionSubsystem ? GetLeaf()->ExecutionSubsystem.Get() : FPCGComponentBaseExecutionState::GetSubsystem();
}

UPCGComponentBaseTestLeaf::UPCGComponentBaseTestLeaf(const FObjectInitializer& InObjectInitializer)
	: Super(InObjectInitializer)
	, ExecutionState(this)
{
}
