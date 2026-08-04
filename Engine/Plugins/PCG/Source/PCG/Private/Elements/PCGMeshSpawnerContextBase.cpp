// Copyright Epic Games, Inc. All Rights Reserved.

#include "Elements/PCGMeshSpawnerContextBase.h"

void FPCGMeshSpawnerContextBase::ResetInputIterationData()
{
	bCurrentInputSetup = false;
	bSelectionDone = false;
	bPartitionDone = false;
	bCurrentDataSkippedDueToReuse = false;
	CurrentPointData = nullptr;
	CurrentOutputPointData = nullptr;
	MaterialOverrideHelper.Reset();
	CurrentPointIndex = 0;
	CurrentWriteIndex = 0;
	MeshToValueKey.Reset();
	CumulativeWeights.Reset();
	AttributeOverridePartition.Reset();
}
