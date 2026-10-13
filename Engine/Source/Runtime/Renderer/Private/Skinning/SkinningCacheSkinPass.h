// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "RenderGraphDefinitions.h"
#include "RHIResources.h"
#include "SkinningCacheDefinitions.h"

class FRDGBuilder;
class FSceneUniformParameters;
class FSkeletalMeshLODRenderData;

namespace UE::SkinningCache
{
	constexpr uint32 SkinThreadGroupSize = SKINNING_CACHE_THREAD_GROUP_SIZE;

	/** Bind-pose vertices and skin weights of one skeletal mesh LOD, as read by the skinning cache skin pass. */
	struct FLODSource
	{
		FShaderResourceViewRHIRef Positions;
		FShaderResourceViewRHIRef Tangents;
		FShaderResourceViewRHIRef Weights;
		FShaderResourceViewRHIRef WeightLookup;
		uint32 NumVertices = 0;
		uint32 WeightStride = 0;
		uint32 MaxInfluences = 0;
		uint32 WeightIndexSize = 0;
		uint32 WeightSize = 0;
		bool bVariableInfluences = false;

		/** False while the LOD's buffers are not initialized. */
		bool Init(FRHICommandListBase& RHICmdList, const FSkeletalMeshLODRenderData& LODData);
	};

	/**
	 * Skins NumRecords records of one LOD source into OutputBuffer (one of the pass outputs). Records: (slot | SKINNING_CACHE_RECORD_* flags,
	 * entry offset in uints); raster entries hold their previous positions PreviousPositionsByteOffset bytes after the entry.
	 */
	struct FSkinDispatch
	{
		const FLODSource* Source = nullptr;
		FRDGBufferRef OutputBuffer = nullptr;
		uint32 PreviousPositionsByteOffset = 0;
		uint32 PrimitiveIndex = 0;
		uint32 FirstSkinRecord = 0;
		uint32 NumRecords = 0;
	};

	/** Dispatches and SlotList must live as long as the graph (graph allocated). Outputs are the buffers the dispatches write. */
	void AddSkinPass(
		FRDGBuilder& GraphBuilder,
		ERDGPassFlags PassFlags,
		TRDGUniformBufferRef<FSceneUniformParameters> SceneUniformBuffer,
		TConstArrayView<FSkinDispatch> Dispatches,
		TConstArrayView<uint32> SlotList,
		TConstArrayView<FRDGBufferRef> Outputs);
}
