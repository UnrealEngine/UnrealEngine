// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "PCGManagedResource.h"
#include "Elements/PCGMeshSpawnerContextBase.h"
#include "MeshSelectors/PCGSkinnedMeshSelector.h"
#include "InstanceDataPackers/PCGSkinnedMeshInstanceDataPackerBase.h"

class AActor;
class UPCGBasePointData;
class UPCGSpatialData;

struct FPCGSkinnedMeshSpawnerContext : public FPCGMeshSpawnerContextBase
{
	struct FPackedInstanceListData
	{
		FPackedInstanceListData();
		~FPackedInstanceListData();
		AActor* TargetActor = nullptr;
		const UPCGSpatialData* SpatialData = nullptr;
		TArray<FPCGSkinnedMeshInstanceList> MeshInstances;
		TArray<FPCGSkinnedMeshPackedCustomData> PackedCustomData;
	};

	TArray<FPackedInstanceListData> MeshInstancesData;

	// Used for mesh property overrides
	TArray<FPCGSoftSkinnedMeshComponentDescriptor> OverriddenDescriptors;

	// Keeping track of all touched resources to allow for correct cleanup on abort
	TArray<TWeakObjectPtr<UPCGManagedISKMComponent>> TouchedResources;

	TArray<int32> PointAnimationValues;
	bool bAnimSelectionExtracted = false;

	// struct use to maintain the used resources and if those resources have been merged with another spawner
	struct FResourceReuseInfo
	{
		bool bMergedResources = false;
		TSet<TWeakObjectPtr<UPCGManagedISKMComponent>> Resources;
	};

	// information about all the resources used by this spawner for this execution
	FResourceReuseInfo UsedResources;

	virtual void ResetInputIterationData() override;
};