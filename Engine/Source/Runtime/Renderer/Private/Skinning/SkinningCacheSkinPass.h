// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "RenderGraphDefinitions.h"
#include "RHIResources.h"
#include "SceneRenderingAllocator.h"
#include "SkinningCacheDefinitions.h"
#include "SkinningDefinitions.h"

class FRDGBuilder;
class FSkeletalMeshLODRenderData;
struct FSkinWeightVertexBufferInfo;

namespace UE::SkinningCache
{
	constexpr uint32 SkinThreadGroupSize = SKINNING_CACHE_THREAD_GROUP_SIZE;

	/** The most threads a dispatch can run along X with this group size. */
	uint32 GetMaxDispatchThreads(uint32 ThreadGroupSize);

	struct FLODSource
	{
		FShaderResourceViewRHIRef Positions;
		FShaderResourceViewRHIRef Tangents;
		FShaderResourceViewRHIRef Weights;
		FShaderResourceViewRHIRef WeightLookup;
		FShaderResourceViewRHIRef ClothMapping;
		uint32 NumVertices = 0;
		uint32 NumPoseBytes = 0;
		uint32 WeightStride = 0;
		uint32 MaxInfluences = 0;
		uint32 WeightIndexSize = 0;
		uint32 WeightSize = 0;
		bool bHasVariableInfluences = false;
		bool bHasHighPrecisionTangents = false;

		/** False while the LOD's buffers are not initialized. */
		bool Init(FRHICommandListBase& RHICmdList, const FSkeletalMeshLODRenderData& LODData, const FSkinWeightVertexBufferInfo& SkinWeights);
	};

	struct FSkinSpan
	{
		uint32 FirstVertex = 0;
		uint32 NumVertices = 0;
		uint32 BoneOffset = 0;
	};

	enum class EBoneTransformBuffer : uint8
	{
		Scene,
		Gathered,
	};

	struct FSlotWriteDispatch
	{
		FLODSource Source;
		uint32 FirstSlotWrite = 0;
		uint32 NumSlotWrites = 0;
		uint32 FirstSkinSpan = 0;
		uint32 NumSkinSpans = 0;
		EBoneTransformBuffer BoneTransformBuffer = EBoneTransformBuffer::Scene;
		bool bHasPreviousPositions = false;
	};

	struct FSceneInputs
	{
		FRDGBufferSRVRef Headers = nullptr;
		FRDGBufferSRVRef BoneTransforms = nullptr;
	};

	/** Returns the slot write buffer. */
	FRDGBufferRef AddSkinPass(
		FRDGBuilder& GraphBuilder,
		ERDGPassFlags PassFlags,
		const FSceneInputs& SceneInputs,
		const TArray<FSlotWriteDispatch, SceneRenderingAllocator>& SlotWriteDispatches,
		const TArray<FSkinSpan, SceneRenderingAllocator>& SkinSpans,
		const TArray<uint32, SceneRenderingAllocator>& SlotWrites,
		const TArray<UE::HLSL::FClothSectionHeader, SceneRenderingAllocator>& ClothSections,
		const TArray<FCompressedBoneTransform, SceneRenderingAllocator>& GatheredBoneTransforms,
		FRDGBufferRef DeformationInputs,
		FRDGBufferRef Output,
		FRDGBufferRef DynamicMeshBounds);
}
