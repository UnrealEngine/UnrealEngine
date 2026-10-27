// Copyright Epic Games, Inc. All Rights Reserved.

#include "Skinning/SkinningCacheVertexStreams.h"
#include "RHICommandList.h"
#include "SkinningCacheDefinitions.h"

namespace UE::SkinningCache
{
	FDrawOffsets GetDrawOffsets(uint32 EntryOffset, uint8 CurrentPoseHalf, uint32 NumPoseBytes, bool bHasHighPrecisionTangents)
	{
		const uint32 CurrentPose = EntryOffset + CurrentPoseHalf * NumPoseBytes;
		const uint32 PreviousPose = EntryOffset + (1u - CurrentPoseHalf) * NumPoseBytes;

		return
		{
			  .Positions = CurrentPose
			, .Tangents = CurrentPose + UE::HLSL::GetSkinningCacheTangentsOffset(NumPoseBytes, bHasHighPrecisionTangents)
			, .PreviousPositions = PreviousPose
		};
	}

	void FVertexStreamBinder::AddLODTable(int32 LODTableHandle, FSkinnedGeometryVertexFactory::FStreamSlots&& Slots, bool bHasHighPrecisionTangents)
	{
		if (SlotsByLODTable.Num() <= LODTableHandle)
		{
			SlotsByLODTable.SetNum(LODTableHandle + 1);
		}

		SlotsByLODTable[LODTableHandle] = { .Slots = MoveTemp(Slots), .bHasHighPrecisionTangents = bHasHighPrecisionTangents };
	}

	void FVertexStreamBinder::RemoveLODTable(int32 LODTableHandle)
	{
		if (SlotsByLODTable.IsValidIndex(LODTableHandle))
		{
			SlotsByLODTable[LODTableHandle] = {};
		}
	}

	void FVertexStreamBinder::AddUpdate(int32 LODTableHandle, const FSlotTable::FEntry& Entry, uint32 NumPoseBytes, TArray<FStreamSlotUpdate, SceneRenderingAllocator>& OutUpdates) const
	{
		if (!SlotsByLODTable.IsValidIndex(LODTableHandle) || !SlotsByLODTable[LODTableHandle].Slots.Positions)
		{
			return;
		}

		const FLODTableSlots& TableSlots = SlotsByLODTable[LODTableHandle];
		const FSkinnedGeometryVertexFactory::FStreamSlots& Slots = TableSlots.Slots;
		FStreamSlotUpdate& Update = OutUpdates.AddDefaulted_GetRef();
		Update.Positions = Slots.Positions;
		Update.Tangents = Slots.Tangents;
		Update.PreviousPositions = Slots.PreviousPositions;
		Update.StaticPositions = Slots.StaticPositions;
		Update.StaticTangents = Slots.StaticTangents;

		if (Entry.IsActive())
		{
			Update.Offsets = GetDrawOffsets(Entry.Block.Offset, Entry.CurrentPoseHalf, NumPoseBytes, TableSlots.bHasHighPrecisionTangents);
		}
	}

	void FVertexStreamBinder::UpdateSlots(FRHICommandList& RHICmdList, FRHIBuffer* Storage, TConstArrayView<FStreamSlotUpdate> Updates)
	{
		for (const FStreamSlotUpdate& Update : Updates)
		{
			if (!Update.Offsets.IsSet() || !Storage)
			{
				RHICmdList.UpdateStreamSourceSlot(Update.Positions, Update.StaticPositions);
				RHICmdList.UpdateStreamSourceSlot(Update.Tangents, Update.StaticTangents);
				RHICmdList.UpdateStreamSourceSlot(Update.PreviousPositions, Update.StaticPositions);
				continue;
			}

			const FDrawOffsets& Offsets = Update.Offsets.GetValue();
			RHICmdList.UpdateStreamSourceSlot(Update.Positions, Storage, Offsets.Positions);
			RHICmdList.UpdateStreamSourceSlot(Update.Tangents, Storage, Offsets.Tangents);
			RHICmdList.UpdateStreamSourceSlot(Update.PreviousPositions, Storage, Offsets.PreviousPositions);
		}
	}
}
