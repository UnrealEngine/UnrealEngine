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
		if (!SlotsByLODTable.IsValidIndex(LODTableHandle))
		{
			return;
		}

		if (SlotsByLODTable[LODTableHandle].Slots.LooseParametersUniformBuffer)
		{
			RemovedMeshViewTables.Add(LODTableHandle);
		}

		SlotsByLODTable[LODTableHandle] = {};
	}

	TArray<int32> FVertexStreamBinder::TakeRemovedMeshViewTables()
	{
		return MoveTemp(RemovedMeshViewTables);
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
		Update.MeshViewParameters = Slots.LooseParametersUniformBuffer.GetReference();
		Update.StaticPositionsView = Slots.StaticPositionsView;
		Update.StaticTangentsView = Slots.StaticTangentsView;
		Update.LODTableHandle = LODTableHandle;
		Update.NumVertices = Slots.NumVertices;
		Update.bHasHighPrecisionTangents = TableSlots.bHasHighPrecisionTangents;

		if (Entry.IsActive())
		{
			Update.Offsets = GetDrawOffsets(Entry.Block.Offset, Entry.CurrentPoseHalf, NumPoseBytes, TableSlots.bHasHighPrecisionTangents);
		}
	}

	void FVertexStreamBinder::UpdateMeshViews(FRHICommandList& RHICmdList, FRHIBuffer* Storage, const FStreamSlotUpdate& Update, uint32 FrameNumber)
	{
		const TOptional<FDrawOffsets> Offsets = Storage ? Update.Offsets : TOptional<FDrawOffsets>();

		if (MeshViewBindings.Num() <= Update.LODTableHandle)
		{
			MeshViewBindings.SetNum(Update.LODTableHandle + 1);
		}

		FMeshViewBinding& Binding = MeshViewBindings[Update.LODTableHandle];
		FRHIBuffer* PositionsBuffer = Update.StaticPositions;
		uint32 PositionsOffset = 0;
		FRHIShaderResourceView* PositionsView = Update.StaticPositionsView;
		FRHIShaderResourceView* TangentsView = Update.StaticTangentsView;
		FRHIShaderResourceView* PreviousPositionsView = Update.StaticPositionsView;

		if (Offsets.IsSet())
		{
			const FDrawOffsets& DrawOffsets = Offsets.GetValue();
			const uint32 TangentsOffsetInHalf = DrawOffsets.Tangents - DrawOffsets.Positions;
			const EPixelFormat TangentFormat = Update.bHasHighPrecisionTangents ? PF_R16G16B16A16_SNORM : PF_R8G8B8A8_SNORM;

			const auto FindOrCreatePoseViews = [&](uint32 HalfPositionsOffset, uint32 KeptPositionsOffset) -> const FPoseViews&
			{
				for (const FPoseViews& Half : Binding.Halves)
				{
					if (Half.PositionsOffset == HalfPositionsOffset)
					{
						return Half;
					}
				}

				FPoseViews& Half = (Binding.Halves[0].PositionsOffset == KeptPositionsOffset) ? Binding.Halves[1] : Binding.Halves[0];
				Half.PositionsOffset = HalfPositionsOffset;

				const FRHIViewDesc::FBufferSRV::FInitializer PositionsDesc = FRHIViewDesc::CreateBufferSRV()
					.SetType(FRHIViewDesc::EBufferType::Typed)
					.SetFormat(PF_R32_FLOAT)
					.SetOffsetInBytes(HalfPositionsOffset)
					.SetNumElements(3 * Update.NumVertices);

				const FRHIViewDesc::FBufferSRV::FInitializer TangentsDesc = FRHIViewDesc::CreateBufferSRV()
					.SetType(FRHIViewDesc::EBufferType::Typed)
					.SetFormat(TangentFormat)
					.SetOffsetInBytes(HalfPositionsOffset + TangentsOffsetInHalf)
					.SetNumElements(2 * Update.NumVertices);

				Half.Positions = RHICmdList.CreateShaderResourceView(Storage, PositionsDesc);
				Half.Tangents = RHICmdList.CreateShaderResourceView(Storage, TangentsDesc);
				return Half;
			};

			const FPoseViews& Current = FindOrCreatePoseViews(DrawOffsets.Positions, DrawOffsets.PreviousPositions);
			const FPoseViews& Previous = FindOrCreatePoseViews(DrawOffsets.PreviousPositions, DrawOffsets.Positions);

			PositionsBuffer = Storage;
			PositionsOffset = DrawOffsets.Positions;
			PositionsView = Current.Positions;
			TangentsView = Current.Tangents;
			PreviousPositionsView = Previous.Positions;
		}

		RHICmdList.UpdateStreamSourceSlot(Update.Positions, PositionsBuffer, PositionsOffset);

		FSkinnedGeometryVertexFactoryLooseParameters LooseParameters;
		LooseParameters.FrameNumber = FrameNumber;
		LooseParameters.PositionBuffer = PositionsView;
		LooseParameters.PreviousPositionBuffer = PreviousPositionsView;
		LooseParameters.PreSkinnedTangentBuffer = Update.StaticTangentsView;
		LooseParameters.TangentBuffer = TangentsView;
		RHICmdList.UpdateUniformBuffer(Update.MeshViewParameters, &LooseParameters);
	}

	void FVertexStreamBinder::UpdateSlots(FRHICommandList& RHICmdList, FRHIBuffer* Storage, TConstArrayView<int32> RemovedTables, TConstArrayView<FStreamSlotUpdate> Updates, uint32 FrameNumber)
	{
		if (ViewsStorage != Storage)
		{
			MeshViewBindings.Reset();
			ViewsStorage = Storage;
		}

		for (const int32 LODTableHandle : RemovedTables)
		{
			if (MeshViewBindings.IsValidIndex(LODTableHandle))
			{
				MeshViewBindings[LODTableHandle] = {};
			}
		}

		for (const FStreamSlotUpdate& Update : Updates)
		{
			if (Update.MeshViewParameters)
			{
				UpdateMeshViews(RHICmdList, Storage, Update, FrameNumber);
				continue;
			}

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
