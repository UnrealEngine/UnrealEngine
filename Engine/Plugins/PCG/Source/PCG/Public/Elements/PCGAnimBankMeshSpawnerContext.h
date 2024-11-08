// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "PCGContext.h"
#include "PCGManagedResource.h"
#include "Async/PCGAsyncLoadingContext.h"
#include "MeshSelectors/PCGAnimBankMeshSelectorBase.h"
#include "InstanceDataPackers/PCGAnimBankMeshInstanceDataPackerBase.h"

class AActor;
class UPCGSpatialData;

struct FPCGAnimBankMeshInstancesAndWeights
{
	TArray<TArray<FPCGAnimBankMeshInstanceList>> MeshInstances;
	TArray<int> CumulativeWeights;
};

struct FPCGAnimBankMeshSpawnerContext : public FPCGContext, public IPCGAsyncLoadingContext
{
	struct FPackedInstanceListData
	{
		FPackedInstanceListData();
		~FPackedInstanceListData();
		AActor* TargetActor = nullptr;
		const UPCGSpatialData* SpatialData = nullptr;
		TArray<FPCGAnimBankMeshInstanceList> MeshInstances;
		TArray<FPCGAnimBankMeshPackedCustomData> PackedCustomData;
	};

	TArray<FPackedInstanceListData> MeshInstancesData;
	// Index of input in the context (for selection)
	int32 CurrentInputIndex = 0;
	// Index of MeshInstances/PackedCustomData in last MeshInstancesData element
	int32 CurrentDataIndex = 0;

	// Whole-execution variables
	bool bReuseCheckDone = false;
	bool bSkippedDueToReuse = false;

	// Per-input context variables
	bool bCurrentInputSetup = false;
	bool bSelectionDone = false;
	bool bPartitionDone = false;

	const UPCGPointData* CurrentPointData = nullptr;
	UPCGPointData* CurrentOutputPointData = nullptr;
	FPCGMeshMaterialOverrideHelper MaterialOverrideHelper;
	int32 CurrentPointIndex = 0;

	// Used in all selectors if we have to change the out points bounds by the mesh bounds. Will be empty otherwise.
	// We need to keep all point indices that will spawn this mesh, in all output point data.
	TMap<TSoftObjectPtr<USkinnedAsset>, TMap<UPCGPointData*, TArray<int32>>> MeshToOutPoints;

	// Used in weighted selector
	TArray<TArray<FPCGAnimBankMeshInstanceList>> WeightedMeshInstances;
	//TMap<FSoftAnimBankItem, PCGMetadataValueKey> MeshToValueKey;
	TMap<TSoftObjectPtr<USkinnedAsset>, PCGMetadataValueKey> MeshToValueKey;
	TArray<int> CumulativeWeights;

	// Used in the weighted by category selector
	TMap<PCGMetadataValueKey, FPCGAnimBankMeshInstancesAndWeights> CategoryEntryToInstancesAndWeights;

	// Used for mesh property overrides
	TArray<TArray<int32>> AttributeOverridePartition;
	TArray<FPCGSoftAnimBankMeshComponentDescriptor> OverriddenDescriptors;

	// Keeping track of all touched resources to allow for correct cleanup on abort
	TArray<TWeakObjectPtr<UPCGManagedAnimBankMeshComponent>> TouchedResources;

	void ResetInputIterationData();
};