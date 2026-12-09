// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Elements/PCGMeshSpawnerContextBase.h"
#include "InstanceDataPackers/PCGInstanceDataPackerBase.h"
#include "MeshSelectors/PCGMeshSelectorBase.h"
#include "PCGCommon.h"
#include "UObject/StrongObjectPtrTemplates.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(PCGMeshSpawnerContextBase)

FPCGMeshSpawnerContextBase::FPackedInstanceListData::FPackedInstanceListData() = default;
FPCGMeshSpawnerContextBase::FPackedInstanceListData::~FPackedInstanceListData() = default;

void FPCGMeshSpawnerContextBase::ResetInputIterationData()
{
	bCurrentInputSetup = false;
	bSelectionDone = false;
	bAnimSelectionExtracted = false;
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
	AttributeOverridePartition.Reset();
	OverriddenDescriptors.Reset();
}
