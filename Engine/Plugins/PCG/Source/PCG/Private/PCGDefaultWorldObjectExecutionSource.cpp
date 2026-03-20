// Copyright Epic Games, Inc. All Rights Reserved.

#include "PCGDefaultWorldObjectExecutionSource.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(PCGDefaultWorldObjectExecutionSource)

FPCGDefaultWorldObjectExecutionState::FPCGDefaultWorldObjectExecutionState(UPCGDefaultWorldObjectExecutionSource* InSource)
	: FPCGDefaultExecutionState(InSource)
{
}

FString FPCGDefaultWorldObjectExecutionState::GetDebugName() const
{
	return FString(TEXT("PCGDefaultWorldObjectExecutionSource - ")) + (GetWorldObject() ? GetWorldObject()->GetName() : TEXT("Unknown object"));
}

UObject* FPCGDefaultWorldObjectExecutionState::GetTarget() const
{
	return GetWorldObject();
}

UWorld* FPCGDefaultWorldObjectExecutionState::GetWorld() const
{
	if (UObject* Object = GetWorldObject())
	{
		return Object->GetWorld();
	}
	else
	{
		return FPCGDefaultExecutionState::GetWorld();
	}
}

UPCGDefaultWorldObjectExecutionSource::UPCGDefaultWorldObjectExecutionSource()
{
	// Inefficient but more foolproof - we'll replace the previously created state from the base class by our version.
	State = MakeUnique<FPCGDefaultWorldObjectExecutionState>(this);
}

void UPCGDefaultWorldObjectExecutionSource::Initialize(const FPCGDefaultWorldObjectExecutionSourceParams& InParams)
{
	UPCGDefaultExecutionSource::Initialize(InParams);
	SetWorldObject(InParams.WorldObject);
}