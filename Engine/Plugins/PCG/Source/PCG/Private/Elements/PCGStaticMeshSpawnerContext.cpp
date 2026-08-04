// Copyright Epic Games, Inc. All Rights Reserved.

#include "Elements/PCGStaticMeshSpawnerContext.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(PCGStaticMeshSpawnerContext)

void FPCGStaticMeshSpawnerContext::ResetInputIterationData()
{
	FPCGMeshSpawnerContextBase::ResetInputIterationData();

	WeightedMeshInstances.Reset();
	CategoryEntryToInstancesAndWeights.Reset();
	OverriddenDescriptors.Reset();
}
