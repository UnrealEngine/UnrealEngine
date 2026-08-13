// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "PCGManagedResource.h"
#include "Elements/PCGMeshSpawnerContextBase.h"
#include "MeshSelectors/PCGMeshSelectorBase.h"
#include "InstanceDataPackers/PCGInstanceDataPackerBase.h"

#include "PCGStaticMeshSpawnerContext.generated.h"

class AActor;
class UPCGSpatialData;

USTRUCT(BlueprintType)
struct FPCGStaticMeshSpawnerContext : public FPCGMeshSpawnerContextBase
{
	GENERATED_BODY()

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
};
