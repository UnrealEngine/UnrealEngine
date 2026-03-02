// Copyright Epic Games, Inc. All Rights Reserved.

#include "PCGDefaultActorExecutionSource.h"

#include "PCGSubsystem.h"
#include "Helpers/PCGHelpers.h"

#include "GameFramework/Actor.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(PCGDefaultActorExecutionSource)

FPCGDefaultActorExecutionState::FPCGDefaultActorExecutionState(UPCGDefaultActorExecutionSource* InSource)
	: FPCGDefaultExecutionState(InSource)
{
}

UPCGData* FPCGDefaultActorExecutionState::GetSelfData() const
{
	if (AActor* Actor = GetActor())
	{
		if (UPCGSubsystem* PCGSubsystem = UPCGSubsystem::GetInstance(Actor->GetWorld()))
		{
			bool bFound = false;
			return PCGSubsystem->GetSelfPCGData(GetTypedSource()->CurrentGenerationTask, bFound);
		}
	}

	return FPCGDefaultExecutionState::GetSelfData();
}

FTransform FPCGDefaultActorExecutionState::GetTransform() const
{
	if (AActor* Actor = GetActor())
	{
		return Actor->GetTransform();
	}
	else
	{
		return FPCGDefaultExecutionState::GetTransform();
	}
}

UObject* FPCGDefaultActorExecutionState::GetTarget() const
{
	return GetActor();
}

UWorld* FPCGDefaultActorExecutionState::GetWorld() const
{
	if (AActor* Actor = GetActor())
	{
		return Actor->GetWorld();
	}
	else
	{
		return FPCGDefaultExecutionState::GetWorld();
	}
}

bool FPCGDefaultActorExecutionState::HasAuthority() const
{
	if (AActor* Actor = GetActor())
	{
		return Actor->HasAuthority();
	}
	else
	{
		return FPCGDefaultExecutionState::HasAuthority();
	}
}

FBox FPCGDefaultActorExecutionState::GetBounds() const
{
	if (AActor* Actor = GetActor())
	{
		return PCGHelpers::GetActorBounds(Actor);
	}
	else
	{
		return FPCGDefaultExecutionState::GetBounds();
	}
}

UPCGDefaultActorExecutionSource::UPCGDefaultActorExecutionSource()
{
	// Inefficient but more foolproof - we'll replace the previously created state from the base class by our version.
	State = MakeUnique<FPCGDefaultActorExecutionState>(this);
}

void UPCGDefaultActorExecutionSource::Initialize(const FPCGDefaultActorExecutionSourceParams& InParams)
{
	Super::Initialize(InParams);
	SetActor(InParams.Actor);
}

void UPCGDefaultActorExecutionSource::SetActor(AActor* InActor)
{
	Actor = InActor;
}

AActor* UPCGDefaultActorExecutionSource::GetActor()
{
	return Actor.Get();
}