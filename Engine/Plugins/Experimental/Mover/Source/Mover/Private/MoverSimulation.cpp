// Copyright Epic Games, Inc. All Rights Reserved.

#include "MoverSimulation.h"

#include "MoveLibrary/MoverBlackboard.h"
#include "MoveLibrary/RollbackBlackboardWrappers.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MoverSimulation)

UMoverSimulation::UMoverSimulation()
{
	Blackboard = CreateDefaultSubobject<UMoverBlackboard>(TEXT("MoverSimulationBlackboard"));
	RollbackBlackboard = CreateDefaultSubobject<URollbackBlackboard>(TEXT("MoverSimulationRollbackBlackboard"));

	// TODO: this should be set up depending on whether the simulation is real or purely for prediction 
	RollbackBlackboardSimWrapper = FRollbackBlackboardSimWrapper(*RollbackBlackboard, /*bIsPredictive*/ false);
}

const UMoverBlackboard* UMoverSimulation::GetBlackboard() const
{
	return Blackboard;
}

UMoverBlackboard* UMoverSimulation::GetBlackboard_Mutable()
{
	return Blackboard;
}

FRollbackBlackboardSimWrapper UMoverSimulation::GetRollbackBlackboardSimWrapper() const
{
	return RollbackBlackboardSimWrapper;
}

FRollbackBlackboardSimWrapper UMoverSimulation::GetRollbackBlackboardPredictionWrapper() const
{
	return FRollbackBlackboardSimWrapper(*RollbackBlackboard, /*bIsPredictive*/ true);
}