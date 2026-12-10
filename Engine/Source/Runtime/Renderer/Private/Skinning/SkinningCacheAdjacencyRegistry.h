// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "Containers/SparseArray.h"
#include "RenderGraphDefinitions.h"
#include "RenderGraphResources.h"
#include "SceneRenderingAllocator.h"
#include "Skinning/SkinningCacheRecomputeTangents.h"

class FRDGBuilder;
class FSkeletalMeshRenderData;

namespace UE::SkinningCache::RecomputeTangents
{
	/** Bit N stands for LOD N. */
	using FLODBits = uint32;

	constexpr int32 MaxRegisteredLODs = 32;

	struct FLODChanges
	{
		FLODBits Build = 0;
		FLODBits Release = 0;
	};

	struct FLODAdjacency
	{
		const FAdjacency* Adjacency = nullptr;
		bool bIsRecomputed = false;
	};

	/** The LODs whose sections recompute under Mode. */
	FLODBits GetRecomputedLODs(const FSkeletalMeshRenderData& RenderData, EMode Mode);

	/** Whether a LOD's adjacency, texture coordinate and duplicate range views fit the device's typed view limit. */
	bool IsWithinTypedViewLimit(uint32 NumVertices, uint32 NumTriangles, uint32 NumTexCoords);

	/** The LODs from FirstResidentLOD on that recompute; none when the asset has no registered primitive. */
	FLODBits GetNeededLODs(int32 FirstResidentLOD, FLODBits RecomputedLODs, bool bHasPrimitives);

	FLODChanges DiffLODs(FLODBits AdjacencyLODs, FLODBits NeededLODs);

	/**
	 * Vertex -> triangle adjacency per (asset render data, LOD), kept for the resident LODs of registered assets that recompute tangents.
	 * Update creates and releases adjacencies; AddBuildPasses builds the created ones.
	 */
	class FAdjacencyRegistry
	{
	public:
		void AddPrimitive(int32 PrimitiveIndex, const FSkeletalMeshRenderData& RenderData);

		void RemovePrimitive(int32 PrimitiveIndex);

		/** Reads the config, and creates or releases adjacencies for registration and LOD residency changes. */
		void Update();

		/** Builds the adjacencies Update created since the last call and returns their buffers. */
		TArray<FRDGBufferRef, SceneRenderingAllocator> AddBuildPasses(FRDGBuilder& GraphBuilder);

		const FConfig& GetConfig() const
		{
			return Config;
		}

		/** A registered primitive's LOD: whether it recomputes tangents, and its adjacency, whose view is set once built. */
		FLODAdjacency FindAdjacency(int32 PrimitiveIndex, int32 LODIndex) const;

		uint64 GetAllocatedBytes() const
		{
			return AllocatedBytes;
		}

	private:
		struct FAsset
		{
			TArray<TRefCountPtr<FAdjacency>, TInlineAllocator<8>> Adjacencies;
			const FSkeletalMeshRenderData* RenderData = nullptr;
			uint32 NumPrimitives = 0;
			uint32 ConfigSerial = 0;
			int32 Handle = INDEX_NONE;
			int32 FirstResidentLOD = INDEX_NONE;
			FLODBits RecomputedLODs = 0;
			FLODBits AdjacencyLODs = 0;
		};

		struct FPendingBuild
		{
			int32 AssetHandle = INDEX_NONE;
			int32 LODIndex = INDEX_NONE;
		};

		void ApplyLODChanges(int32 AssetHandle, const FLODChanges& Changes);

		TSparseArray<FAsset> Assets;
		TMap<const FSkeletalMeshRenderData*, int32> AssetHandles;
		TArray<int32> AssetHandleByPrimitive;
		TArray<FPendingBuild> PendingBuilds;
		uint64 AllocatedBytes = 0;
		FConfig Config;
		uint32 ConfigSerial = 0;
	};
}
