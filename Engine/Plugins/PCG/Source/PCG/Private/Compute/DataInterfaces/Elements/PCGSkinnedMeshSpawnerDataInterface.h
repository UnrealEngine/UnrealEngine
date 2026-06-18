// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Compute/DataInterfaces/Elements/PCGMeshSpawnerDataInterfaceBase.h"

#include "MeshSelectors/PCGSkinnedMeshDescriptor.h"

#include "PCGSkinnedMeshSpawnerDataInterface.generated.h"

struct FPCGContext;

/** Data Interface to marshal Instanced Skinned Mesh Spawner settings to the GPU. */
UCLASS(ClassGroup = (Procedural))
class UPCGSkinnedMeshSpawnerDataInterface : public UPCGMeshSpawnerDataInterfaceBase
{
	GENERATED_BODY()

public:
	//~ Begin UComputeDataInterface Interface
	TCHAR const* GetClassName() const override { return TEXT("PCGSkinnedMeshSpawner"); }
	UComputeDataProvider* CreateDataProvider() const override;
	//~ End UComputeDataInterface Interface
};

UCLASS()
class UPCGSkinnedMeshSpawnerDataProvider : public UPCGMeshSpawnerDataProviderBase
{
	GENERATED_BODY()

public:
	//~ Begin UComputeDataProvider Interface
	virtual bool PerformPreExecuteReadbacks_GameThread(UPCGDataBinding* InBinding) override;
	virtual bool PrepareForExecute_GameThread(UPCGDataBinding* InBinding) override;
	virtual void Reset() override;
	//~ End UComputeDataProvider Interface

	void CreatePrimitiveDescriptors(FPCGContext* InContext, UPCGDataBinding* InBinding);

	/** Setup instanced skinned mesh components. Returns true if at least one component was set up. */
	virtual bool SetupPrimitives(FPCGContext* InContext, UPCGDataBinding* InBinding);

public:
	/** The number of instances per string key value, used for by-attribute spawning. */
	TMap<int32, uint32> StringKeyToInstanceCount;

	TArray<FPCGSoftSkinnedMeshComponentDescriptor> PrimitiveDescriptors;
};
