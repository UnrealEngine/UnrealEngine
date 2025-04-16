// Copyright Epic Games, Inc. All Rights Reserved.

#include "ChaosVDGenericDebugDrawDataComponent.h"

#include "ChaosVDRecording.h"

UChaosVDGenericDebugDrawDataComponent::UChaosVDGenericDebugDrawDataComponent()
{
	SetCanEverAffectNavigation(false);
	bNavigationRelevant = false;
	PrimaryComponentTick.bCanEverTick = false;
}

void UChaosVDGenericDebugDrawDataComponent::UpdateFromNewGameFrameData(const FChaosVDGameFrameData& InGameFrameData)
{
	if (TSharedPtr<FChaosVDDebugShapeDataContainer> DebugDrawShapeData = InGameFrameData.GetCustomDataHandler().GetData<FChaosVDDebugShapeDataContainer>())
	{
		CopyDataFromSourceMap<FChaosVDDebugDrawBoxDataWrapper>(DebugDrawShapeData->RecordedDebugDrawBoxesBySolverID, DebugDrawBoxes, SolverID);
		CopyDataFromSourceMap<FChaosVDDebugDrawLineDataWrapper>(DebugDrawShapeData->RecordedDebugDrawLinesBySolverID, DebugDrawLines, SolverID);
		CopyDataFromSourceMap<FChaosVDDebugDrawSphereDataWrapper>(DebugDrawShapeData->RecordedDebugDrawSpheresBySolverID, DebugDrawSpheres, SolverID);
		CopyDataFromSourceMap<FChaosVDDebugDrawImplicitObjectDataWrapper>(DebugDrawShapeData->RecordedDebugDrawImplicitObjectsBySolverID, DebugDrawImplicitObjects, SolverID);
	}
	else
	{
		ClearData();
	}
}

void UChaosVDGenericDebugDrawDataComponent::ClearData()
{
	DebugDrawBoxes.Reset();
	DebugDrawLines.Reset();
	DebugDrawSpheres.Reset();
	DebugDrawLines.Reset();
	DebugDrawImplicitObjects.Reset();
}
