// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "PCGContext.h"
#include "Async/PCGAsyncLoadingContext.h"
#include "MeshSelectors/PCGMeshMaterialOverrideHelper.h"
#include "Metadata/PCGMetadataCommon.h"

#include "PCGMeshSpawnerContextBase.generated.h"

class UObject;
class UPCGBasePointData;

/** Shared base context for mesh spawners. */
USTRUCT(BlueprintType)
struct FPCGMeshSpawnerContextBase : public FPCGContext
#if CPP
	, public IPCGAsyncLoadingContext
#endif
{
	GENERATED_BODY()

public:
	PCG_API virtual void ResetInputIterationData();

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

	// Used for mesh property overrides.
	TArray<TArray<int32>> AttributeOverridePartition;
};
