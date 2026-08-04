// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "PCGManagedResource.h"
#include "Elements/PCGMeshSpawnerContextBase.h"
#include "MeshSelectors/PCGMeshSelectorBase.h"
#include "InstanceDataPackers/PCGInstanceDataPackerBase.h"

#include "PCGStaticMeshSpawnerContext.generated.h"

#define UE_API PCG_API

class AActor;
class UPCGSpatialData;

struct FPCGInstancesAndWeights
{
	TArray<TArray<FPCGMeshInstanceList>> MeshInstances;
	TArray<int> CumulativeWeights;
};

USTRUCT(BlueprintType)
struct FPCGStaticMeshSpawnerContext : public FPCGMeshSpawnerContextBase
{
	GENERATED_BODY()

	struct FPackedInstanceListData
	{
		UE_API FPackedInstanceListData();
		UE_API ~FPackedInstanceListData();
		AActor* TargetActor = nullptr;
		const UPCGSpatialData* SpatialData = nullptr;
		TArray<FPCGMeshInstanceList> MeshInstances;
		TArray<FPCGPackedCustomData> PackedCustomData;
		FPCGCrc DataCrc;
		bool bSkippedDueToReuse = false;
	};

	TArray<FPackedInstanceListData> MeshInstancesData;

	// Used in weighted selector
	TArray<TArray<FPCGMeshInstanceList>> WeightedMeshInstances;

	// Used in the weighted by category selector
	TMap<PCGMetadataValueKey, FPCGInstancesAndWeights> CategoryEntryToInstancesAndWeights;

	// Used for mesh property overrides
	TArray<FPCGSoftISMComponentDescriptor> OverriddenDescriptors;

	// Keeping track of all touched resources to allow for correct cleanup on abort
	TSet<TWeakObjectPtr<UPCGManagedISMComponent>> TouchedResources;
	
	// struct use to maintain the used resources and if those resources have been merged with another spawner
	struct FResourceReuseInfo
	{
		bool bMergedResources = false;
		TSet<TWeakObjectPtr<UPCGManagedISMComponent>> Resources;
	};
	
	// information about all the resources used by this spawner for this execution
	FResourceReuseInfo UsedResources;

	// information about all the resources used per input (data crc) by this spawner for this execution
	TMap<uint32, FResourceReuseInfo> DataCrcToUsedResources;

	PCG_API virtual void ResetInputIterationData() override;
};

#undef UE_API
