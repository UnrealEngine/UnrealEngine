// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Compute/BuiltInKernels/PCGAttributeAnalysisKernelBase.h"

#include "PCGMeshSpawnerAnalysisKernel.generated.h"

namespace PCGMeshSpawnerAnalysisConstants
{
	const FName CullingCellMinMaxPositionsPinLabel = TEXT("CullingCellMinMaxPositions");

	/** Hash table of occupied (value, cell) slots when cells are hashed (1 element placeholder when dense). */
	const FName CellHashTablePinLabel = TEXT("CellHashTable");

	/** Number of uint32 entries per-(primitive, culling cell) in the CullingCellMinMaxPositions buffer: 3 inv-min position, 3 max position, complemented min scale, max scale. */
	constexpr int32 PositionStride = 8;

	/** Attribute holding the linear spatial cell id per hash slot. Present only when cells are hashed. */
	const FName CellIdAttributeName = TEXT("CellId");

	/** Uints per counter slot in the raw output buffer when cells are hashed: (value key, cell id, count). Dense slots are (value key, count) pairs. */
	constexpr int32 HashedCounterStride = 3;
}

struct FPCGCullingCellStorage;

/**
* Dedicated analysis kernel for the mesh spawners: counts unique attribute values like the generic analysis kernel,
* plus produces a per-(primitive, culling cell) min/max position buffer used by the spawner's culling pipeline.
*/
UCLASS()
class UPCGMeshSpawnerAnalysisKernel : public UPCGAttributeAnalysisKernelBase
{
	GENERATED_BODY()

public:
	FName GetMeshAttributeName() const { return MeshAttributeName; }
	/** Attribute name in the primitive table that holds the mesh path. Only set when spawning by primitive data. */
	void SetMeshAttributeName(FName InMeshAttributeName) { MeshAttributeName = InMeshAttributeName; }

	int32 GetCullingCellExtent() const { return CullingCellExtent; }
	void SetCullingCellExtent(int32 InCullingCellExtent) { CullingCellExtent = InCullingCellExtent; }

	//~ Begin UPCGComputeKernel Interface
	virtual TSharedPtr<const FPCGDataCollectionDesc> ComputeOutputBindingDataDesc(FName InOutputPinLabel, UPCGDataBinding* InBinding) const override;
	virtual bool DoesOutputPinRequireZeroInitialization(FName InOutputPinLabel) const override;
	virtual void GetOutputPins(TArray<FPCGPinPropertiesGPU>& OutPins) const override;
#if WITH_EDITOR
	virtual const TCHAR* GetSourceFilePath() const override { return TEXT("/Plugin/PCG/Private/BuiltInKernels/PCGMeshSpawnerAnalysis.usf"); }
	virtual FString GetEntryPoint() const override { return TEXT("PCGMeshSpawnerAnalysisCS"); }
	virtual void CreateAdditionalInputDataInterfaces(FPCGGPUCompilationContext& InOutContext, UObject* InObjectOuter, TArray<TObjectPtr<UComputeDataInterface>>& OutDataInterfaces) const override;
	virtual UPCGComputeDataInterface* CreateOutputPinDataInterface(const PCGComputeHelpers::FCreateDataInterfaceParams& InParams) const override;
#endif
	virtual void GetKernelAttributeKeys(TArray<FPCGKernelAttributeKey>& OutKeys) const override;
	//~ End UPCGComputeKernel Interface

	//~ Begin UPCGAttributeAnalysisKernelBase Interface
	virtual int32 ComputeNumCountersRequired(UPCGDataBinding* InBinding, TSharedPtr<const FPCGDataCollectionDesc> InInputDesc) const override;
	//~ End UPCGAttributeAnalysisKernelBase Interface

	/** Computes (or fetches the cached) culling cell storage decision for this spawner. */
	FPCGCullingCellStorage GetCullingCellStorage(UPCGDataBinding* InBinding, TSharedPtr<const FPCGDataCollectionDesc> InInputDesc) const;

protected:
	/** Attribute name in the primitive table that holds the mesh path. Only set when spawning by primitive data. */
	UPROPERTY()
	FName MeshAttributeName;

	/** Extent of a culling cell in cm. */
	UPROPERTY()
	int32 CullingCellExtent = 0;
};
