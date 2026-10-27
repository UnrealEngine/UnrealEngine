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

		bool operator==(const FDrawOffsets&) const = default;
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
		TOptional<FDrawOffsets> Offsets;
	};

	/** The stream slots of single mesh raster LODs, on platforms whose draws read the storage as vertex streams. */
	class FVertexStreamBinder
	{
	public:
		void AddLODTable(int32 LODTableHandle, FSkinnedGeometryVertexFactory::FStreamSlots&& Slots, bool bHasHighPrecisionTangents);
		void RemoveLODTable(int32 LODTableHandle);

		/** Appends the LOD table's update: the entry's offsets, or the static streams without an active entry. No-op for unregistered tables. */
		void AddUpdate(int32 LODTableHandle, const FSlotTable::FEntry& Entry, uint32 NumPoseBytes, TArray<FStreamSlotUpdate, SceneRenderingAllocator>& OutUpdates) const;

		/** Records the updates; draws translated after this command list read the new offsets. */
		static void UpdateSlots(FRHICommandList& RHICmdList, FRHIBuffer* Storage, TConstArrayView<FStreamSlotUpdate> Updates);

	private:
		struct FLODTableSlots
		{
			FSkinnedGeometryVertexFactory::FStreamSlots Slots;
			bool bHasHighPrecisionTangents = false;
		};

		TArray<FLODTableSlots> SlotsByLODTable;
	};
}
