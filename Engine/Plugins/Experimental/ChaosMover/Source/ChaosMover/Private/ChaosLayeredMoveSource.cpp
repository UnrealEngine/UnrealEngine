// Copyright Epic Games, Inc. All Rights Reserved.

#include "ChaosMover/ChaosLayeredMoveSource.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(ChaosLayeredMoveSource)


void UChaosLayeredMoveSource::OnStart_Async(UMoverBlackboard* SimBlackboard, double CurrentSimTimeMs)
{
	if (FLayeredMoveBase* Move = LayeredMove.GetMutablePtr<FLayeredMoveBase>())
	{
		Move->StartMove_Async(SimBlackboard, CurrentSimTimeMs);
	}
}

void UChaosLayeredMoveSource::GenerateMove_Async(const FMoverTickStartData& StartState, const FMoverTimeStep& TimeStep, UMoverBlackboard* SimBlackboard, FProposedMove& OutProposedMove)
{
	if (FLayeredMoveBase* Move = LayeredMove.GetMutablePtr<FLayeredMoveBase>())
	{
		Move->GenerateMove_Async(StartState, TimeStep, SimBlackboard, OutProposedMove);
	}
}

bool UChaosLayeredMoveSource::IsFinished(double CurrentSimTimeMs) const
{
	if (const FLayeredMoveBase* Move = LayeredMove.GetPtr<FLayeredMoveBase>())
	{
		return Move->IsFinished(CurrentSimTimeMs);
	}

	return true;
}

void UChaosLayeredMoveSource::OnEnd_Async(UMoverBlackboard* SimBlackboard, double CurrentSimTimeMs)
{
	if (FLayeredMoveBase* Move = LayeredMove.GetMutablePtr<FLayeredMoveBase>())
	{
		Move->EndMove_Async(SimBlackboard, CurrentSimTimeMs);
	}
}
