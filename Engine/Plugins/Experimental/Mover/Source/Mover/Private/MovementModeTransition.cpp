// Copyright Epic Games, Inc. All Rights Reserved.

#include "MovementModeTransition.h"
#include "Engine/BlueprintGeneratedClass.h"
#include "MoverComponent.h"
#include "MoverSimulationTypes.h"
#include "MoverTypes.h"


#include UE_INLINE_GENERATED_CPP_BY_NAME(MovementModeTransition)

const FTransitionEvalResult FTransitionEvalResult::NoTransition = FTransitionEvalResult();

UWorld* UBaseMovementModeTransition::GetWorld() const
{
	if (UMoverComponent* MoverComponent = GetMoverComponent())
	{
		return MoverComponent->GetWorld();
	}
	return nullptr;
}

void UBaseMovementModeTransition::OnRegistered()
{
	K2_OnRegistered();
}

void UBaseMovementModeTransition::OnUnregistered()
{
	K2_OnUnregistered();
}

UMoverComponent* UBaseMovementModeTransition::K2_GetMoverComponent() const
{
	// Transitions can belong to either a mode or the component itself - either way they're always ultimately outer'd to a mover comp
	return GetTypedOuter<UMoverComponent>();
}

PRAGMA_DISABLE_DEPRECATION_WARNINGS
FTransitionEvalResult UBaseMovementModeTransition::Evaluate_Implementation(const FSimulationTickParams& Params) const
{
	return OnEvaluate(Params);
}

void UBaseMovementModeTransition::Trigger_Implementation(const FSimulationTickParams& Params)
{
	OnTrigger(Params);
}
PRAGMA_ENABLE_DEPRECATION_WARNINGS

FTransitionEvalResult UBaseMovementModeTransition::OnEvaluate(const FSimulationTickParams& Params) const
{
	return FTransitionEvalResult::NoTransition;
}

#if WITH_EDITOR
EDataValidationResult UBaseMovementModeTransition::IsDataValid(FDataValidationContext& Context) const
{
	return EDataValidationResult::Valid;
}
#endif // WITH_EDITOR
