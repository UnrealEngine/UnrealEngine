// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "SceneRenderingAllocator.h"
#include "SkinnedGeometryVertexFactory.h"
#include "Skinning/SkinningCacheStorage.h"

namespace UE::SkinningCache
{
	/** Byte offsets into the storage that a single mesh's draws read through its stream slots. */
	struct FDrawOffsets
	{
		uint32 Positions = 0;
		uint32 Tangents = 0;
		uint32 PreviousPositions = 0;
	};

	/** The skin pass leaves a valid previous pose in the other half of every raster entry (restarts skin both halves, holds copy). */
	FDrawOffsets GetDrawOffsets(uint32 EntryOffset, uint8 CurrentPoseHalf, uint32 NumPoseBytes, bool bHasHighPrecisionTangents);

	/** One raster LOD's slot update; without offsets its draws read the static streams. */
	struct FStreamSlotUpdate
	{
		FRHIStreamSourceSlot* Positions = nullptr;
		FRHIStreamSourceSlot* Tangents = nullptr;
		FRHIStreamSourceSlot* PreviousPositions = nullptr;
		FRHIBuffer* StaticPositions = nullptr;
		FRHIBuffer* StaticTangents = nullptr;

		FRHIUniformBuffer* MeshViewParameters = nullptr;
		FRHIShaderResourceView* StaticPositionsView = nullptr;
		FRHIShaderResourceView* StaticTangentsView = nullptr;

		TOptional<FDrawOffsets> Offsets;
		int32 LODTableHandle = INDEX_NONE;
		uint32 NumVertices = 0;
		bool bHasHighPrecisionTangents = false;
	};

	/** The stream slots of single mesh raster LODs, on platforms whose draws read the storage as vertex streams. */
	class FVertexStreamBinder
	{
	public:
		void AddLODTable(int32 LODTableHandle, FSkinnedGeometryVertexFactory::FStreamSlots&& Slots, bool bHasHighPrecisionTangents);
		void RemoveLODTable(int32 LODTableHandle);

		/** Appends the LOD table's update: the entry's offsets, or the static streams without an active entry. No-op for unregistered tables. */
		void AddUpdate(int32 LODTableHandle, const FSlotTable::FEntry& Entry, uint32 NumPoseBytes, TArray<FStreamSlotUpdate, SceneRenderingAllocator>& OutUpdates) const;

		/** LOD tables removed since the last call whose per-mesh views UpdateSlots() must release. */
		TArray<int32> TakeRemovedMeshViewTables();

		/** Releases the removed tables' views, then records the updates; draws translated after this command list read the new offsets. */
		void UpdateSlots(FRHICommandList& RHICmdList, FRHIBuffer* Storage, TConstArrayView<int32> RemovedTables, TConstArrayView<FStreamSlotUpdate> Updates, uint32 FrameNumber);

	private:
		/** Typed views of one pose half of a cache entry. */
		struct FPoseViews
		{
			FShaderResourceViewRHIRef Positions;
			FShaderResourceViewRHIRef Tangents;
			uint32 PositionsOffset = ~0u;
		};

		/** What a LOD table's per-mesh views bind; only touched by UpdateSlots(). */
		struct FMeshViewBinding
		{
			FPoseViews Halves[2];
		};

		void UpdateMeshViews(FRHICommandList& RHICmdList, FRHIBuffer* Storage, const FStreamSlotUpdate& Update, uint32 FrameNumber);

		/** Per LOD table handle; views stay valid while the storage buffer stays the same. */
		TArray<FMeshViewBinding> MeshViewBindings;
		FRHIBuffer* ViewsStorage = nullptr;

		struct FLODTableSlots
		{
			FSkinnedGeometryVertexFactory::FStreamSlots Slots;
			bool bHasHighPrecisionTangents = false;
		};

		TArray<FLODTableSlots> SlotsByLODTable;
		TArray<int32> RemovedMeshViewTables;
	};
}
