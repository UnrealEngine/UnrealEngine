// Copyright Epic Games, Inc. All Rights Reserved.

#include "Elements/PCGMeshSpawnerContextBase.h"

FPCGMeshSpawnerContextBase::FPackedInstanceListData::FPackedInstanceListData() = default;
FPCGMeshSpawnerContextBase::FPackedInstanceListData::~FPackedInstanceListData() = default;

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
	WeightedMeshInstances.Reset();
	CategoryEntryToInstancesAndWeights.Reset();
	CategoryDefaultValueKey = PCGDefaultValueKey;
	bHasCategoryDefaultValueKey = false;
	PointAnimationValues.Reset();
	bAnimSelectionExtracted = false;
	AttributeOverridePartition.Reset();
	OverriddenDescriptors.Reset();
}
