// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "PCGContext.h"
#include "PCGCrc.h"
#include "PCGManagedResource.h"
#include "Async/PCGAsyncLoadingContext.h"
#include "InstanceDataPackers/PCGInstanceDataPackerBase.h"
#include "MeshSelectors/PCGMeshDescriptorWrapper.h"
#include "MeshSelectors/PCGMeshMaterialOverrideHelper.h"
#include "MeshSelectors/PCGMeshSelectorBase.h"
#include "Metadata/PCGMetadataCommon.h"
#include "StructUtils/InstancedStruct.h"

#include "PCGMeshSpawnerContextBase.generated.h"

class AActor;
class UObject;
class UPCGBasePointData;
class UPCGManagedInstancedMeshComponent;
class UPCGSpatialData;

struct FPCGInstancesAndWeights
{
	TArray<TArray<FPCGMeshInstanceList>> MeshInstances;
	TArray<int> CumulativeWeights;
};

/** Shared base context for mesh spawners. */
USTRUCT(BlueprintType)
struct FPCGMeshSpawnerContextBase : public FPCGContext
#if CPP
	, public IPCGAsyncLoadingContext
#endif
{
	GENERATED_BODY()

public:
	/** Instance lists and their packed custom data for one input. */
	struct FPackedInstanceListData
	{
		PCG_API FPackedInstanceListData();
		PCG_API ~FPackedInstanceListData();

		AActor* TargetActor = nullptr;

		/** Entity the instances go under when the element generates entities rather than components on TargetActor. */
		TWeakObjectPtr<UObject> TargetEntity;

		const UPCGSpatialData* SpatialData = nullptr;
		TArray<FPCGMeshInstanceList> MeshInstances;
		TArray<FPCGPackedCustomData> PackedCustomData;
		FPCGCrc DataCrc;
		bool bSkippedDueToReuse = false;
	};

	TArray<FPackedInstanceListData> MeshInstancesData;

	/** Resources are reusable only when the entire group belongs to this execution or input. */
	struct FResourceReuseInfo
	{
		bool bMergedResources = false;
		TSet<TWeakObjectPtr<UPCGManagedInstancedMeshComponent>> Resources;
	};

	FResourceReuseInfo UsedResources;
	TMap<uint32, FResourceReuseInfo> DataCrcToUsedResources;

	/** Partially populated resources must be released if execution is aborted. */
	TSet<TWeakObjectPtr<UPCGManagedInstancedMeshComponent>> TouchedResources;

public:
	PCG_API void ResetInputIterationData();

public:
	// Index of input in the context (for selection)
	int32 CurrentInputIndex = 0;
	// Index of MeshInstances/PackedCustomData in last MeshInstancesData element
	int32 CurrentDataIndex = 0;

	// Whole-execution variables
	bool bReuseCheckDone = false;
	bool bSkippedDueToReuse = false; // fully skipped

	// Per-input context variables
	bool bCurrentInputSetup = false;
	bool bSelectionDone = false;
	bool bAnimSelectionExtracted = false;
	bool bPartitionDone = false;
	bool bCurrentDataSkippedDueToReuse = false;

	const UPCGBasePointData* CurrentPointData = nullptr;
	UPCGBasePointData* CurrentOutputPointData = nullptr;
	FPCGMeshMaterialOverrideHelper MaterialOverrideHelper;
	int32 CurrentPointIndex = 0;
	int32 CurrentWriteIndex = 0;

	// Used in all selectors if we have to change the out points bounds by the mesh bounds. Will be empty otherwise.
	// We need to keep all point indices that will spawn this mesh, in all output point data.
	TMap<TSoftObjectPtr<UObject> /*Mesh*/, TMap<UPCGBasePointData*, TArray<int32>>> MeshToOutPoints;
	TMap<TSoftObjectPtr<UObject> /*Mesh*/, PCGMetadataValueKey> MeshToValueKey;

	// Used in the weighted selectors
	TArray<int32> CumulativeWeights;
	TArray<TArray<FPCGMeshInstanceList>> WeightedMeshInstances;
	TMap<PCGMetadataValueKey, FPCGInstancesAndWeights> CategoryEntryToInstancesAndWeights;
	PCGMetadataValueKey CategoryDefaultValueKey = PCGDefaultValueKey;
	bool bHasCategoryDefaultValueKey = false;

	// Used for mesh property overrides.
	TArray<TArray<int32>> AttributeOverridePartition;

	// One descriptor per overridden attribute partition.
	TArray<TInstancedStruct<FPCGMeshDescriptorWrapperBase>> OverriddenDescriptors;
};
