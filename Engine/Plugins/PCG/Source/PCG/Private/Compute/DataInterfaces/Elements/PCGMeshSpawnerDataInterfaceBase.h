// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Compute/DataInterfaces/PCGComputeDataInterface.h"
#include "Compute/PCGDataDescription.h"
#include "ComputeFramework/ComputeDataProvider.h"

#include "PCGMeshSpawnerDataInterfaceBase.generated.h"

class FPCGMeshSpawnerDataInterfaceParameters;
class UPCGDataBinding;
struct FPCGAttributePropertyInputSelector;
struct FPCGContext;
struct FPCGDataCollectionDesc;
struct FStreamableHandle;

/** Base data interface for marshalling mesh spawner settings to the GPU. */
UCLASS(Abstract, ClassGroup = (Procedural))
class UPCGMeshSpawnerDataInterfaceBase : public UPCGComputeDataInterface
{
	GENERATED_BODY()

public:
	//~ Begin UComputeDataInterface Interface
	void GetSupportedInputs(TArray<FShaderFunctionDefinition>& OutFunctions) const override;
	void GetShaderParameters(TCHAR const* UID, FShaderParametersMetadataBuilder& InOutBuilder, FShaderParametersMetadataAllocations& InOutAllocations) const override;
	void GetShaderHash(FString& InOutKey) const override;
	void GetHLSL(FString& OutHLSL, FString const& InDataInterfaceName) const override;
	//~ End UComputeDataInterface Interface

	static constexpr uint32 MAX_ATTRIBUTES = 64;
};

UCLASS(Abstract)
class UPCGMeshSpawnerDataProviderBase : public UPCGComputeDataProvider
{
	GENERATED_BODY()

public:
	//~ Begin UComputeDataProvider Interface
	FComputeDataProviderRenderProxy* GetRenderProxy() override;
	virtual void Reset() override;
	//~ End UComputeDataProvider Interface

protected:
	/**
	 * Scans the input data descriptions for a named attribute of one of the accepted types and returns its id, or
	 * INDEX_NONE when no input data carries it. bOutAnyPointsPresent distinguishes "not found" from "nothing to
	 * search", which callers whose attribute is mandatory need in order to decide whether to report an error.
	 */
	int32 ResolveAttributeId(UPCGDataBinding* InBinding, FName InAttributeName, TConstArrayView<EPCGKernelAttributeType> InAcceptedTypes, bool& bOutAnyPointsPresent) const;

	/**
	 * Scans the input data descriptions for the selector attribute with an accepted type and writes the result to SelectorAttributeId.
	 * Emits a validation error if the attribute was not found while input points are present, in which case
	 * SelectorAttributeId remains INDEX_NONE.
	 */
	void ResolveSelectorAttributeId(FPCGContext* InContext, UPCGDataBinding* InBinding, FName InSelectorName, TConstArrayView<EPCGKernelAttributeType> InAcceptedTypes);

	/** Validates the instance packer attribute selectors and computes the custom float packing (CustomFloatCount and AttributeIdOffsetStrides). */
	void ValidateAndComputeCustomFloatPacking(FPCGContext* InContext, const TSharedPtr<const FPCGDataCollectionDesc>& InInputDataDesc, TConstArrayView<FPCGAttributePropertyInputSelector> InAttributeSelectors);

public:
	/** Attributes to use for writing per-instance custom floats. */
	TArray<FUintVector4> AttributeIdOffsetStrides;

	/** Array of primitive IDs used by the spawner kernel to look up a spawned primitive index from a selector attribute value.
	* When using direct by-attribute selection, each primitive ID is the string key value of the mesh path, otherwise it is an
	* index into a primitive data table.
	*/
	TArray<int32> PrimitiveIds;

	/** Mesh path string keys of each primitive. */
	TArray<int32> PrimitiveStringKeys;

	/** Animation sequences available to each primitive, which the kernel wraps the per-instance sequence index into. Zero for primitives that do not animate. */
	TArray<uint32> PrimitiveAnimationSequenceCounts;

	TArray<FBox> PrimitiveMeshBounds;

	TArray<float> PrimitiveSelectionCDF;

	/** Attribute Id for mesh selector. */
	int32 SelectorAttributeId = INDEX_NONE;

	/** Output attribute Id for the output selected mesh. */
	int32 SelectedMeshAttributeId = INDEX_NONE;

	/** Attribute Id holding each instance's animation sequence index. INDEX_NONE when the spawner has no sequence attribute or it is absent from the input. */
	int32 SequenceIndexAttributeId = INDEX_NONE;

	int32 AnalysisDataIndex = INDEX_NONE;
	int32 PrimitiveDataIndex = INDEX_NONE;

	bool bPrimitiveDescriptorsCreated = false;

	uint32 CustomFloatCount = 0;

	bool bRegisteredPrimitives = false;

	/** Whether all mesh assets requested for load have finished loading. */
	bool bMeshAssetsLoaded = false;

	bool bPrimitivesSetUp = false;

	/** Number of primitives created during primitive setup. */
	int32 NumPrimitivesSetup = 0;

	/** Keeps loaded objects alive. */
	TSharedPtr<FStreamableHandle> LoadHandle;

	FIntVector NumCullingCells = FIntVector(1, 1, 1);
	int32 NumCullingCellsTotal = 1;
	float CullingCellExtent = 0.0f;

	FVector3f BoundsMin = FVector3f::ZeroVector;

	/** Slot count of the sparse culling cell hash table (from the analysis readback), 0 when using the dense cell grid. */
	int32 CellHashTableSize = 0;
};

class FPCGMeshSpawnerDataProviderProxy : public FComputeDataProviderRenderProxy
{
public:
	struct FParams
	{
		TArray<FUintVector4> AttributeIdOffsetStrides;
		TArray<float> SelectionCDF;
		int32 SelectorAttributeId = INDEX_NONE;
		int32 SelectedMeshAttributeId = INDEX_NONE;
		int32 SequenceIndexAttributeId = INDEX_NONE;
		TArray<int32> PrimitiveIds;
		TArray<int32> PrimitiveStringKeys;
		TArray<uint32> PrimitiveAnimationSequenceCounts;
		TArray<FBox> PrimitiveMeshBounds;
		FIntVector NumCullingCells = FIntVector(1, 1, 1);
		int32 NumCullingCellsTotal = 1;
		FVector3f BoundsMin = FVector3f::ZeroVector;
		float CullingCellExtent = 0.0f;
	};

	explicit FPCGMeshSpawnerDataProviderProxy(FParams&& InParams);

	//~ Begin FComputeDataProviderRenderProxy Interface
	bool IsValid(FValidationData const& InValidationData) const override;
	void AllocateResources(FRDGBuilder& GraphBuilder, FAllocationData const& InAllocationData) override;
	void GatherDispatchData(FDispatchData const& InDispatchData) override;
	//~ End FComputeDataProviderRenderProxy Interface

protected:
	using FParameters = FPCGMeshSpawnerDataInterfaceParameters;

	TArray<FUintVector4> AttributeIdOffsetStrides;
	TArray<float> SelectionCDF;

	int32 SelectorAttributeId = INDEX_NONE;
	int32 SelectedMeshAttributeId = INDEX_NONE;
	int32 SequenceIndexAttributeId = INDEX_NONE;

	TArray<int32> PrimitiveIds;
	FRDGBufferSRVRef PrimitiveIdsBufferSRV = nullptr;

	TArray<int32> PrimitiveStringKeys;
	FRDGBufferSRVRef PrimitiveStringKeysBufferSRV = nullptr;

	TArray<uint32> PrimitiveAnimationSequenceCounts;
	FRDGBufferSRVRef PrimitiveAnimationSequenceCountsBufferSRV = nullptr;

	TArray<FVector4f> PrimitiveMeshBoundsMin;
	FRDGBufferSRVRef PrimitiveMeshBoundsMinBufferSRV = nullptr;

	TArray<FVector4f> PrimitiveMeshBoundsMax;
	FRDGBufferSRVRef PrimitiveMeshBoundsMaxBufferSRV = nullptr;

	FIntVector NumCullingCells = FIntVector(1, 1, 1);
	int32 NumCullingCellsTotal = 1;
	float CullingCellExtent = 0.0f;
	FVector3f BoundsMin = FVector3f::ZeroVector;
};
