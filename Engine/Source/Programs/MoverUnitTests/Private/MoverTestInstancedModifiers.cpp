// Copyright Epic Games, Inc. All Rights Reserved.

#include "MoverTestInstancedModifiers.h"
#include "MoverSimulationTypes.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MoverTestInstancedModifiers)

bool FTestSimpleModifierData::operator==(const FMovementModifierInstancedData& Other) const
{
	if (!FMovementModifierInstancedData::operator==(Other))
	{
		return false;
	}

	// The base comparison checked the script struct, so Other is of this type.
	const FTestSimpleModifierData& OtherData = static_cast<const FTestSimpleModifierData&>(Other);
	return PreMovementTickCount == OtherData.PreMovementTickCount;
}

void FTestSimpleModifierData::NetSerialize(FArchive& Ar)
{
	FMovementModifierInstancedData::NetSerialize(Ar);
	Ar << PreMovementTickCount;
}

UTestSimpleModifier::UTestSimpleModifier()
	: CallLog(MakeShared<FTestInstancedModifierCallLog>())
{
	SetInstancedDataType(FTestSimpleModifierData::StaticStruct());
}

void UTestSimpleModifier::OnRegistered(const FInstancedMovementModifierRegistrationParams& Params)
{
	++CallLog->RegisteredCount;
}

void UTestSimpleModifier::OnUnregistered(const FInstancedMovementModifierRegistrationParams& Params)
{
	++CallLog->UnregisteredCount;
}

void UTestSimpleModifier::OnActivated(const FInstancedMovementModifierActivatedParams& Params)
{
	++CallLog->ActivationCount;
	CallLog->LastActivationOutputModifierCount = Params.SyncState.InstancedMovementModifiers.GetActiveModifiers().Num();
	CallLog->LastActivationStartingModifierCount = Params.StartingState.SyncState.InstancedMovementModifiers.GetActiveModifiers().Num();
	CallLog->LastActivationStartSimTimeMs = AccessExecutionData<FTestSimpleModifierData>().StartSimTimeMs;
}

void UTestSimpleModifier::OnDeactivated(const FInstancedMovementModifierDeactivatedParams& Params)
{
	++CallLog->DeactivationCount;
	CallLog->LastDeactivationOutputModifierCount = Params.SyncState.InstancedMovementModifiers.GetActiveModifiers().Num();
}

void UTestSimpleModifier::OnPreMovement(const FInstancedMovementModifierPreMovementParams& Params)
{
	FTestSimpleModifierData& Data = AccessExecutionData<FTestSimpleModifierData>();
	++Data.PreMovementTickCount;

	++CallLog->PreMovementCount;
	CallLog->PreMovementServerFrames.Add(Params.TimeStep.ServerFrame);
	if (Params.SimContext.Simulation != nullptr)
	{
		++CallLog->ContextSimulationCallCount;
	}
}

void UTestSimpleModifier::OnPostMovement(const FInstancedMovementModifierPostMovementParams& Params)
{
	++CallLog->PostMovementCount;
}

void UTestSimpleModifier::GetGameplayTags(const FMovementModifierInstancedData& InstanceData, FGameplayTagContainer& InOutTags) const
{
	// Binding validated the data type, so InstanceData is of this logic's type.
	const FTestSimpleModifierData& Data = static_cast<const FTestSimpleModifierData&>(InstanceData);
	if (Data.GrantedTag.IsValid())
	{
		InOutTags.AddTag(Data.GrantedTag);
	}
}

bool FTestSpeedModifierData::operator==(const FMovementModifierInstancedData& Other) const
{
	// The base comparison checked the script struct, so Other is of this type.
	return FMovementModifierInstancedData::operator==(Other)
		&& MaxSpeedBonus == static_cast<const FTestSpeedModifierData&>(Other).MaxSpeedBonus;
}

void FTestSpeedModifierData::NetSerialize(FArchive& Ar)
{
	FMovementModifierInstancedData::NetSerialize(Ar);
	Ar << MaxSpeedBonus;
}

UTestSpeedModifier::UTestSpeedModifier()
{
	SetInstancedDataType(FTestSpeedModifierData::StaticStruct());
}

float UTestSpeedModifier::SumMaxSpeedBonus(const FMovementModifierInstanceGroup& Modifiers)
{
	float TotalBonus = 0.0f;
	for (const TSharedPtr<FMovementModifierInstance>& Modifier : Modifiers.GetActiveModifiers())
	{
		const UClass* LogicClass = Modifier.IsValid() ? Modifier->GetLogicClass() : nullptr;
		if (LogicClass && LogicClass->IsChildOf(UTestSpeedModifier::StaticClass()) && Modifier->HasValidLogicAndData())
		{
			TotalBonus += static_cast<const FTestSpeedModifierData*>(Modifier->GetData())->MaxSpeedBonus;
		}
	}

	return TotalBonus;
}
