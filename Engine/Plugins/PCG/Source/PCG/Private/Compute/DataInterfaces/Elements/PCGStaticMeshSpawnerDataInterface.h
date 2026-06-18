// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Compute/DataInterfaces/Elements/PCGMeshSpawnerDataInterfaceBase.h"
#include "Compute/PrimitiveFactories/PCGPrimitiveFactoryPISMC.h"

#include "Components/PCGProceduralISMComponentDescriptor.h"
#include "InstanceDataPackers/PCGInstanceDataPackerBase.h"

#include "PCGStaticMeshSpawnerDataInterface.generated.h"

struct FPCGContext;

/** Data Interface to marshal Static Mesh Spawner settings to the GPU. */
UCLASS(ClassGroup = (Procedural))
class UPCGStaticMeshSpawnerDataInterface : public UPCGMeshSpawnerDataInterfaceBase
{
	GENERATED_BODY()

public:
	//~ Begin UComputeDataInterface Interface
	TCHAR const* GetClassName() const override { return TEXT("PCGStaticMeshSpawner"); }
	UComputeDataProvider* CreateDataProvider() const override;
	//~ End UComputeDataInterface Interface
};

UCLASS()
class UPCGStaticMeshSpawnerDataProvider : public UPCGMeshSpawnerDataProviderBase
{
	GENERATED_BODY()

public:
	//~ Begin UComputeDataProvider Interface
	virtual void Initialize(const UComputeDataInterface* InDataInterface, UObject* InBinding, uint64 InInputMask, uint64 InOutputMask) override;
	virtual bool PerformPreExecuteReadbacks_GameThread(UPCGDataBinding* InBinding) override;
	virtual bool PrepareForExecute_GameThread(UPCGDataBinding* InBinding) override;
	virtual void Reset() override;
	//~ End UComputeDataProvider Interface

	void CreatePrimitiveDescriptors(FPCGContext* InContext, UPCGDataBinding* InBinding);

	/** Setup primitives. Returns true if at least one component was set up. */
	virtual bool SetupPrimitives(FPCGContext* InContext, UPCGDataBinding* InBinding);

protected:
	virtual bool ReadbackMeshSelectionData(UPCGDataBinding* InBinding);
	virtual bool ReadbackPrimitiveData(UPCGDataBinding* InBinding);
	virtual bool ReadbackCullingCellMinMaxPositionData(UPCGDataBinding* InBinding);

	/** Expands WorldBounds of each primitive by its mesh's local extents from the pivot.
	 *  Called before SetupPrimitives in weighted mode, which does not run analysis and has not expanded the primitive bounds. */
	void ExpandPrimitiveBoundsByMeshBounds();

public:
	bool bSpawningByAttribute = false;
	bool bSpawningByPrimitiveData = false;

	/** Ranges of instances for each primitive. */
	TMap</*Primitive Id*/int32, TArray<FPCGInstanceRange>> PrimitiveIdToInstanceRanges;

	TMap</*Primitive Id*/int32, FBox> PrimitiveIdToWorldBounds;

	/** Per-range world bounds. Outer key is primitive ID; inner array is aligned 1:1 with the matching PrimitiveIdToInstanceRanges entry. */
	TMap</*Primitive Id*/int32, TArray<FBox>> PrimitiveIdToCullingCellWorldBounds;

	int32 CullingCellMinMaxPositionDataIndex = INDEX_NONE;

	TArray<FPCGPrimitiveInfo> PrimitiveInfos;

	FPCGPackedCustomData CustomPrimitiveData;
};
