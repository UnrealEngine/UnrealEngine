// Copyright Epic Games, Inc. All Rights Reserved.

#include "PCGDefaultActorExecutionSource.h"

#include "PCGSubsystem.h"
#include "Data/PCGUnionData.h"
#include "Helpers/PCGHelpers.h"

#include "GameFramework/Actor.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(PCGDefaultActorExecutionSource)

FPCGDefaultActorExecutionState::FPCGDefaultActorExecutionState(UPCGDefaultActorExecutionSource* InSource)
	: FPCGDefaultExecutionState(InSource)
{
}

FString FPCGDefaultActorExecutionState::GetDebugName() const
{
	return FString(TEXT("PCGDefaultActorExecutionSource - "))
#if WITH_EDITOR
		+ FString(GetActor() ? GetActor()->GetActorLabel() : TEXT("Unknown actor"));
#else
		+ FString(GetActor() ? GetActor()->GetName() : TEXT("Unknown actor"));
#endif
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

void FPCGDefaultActorExecutionState::ExecutePreGraph(FPCGContext* Context)
{
	// Actor execution states have only self-data, and will not fill in other pins.
	// @todo_pcg: should we also set bounds?
	AActor* Actor = GetActor();
	UPCGSubsystem* PCGSubsystem = Actor ? UPCGSubsystem::GetInstance(Actor->GetWorld()) : nullptr;
	if (PCGSubsystem)
	{
		bool bFound = false;
		UPCGData* SelfData = PCGSubsystem->GetSelfPCGData(GetTypedSource()->CurrentGenerationTask, bFound);
		if (!bFound)
		{
			FPCGGetDataFunctionRegistryParams Params;
			Params.Source = GetSource();
			Params.bParseActor = true;
			Params.DataTypeFilter = EPCGDataType::Spatial;

			FPCGGetDataFunctionRegistryOutput Output;
			FPCGModule::ConstGetDataFunctionRegistry().GetDataFromActor(/*Context=*/nullptr, Params, Actor, Output);

			if (Output.Collection.TaggedData.Num() > 1)
			{
				UPCGUnionData* Union = NewObject<UPCGUnionData>();
				for (const FPCGTaggedData& TaggedData : Output.Collection.TaggedData)
				{
					Union->AddData(CastChecked<const UPCGSpatialData>(TaggedData.Data));
				}

				SelfData = Union;
			}
			else if (Output.Collection.TaggedData.Num() == 1)
			{
				SelfData = const_cast<UPCGData*>(Output.Collection.TaggedData[0].Data.Get());
			}
			
			PCGSubsystem->SetSelfPCGData(GetTypedSource()->CurrentGenerationTask, SelfData);
		}
	}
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

FBox FPCGDefaultActorExecutionState::GetLocalSpaceBounds() const
{
	if (AActor* Actor = GetActor())
	{
		return PCGHelpers::GetActorLocalBounds(Actor);
	}
	else
	{
		return FPCGDefaultExecutionState::GetLocalSpaceBounds();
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