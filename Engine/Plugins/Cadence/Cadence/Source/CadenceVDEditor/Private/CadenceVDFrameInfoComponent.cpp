// Copyright Epic Games, Inc. All Rights Reserved.

#include "CadenceVDFrameInfoComponent.h"

#include "ChaosVDRecording.h"
#include "Templates/SharedPointer.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(CadenceVDFrameInfoComponent)

void UCadenceVDFrameInfoComponent::UpdateFromSolverFrameData(const FChaosVDSolverFrameData& InSolverFrameData)
{
	Super::UpdateFromSolverFrameData(InSolverFrameData);

	const TSharedPtr<FCadenceVDFrameInfo> RecordedFrameInfo = InSolverFrameData.GetCustomData().GetData<FCadenceVDFrameInfo>();
	FrameInfo = RecordedFrameInfo.IsValid() ? *RecordedFrameInfo : FCadenceVDFrameInfo();
}

void UCadenceVDFrameInfoComponent::ClearData()
{
	FrameInfo = FCadenceVDFrameInfo();
}
