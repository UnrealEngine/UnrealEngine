// Copyright Epic Games, Inc. All Rights Reserved.

#include "Components/ChaosVDSolverJointConstraintDataComponent.h"

#include "ChaosVDRecording.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(ChaosVDSolverJointConstraintDataComponent)

void UChaosVDSolverJointConstraintDataComponent::UpdateFromNewSolverStageData(const FChaosVDSolverFrameData& InSolverFrameData, const FChaosVDFrameStageData& InSolverFrameStageData)
{
	if (EnumHasAnyFlags(InSolverFrameStageData.StageFlags, EChaosVDSolverStageFlags::ExplicitStage))
	{
		UpdateConstraintData(InSolverFrameStageData.RecordedJointConstraints);
	}
}
