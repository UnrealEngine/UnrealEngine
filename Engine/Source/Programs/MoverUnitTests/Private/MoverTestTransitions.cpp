// Copyright Epic Games, Inc. All Rights Reserved.

#include "MoverTestTransitions.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MoverTestTransitions)

FTransitionEvalResult UTestMovementModeTransition::Evaluate_Implementation(const FSimulationTickParams& Params) const
{
	++NumEvaluations;
	return bIsArmed ? FTransitionEvalResult(TargetModeName) : FTransitionEvalResult::NoTransition;
}

void UTestMovementModeTransition::Trigger_Implementation(const FSimulationTickParams& Params)
{
	++NumTriggers;
}
