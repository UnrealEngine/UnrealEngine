// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "SceneRenderingAllocator.h"
#include "SkinnedGeometryVertexFactory.h"
#include "Skinning/SkinningCacheStorage.h"

namespace UE::SkinningCache
{
	/** Byte offsets into the storage that a single mesh's draws read through its stream slots. */
	struct FPoseOffsets
	{
		uint32 Positions = 0;
		uint32 Tangents = 0;
		uint32 PreviousPositions = 0;
	};

	/** The skin pass leaves a valid previous pose in the other half of every raster entry (restarts skin both halves, holds copy). */
	FPoseOffsets GetPoseOffsets(uint32 EntryOffset, uint8 CurrentPoseHalf, uint32 NumPoseBytes, bool bHasHighPrecisionTangents);

	/** One raster LOD's slot update; without offsets its draws read the static streams. */
	struct FVertexStreamUpdate
	{
		FRHIStreamSourceSlot* Positions = nullptr;
		FRHIStreamSourceSlot* Tangents = nullptr;
		FRHIStreamSourceSlot* PreviousPositions = nullptr;
		FRHIBuffer* StaticPositions = nullptr;
		FRHIBuffer* StaticTangents = nullptr;

		FRHIUniformBuffer* MeshViewParameters = nullptr;
		FRHIShaderResourceView* StaticPositionsView = nullptr;
		FRHIShaderResourceView* StaticTangentsView = nullptr;

		TOptional<FPoseOffsets> Offsets;
		int32 LODHandle = INDEX_NONE;
		uint32 NumVertices = 0;
		bool bHasHighPrecisionTangents = false;
	};

	/** The stream slots of single mesh raster LODs, on platforms whose draws read the storage as vertex streams. */
	class FVertexStreamBinder
	{
	public:
		void AddLOD(int32 LODHandle, FSkinnedGeometryVertexFactory::FStreamSlots&& Slots, bool bHasHighPrecisionTangents);
		void RemoveLOD(int32 LODHandle);

		/** Appends the LOD's update: the entry's offsets, or the static streams without an entry holding a previous pose. No-op for unregistered LODs. */
		void AddUpdate(int32 LODHandle, const FSlotEntries::FEntry& Entry, uint32 NumPoseBytes, TArray<FVertexStreamUpdate, SceneRenderingAllocator>& OutUpdates) const;

		/** LODs removed since the last call whose per-mesh views UpdateVertexStreams() must release. */
		TArray<int32> TakeRemovedMeshViewLODs();

		/** Releases the removed LODs' views, then records the updates; draws translated after this command list read the new offsets. */
		void UpdateVertexStreams(FRHICommandList& RHICmdList, FRHIBuffer* Storage, TConstArrayView<int32> RemovedLODs, TConstArrayView<FVertexStreamUpdate> Updates, uint32 FrameNumber);

	private:
		/** Typed views of one pose half of a cache entry. */
		struct FPoseViews
		{
			FShaderResourceViewRHIRef Positions;
			FShaderResourceViewRHIRef Tangents;
			uint32 PositionsOffset = ~0u;
		};

		/** What a LOD's per-mesh views bind; only touched by UpdateVertexStreams(). */
		struct FMeshViewBinding
		{
			FPoseViews Halves[2];
		};

		void UpdateMeshViews(FRHICommandList& RHICmdList, FRHIBuffer* Storage, const FVertexStreamUpdate& Update, uint32 FrameNumber);

		/** Per LOD handle; views stay valid while the storage buffer stays the same. */
		TArray<FMeshViewBinding> MeshViewBindings;
		FRHIBuffer* ViewsStorage = nullptr;

		struct FLODStreamSlots
		{
			FSkinnedGeometryVertexFactory::FStreamSlots Slots;
			bool bHasHighPrecisionTangents = false;
		};

		TArray<FLODStreamSlots> SlotsByLOD;
		TArray<int32> RemovedMeshViewLODs;
	};
}
