// Copyright Epic Games, Inc. All Rights Reserved.

#include "ChaosVDAdditionalGTDataRouterComponent.h"

#include "ChaosVDRecording.h"
#include "ChaosVDScene.h"
#include "Actors/ChaosVDSolverInfoActor.h"

void UChaosVDAdditionalGTDataRouterComponent::UpdateFromSolverFrameData(const FChaosVDSolverFrameData& InSolverFrameData)
{
	if (!EnumHasAnyFlags(InSolverFrameData.GetAttributes(), EChaosVDSolverFrameAttributes::HasGTDataToReRoute))
	{
		return;
	}

	if (AChaosVDSolverInfoActor* Owner = Cast<AChaosVDSolverInfoActor>(GetOwner()))
	{
		if (TSharedPtr<FChaosVDScene> CVDScene = Owner->GetScene().Pin())
		{
			if (TSharedPtr<FChaosVDGameFrameDataWrapper> GTFrameDataWrapper = InSolverFrameData.GetCustomData().GetData<FChaosVDGameFrameDataWrapper>())
			{
				for (const TPair<int32, AChaosVDSolverInfoActor*>& SolverInfoWithID : CVDScene->GetSolverInfoActorsMap())
				{
					SolverInfoWithID.Value->UpdateFromNewGameFrameData(*GTFrameDataWrapper->FrameData);
				}
			}			
		}
	}
}

void UChaosVDAdditionalGTDataRouterComponent::ClearData()
{
}
