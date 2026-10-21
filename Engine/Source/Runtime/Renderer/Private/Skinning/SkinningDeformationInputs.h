// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "GPUSkinVertexFactory.h"
#include "RenderGraphDefinitions.h"
#include "SceneRenderingAllocator.h"
#include "Skinning/SkinningCacheSkinPass.h"
#include "Skinning/SkinningCacheStorage.h"
#include "SkinningSceneExtensionInterface.h"
#include "Tasks/Task.h"

class FMorphTargetVertexInfoBuffers;
class FRHIGPUBufferReadback;
class FSkeletalMeshObject;
class FSkeletalMeshRenderData;
struct FExternalMorphSet;

namespace UE::DeformationInputs
{
	struct FMeshObjectUpdate
	{
		const FSkeletalMeshObject* MeshObject = nullptr;
		int32 PrimitiveIndex = INDEX_NONE;
	};

	using FMeshObjectUpdates = TArray<FMeshObjectUpdate, FSceneRenderingArrayAllocator>;

	/** The morph scale for one accumulation: ints = round(delta * weight * Scale), floats = ints * InvScale. */
	struct FMorphScale
	{
		FVector4f Scale = FVector4f::One();
		FVector4f InvScale = FVector4f::One();
	};

	struct FMorphContribution
	{
		const FMorphTargetVertexInfoBuffers* MorphBuffers = nullptr;
		TConstArrayView<float> Weights;
		bool bIsActive = true;
	};

	FMorphScale ComputeMorphScale(TConstArrayView<FMorphContribution> Contributions);

	/** Morph deltas in floats from the start of the view; previous equals current without history. */
	struct FMorphDeltaOffsets
	{
		uint32 Current = SKINNING_CACHE_NO_MORPH_DELTAS;
		uint32 Previous = SKINNING_CACHE_NO_MORPH_DELTAS;
	};

	/** History of a double-buffered range: an update writes the other half unless the history restarts. */
	struct FRangeHistory
	{
		uint32 UpdatedFrameNumber = 0;
		uint32 LastUpdateFrameNumber = 0;
		uint8 CurrentHalf = 0;
		bool bHasPrevious = false;
		bool bHasContent = false;
	};

	/** Advances History for an update at FrameNumber; bWritesContent when the range gets new content this update. */
	void AdvanceRangeHistory(FRangeHistory& History, uint32 FrameNumber, bool bWritesContent);

	struct FFrameWork;
}

/**
 * Morph deltas (and cloth poses) of the skinned meshes the skinning scene extension owns the deformation inputs of. Both the inline vertex
 * factory and the skinning cache read them from one storage, two halves per range (current and previous).
 */
class FSkinningDeformationInputs
{
public:
	FSkinningDeformationInputs();
	~FSkinningDeformationInputs();

	static bool IsEnabled();

	void RemovePrimitive(int32 PrimitiveIndex);

	/** Reads the deformation inputs of Updates once Prerequisite completed; Updates must stay alive until the task completed. */
	void LaunchGather(FRDGBuilder& GraphBuilder, const UE::DeformationInputs::FMeshObjectUpdates& Updates, const UE::Tasks::FTask& Prerequisite);

	/** The gather launched in this graph; an empty task in other graphs. */
	static UE::Tasks::FTask GetGatherTask(FRDGBuilder& GraphBuilder);

	/**
	 * Grows the storage and adds the passes producing this graph's gathered ranges; afterwards the views stay readable outside the graph.
	 * Returns whether the views changed (every vertex factory reading them needs an update).
	 */
	bool AddPasses(FRDGBuilder& GraphBuilder);

	/** The morph deltas of the primitive's latest gathered LOD, without a view when it has none (once the gather task completed). */
	FGPUSkinSceneMorphDeltas GetMorphDeltas(int32 PrimitiveIndex) const;

	/** The deformation inputs of the primitive's latest gathered LOD for its vertex factories; OutClothPoses holds the cloth poses by section. */
	FGPUSkinSceneDeformationInputs GetVertexFactoryInputs(int32 PrimitiveIndex, TArray<FGPUSkinSceneClothPose>& OutClothPoses) const;

	/** The morph deltas of the primitive's LOD, SKINNING_CACHE_NO_MORPH_DELTAS without any. */
	UE::DeformationInputs::FMorphDeltaOffsets FindMorphDeltaOffsets(int32 PrimitiveIndex, int32 LODIndex) const;

	/** Appends the cloth sections of the primitive's LOD; returns them as a slot write word (first << 8 | count), 0 without cloth. */
	uint32 AppendClothSections(int32 PrimitiveIndex, int32 LODIndex, TArray<UE::HLSL::FClothSectionHeader>& OutSections) const;

	/** Null until the first AddPasses. */
	FRDGBufferRef RegisterStorage(FRDGBuilder& GraphBuilder) const
	{
		return Storage.Register(GraphBuilder);
	}

	uint64 GetUsedBytes() const
	{
		return Storage.GetUsedBytes();
	}

#if !UE_BUILD_SHIPPING
	/** Reads back the primitive's morph deltas after the next AddPasses; without a primitive (INDEX_NONE) OnReadback runs right away. */
	void RequestDeformationInputReadback(int32 PrimitiveIndex, bool bRayTracing, TFunction<void(UE::DeformationInputs::FReadback&&)>&& OnReadback);
#endif

private:
	struct FMorphDeltaRange
	{
		UE::SkinningCache::FBlock Block;
		UE::DeformationInputs::FRangeHistory History;
		uint32 NumHalfBytes = 0;
		uint32 NumVertices = 0;
		int32 LODIndex = INDEX_NONE;
	};

	struct FExternalMorphs
	{
		TSharedPtr<FExternalMorphSet> MorphSet;
		TArray<float> Weights;
		bool bIsActive = false;
	};

	struct FClothPoseRange
	{
		UE::SkinningCache::FBlock Block;
		UE::DeformationInputs::FRangeHistory History;
		FMatrix44f ClothToLocal = FMatrix44f::Identity;
		FMatrix44f PreviousClothToLocal = FMatrix44f::Identity;
		uint32 NumHalfBytes = 0;
		uint32 NumSimulatedVertices = 0;
		int32 ClothAssetIndex = INDEX_NONE;
		int32 SimulationLODIndex = INDEX_NONE;
	};

	struct FPrimitive
	{
		const FSkeletalMeshRenderData* RenderData = nullptr;
		TArray<float> MorphTargetWeights;
		TArray<FExternalMorphs, TInlineAllocator<2>> ExternalMorphs;
		FMorphDeltaRange RasterMorphDeltas;
		FMorphDeltaRange RayTracingMorphDeltas;
		TArray<FClothPoseRange, TInlineAllocator<1>> ClothPoses;
		/** By section of the drawn LOD: the cloth pose range it reads, or INDEX_NONE (skinned only). */
		TArray<int32, TInlineAllocator<4>> SectionClothPoses;
		FVector3f ClothWorldScale = FVector3f::OneVector;
		float ClothBlendWeight = 0.0f;
	};

	void Gather(FRHICommandListBase& RHICmdList, const UE::DeformationInputs::FMeshObjectUpdates& Updates, UE::DeformationInputs::FFrameWork& Work);
	void ReleaseRange(FMorphDeltaRange& Range);
	void ReleasePrimitive(TUniquePtr<FPrimitive>& Primitive);

	UE::SkinningCache::FTypedStorage Storage;
	UE::SkinningCache::FReleaseList Releases;
	TArray<TUniquePtr<FPrimitive>> Primitives;
	FRHIBuffer* ViewBuffer = nullptr;
	FShaderResourceViewRHIRef MorphDeltaView;
	FShaderResourceViewRHIRef ClothPoseView;
	uint64 ReportedUsedBytes = 0;
	uint64 ReportedCommittedBytes = 0;

#if !UE_BUILD_SHIPPING
	struct FReadbackRequest
	{
		TFunction<void(UE::DeformationInputs::FReadback&&)> OnReadback;
		int32 PrimitiveIndex = INDEX_NONE;
		bool bRayTracing = false;
	};

	struct FPendingReadback
	{
		TFunction<void(UE::DeformationInputs::FReadback&&)> OnReadback;
		TUniquePtr<FRHIGPUBufferReadback> Readback;
		UE::DeformationInputs::FReadback Result;
		uint32 NumFloats = 0;
		uint32 NumMorphVertices = 0;
	};

	void ReadBackInputs(FRDGBuilder& GraphBuilder, FRDGBufferRef StorageBuffer);
	void CompleteReadbacks();

	TArray<FReadbackRequest> ReadbackRequests;
	TArray<FPendingReadback> PendingReadbacks;
#endif
};
