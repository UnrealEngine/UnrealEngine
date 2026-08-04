// Copyright Epic Games, Inc. All Rights Reserved.

#include "Elements/PCGSkinnedMeshSpawnerContext.h"

void FPCGSkinnedMeshSpawnerContext::ResetInputIterationData()
{
	FPCGMeshSpawnerContextBase::ResetInputIterationData();

	OverriddenDescriptors.Reset();
	PointAnimationValues.Reset();
	bAnimSelectionExtracted = false;
}