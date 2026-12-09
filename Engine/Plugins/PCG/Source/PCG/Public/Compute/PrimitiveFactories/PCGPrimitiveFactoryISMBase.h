// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Compute/PrimitiveFactories/IPCGRuntimePrimitiveFactory.h"

#include "Components/PCGProceduralISMComponentDescriptor.h"
#include "InstanceDataPackers/PCGInstanceDataPackerBase.h"
#include "MeshSelectors/PCGMeshDescriptorWrapper.h"

#include "InstanceDataSceneProxy.h"
#include "StructUtils/InstancedStruct.h"

class AActor;
struct FPCGContext;

struct FPCGInstanceRange
{
	FPCGInstanceRange(uint32 InNumInstances, int32 InCellID = 0, int32 InStorageSlot = INDEX_NONE)
		: NumInstances(InNumInstances)
		, CellID(InCellID)
		, StorageSlot(InStorageSlot)
	{
	}

	uint32 GetNumInstances() const { return NumInstances; }
	int32 GetCellID() const { return CellID; }
	int32 GetStorageSlot() const { return StorageSlot; }
	FVector2f GetMinMaxInstanceScale() const { return MinMaxInstanceScale; }
	PCG_API void SetMinMaxInstanceScale(FVector2f InMinMaxInstanceScale);

private:
	uint32 NumInstances = 0;

	/** Linear spatial culling cell id, used for renderer spatial hashes. */
	int32 CellID = 0;

	/** GPU storage slot for this (primitive, cell). Hash table slot when cells are hashed, otherwise INDEX_NONE. */
	int32 StorageSlot = INDEX_NONE;

	// Conservative absolute world-space axis scale range, padded for GPU Scene quantization.
	// Producers without analysis metadata retain the existing unit-scale assumption.
	FVector2f MinMaxInstanceScale = FVector2f(1.0f, 1.0f);
};

/** Mesh settings and instance allocation for a primitive created by a GPU mesh spawner. */
struct FPCGPrimitiveSpawnInfo
{
	/** Mesh and component settings for this primitive. */
	TInstancedStruct<FPCGMeshDescriptorWrapperBase> DescriptorWrapper;

	/** Instances the renderer allocates for this primitive in the GPU scene. */
	uint32 NumInstances = 0;

	/** Custom data floats written per instance. */
	uint32 NumCustomFloats = 0;

	/** World-space bounds covering every instance of this primitive. */
	FBox WorldBounds = FBox(ForceInit);

	TArray<FPCGInstanceRange> InstanceRanges;
	float CullingCellExtent = 0.0f;
	FIntVector NumCullingCells = FIntVector::ZeroValue;
	/** Per-range world-space bounds from GPU readback, aligned 1:1 with InstanceRanges (same index, same length). Empty if no readback data is available. */
	TArray<FBox> CullingCellWorldBounds;
	/** Row of this primitive in the packed custom primitive data (the primitive table row id). INDEX_NONE when no custom data applies. */
	int32 CustomPrimitiveDataIndex = INDEX_NONE;
};

struct UE_DEPRECATED(6.0, "Use FPCGPrimitiveSpawnInfo instead.") FPCGPrimitiveInfo
{
	FPCGProceduralISMComponentDescriptor Descriptor;
	TArray<FPCGInstanceRange> InstanceRanges;
	float CullingCellExtent = 0.0f;
	FIntVector NumCullingCells = FIntVector::ZeroValue;
	TArray<FBox> CullingCellWorldBounds;
	int32 CustomPrimitiveDataIndex = INDEX_NONE;
};

class IPCGPrimitiveFactoryISMBase : public IPCGRuntimePrimitiveFactory
{
public:
	struct FParameters
	{
PRAGMA_DISABLE_DEPRECATION_WARNINGS
		FParameters() = default;
		~FParameters() = default;
		FParameters(const FParameters&) = default;
		FParameters(FParameters&&) = default;
		FParameters& operator=(const FParameters&) = default;
		FParameters& operator=(FParameters&&) = default;
PRAGMA_ENABLE_DEPRECATION_WARNINGS

		TArray<FPCGPrimitiveSpawnInfo> PrimitiveSpawnInfos;

		FPCGPackedCustomData CustomPrimitiveData;
		
		AActor* TargetActor = nullptr; // Optional, unless creating actor primitive components.

PRAGMA_DISABLE_DEPRECATION_WARNINGS
		UE_DEPRECATED(6.0, "Use PrimitiveSpawnInfos instead.")
		TArray<FPCGPrimitiveInfo> PrimitiveInfos;
PRAGMA_ENABLE_DEPRECATION_WARNINGS
	};

	virtual void Initialize(FParameters&& InParameters) = 0;
	virtual bool Create(FPCGContext* InContext) = 0;
	virtual FBox GetMeshBounds(int32 InPrimitiveIndex) const = 0;

protected:
	/** Produces spatial hash info which is an implicit cell in space plus instance counts. Also updates primitive bounds to tightly wrap populated cells. */
	PCG_API void PopulateHashes(const FPCGPrimitiveSpawnInfo& InPrimitiveInfo, const FBox& InExecutionBounds, TArray<FInstanceSceneDataBuffers::FCompressedSpatialHashItem>& OutHashes, FBox& OutBounds) const;

	/** PopulateHashes, then shrink the primitive's world bounds to the cells that actually received instances. */
	PCG_API void PopulateHashesAndTightenBounds(FPCGPrimitiveSpawnInfo& InOutPrimitiveInfo, const FBox& InExecutionBounds, TArray<FInstanceSceneDataBuffers::FCompressedSpatialHashItem>& OutHashes) const;

PRAGMA_DISABLE_DEPRECATION_WARNINGS
	UE_DEPRECATED(6.0, "Use PopulateHashes with FPCGPrimitiveSpawnInfo instead.")
	virtual void PopulateHashes(const FPCGPrimitiveInfo& InPrimitiveInfo, const FBox& InExecutionBounds, TArray<FInstanceSceneDataBuffers::FCompressedSpatialHashItem>& OutHashes, FBox& OutBounds) const {}
PRAGMA_ENABLE_DEPRECATION_WARNINGS
};

namespace PCGPrimitiveFactoryHelpers
{
	TSharedPtr<IPCGPrimitiveFactoryISMBase> GetFastGeoPrimitiveFactory();

	// todo_pcg: Remove and integrate FastGeo component spawning directly into PCG once FastGeo exits experimental.
	namespace Private
	{
		UE_EXPERIMENTAL(5.7, "This API is internal and not intended to be used.")
		PCG_API void SetupFastGeoPrimitiveFactory(TFunction<TSharedPtr<IPCGPrimitiveFactoryISMBase>()>&& Getter);

		UE_EXPERIMENTAL(5.7, "This API is internal and not intended to be used.")
		PCG_API void ResetFastGeoPrimitiveFactory();
	}
}
