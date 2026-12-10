// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Skinning/SkinningCacheVertexStreams.h"
#include "RHICommandList.h"
#include "SkinningCacheDefinitions.h"

namespace UE::SkinningCache
{
	FPoseOffsets GetPoseOffsets(uint32 EntryOffset, uint8 CurrentPoseHalf, uint32 NumPoseBytes, bool bHasHighPrecisionTangents)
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

	TOptional<FStreamBinding> SelectStreamBinding(const FStreamBinding& Bound, const FVertexStreamUpdate& Update, FRHIBuffer* Storage)
	{
		const bool bReadsStorage = Update.Offsets.IsSet() && Storage;
		const FStreamBinding Stream =
		{
			  .PositionsBuffer = bReadsStorage ? Storage : Update.StaticPositions
			, .PositionsOffset = bReadsStorage ? Update.Offsets->Positions : 0
			, .bReadsStorage = bReadsStorage
		};

		const bool bIsUpdateRequested = bReadsStorage && Update.bRequestsBindingUpdate;
		if (!bIsUpdateRequested && (Stream == Bound))
		{
			return {};
		}

		return Stream;
	}

	void FVertexStreamBinder::AddLOD(int32 LODHandle, FSkinnedGeometryVertexFactory::FStreamSlots&& Slots, bool bHasHighPrecisionTangents)
	{
		if (SlotsByLOD.Num() <= LODHandle)
		{
			SlotsByLOD.SetNum(LODHandle + 1);
		}

		// Re-registering a LOD (new stream slots) drops its binding, so its next update binds the new slots.
		if (SlotsByLOD[LODHandle].Slots.Positions)
		{
			PendingRemovedLODs.Add(LODHandle);
		}

		SlotsByLOD[LODHandle] = { .Slots = MoveTemp(Slots), .bHasHighPrecisionTangents = bHasHighPrecisionTangents };
	}

	void FVertexStreamBinder::RemoveLOD(int32 LODHandle)
	{
		if (!SlotsByLOD.IsValidIndex(LODHandle))
		{
			return;
		}

		if (SlotsByLOD[LODHandle].Slots.Positions)
		{
			PendingRemovedLODs.Add(LODHandle);
		}

		SlotsByLOD[LODHandle] = {};
	}

#if !UE_BUILD_SHIPPING
	bool FVertexStreamBinder::HasLOD(int32 LODHandle) const
	{
		return SlotsByLOD.IsValidIndex(LODHandle) && SlotsByLOD[LODHandle].Slots.Positions;
	}
#endif

	TArray<int32> FVertexStreamBinder::TakeRemovedLODs()
	{
		return MoveTemp(PendingRemovedLODs);
	}

	void FVertexStreamBinder::AddUpdate(int32 LODHandle, const FSlotEntries::FEntry& Entry, uint32 NumPoseBytes, bool bBindsCurrentPoseEntry, TArray<FVertexStreamUpdate, SceneRenderingAllocator>& OutUpdates) const
	{
		if (!SlotsByLOD.IsValidIndex(LODHandle) || !SlotsByLOD[LODHandle].Slots.Positions)
		{
			return;
		}

		const FLODStreamSlots& LODSlots = SlotsByLOD[LODHandle];
		const FSkinnedGeometryVertexFactory::FStreamSlots& Slots = LODSlots.Slots;
		FVertexStreamUpdate& Update = OutUpdates.AddDefaulted_GetRef();
		Update.Positions = Slots.Positions;
		Update.Tangents = Slots.Tangents;
		Update.PreviousPositions = Slots.PreviousPositions;
		Update.StaticPositions = Slots.StaticPositions;
		Update.StaticTangents = Slots.StaticTangents;
		Update.MeshViewParameters = Slots.LooseParametersUniformBuffer.GetReference();
		Update.StaticPositionsView = Slots.StaticPositionsView;
		Update.StaticTangentsView = Slots.StaticTangentsView;
		Update.LODHandle = LODHandle;
		Update.NumVertices = Slots.NumVertices;
		Update.bHasHighPrecisionTangents = LODSlots.bHasHighPrecisionTangents;

		if (Entry.HasPreviousPose())
		{
			Update.Offsets = GetPoseOffsets(Entry.Block.Offset, Entry.CurrentPoseHalf, NumPoseBytes, LODSlots.bHasHighPrecisionTangents);
			Update.bRequestsBindingUpdate = Entry.bWasSkinnedLastPlan;
		}
		else if (bBindsCurrentPoseEntry && Entry.IsAllocated() && Entry.bHasPose)
		{
			FPoseOffsets Offsets = GetPoseOffsets(Entry.Block.Offset, Entry.CurrentPoseHalf, NumPoseBytes, LODSlots.bHasHighPrecisionTangents);
			Offsets.PreviousPositions = Offsets.Positions;
			Update.Offsets = Offsets;
			Update.bRequestsBindingUpdate = Entry.bWasSkinnedLastPlan;
		}
	}

	void FVertexStreamBinder::UpdateMeshViews(FRHICommandList& RHICmdList, const FVertexStreamUpdate& Update, FRHIBuffer* Storage, FLODBinding& Binding, uint32 FrameNumber)
	{
		const TOptional<FPoseOffsets> Offsets = Storage ? Update.Offsets : TOptional<FPoseOffsets>();
		FRHIBuffer* PositionsBuffer = Update.StaticPositions;
		uint32 PositionsOffset = 0;
		FRHIShaderResourceView* PositionsView = Update.StaticPositionsView;
		FRHIShaderResourceView* TangentsView = Update.StaticTangentsView;
		FRHIShaderResourceView* PreviousPositionsView = Update.StaticPositionsView;

		if (Offsets.IsSet())
		{
			const FPoseOffsets& PoseOffsets = Offsets.GetValue();
			const uint32 TangentsOffsetInHalf = PoseOffsets.Tangents - PoseOffsets.Positions;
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

			const FPoseViews& Current = FindOrCreatePoseViews(PoseOffsets.Positions, PoseOffsets.PreviousPositions);
			const FPoseViews& Previous = FindOrCreatePoseViews(PoseOffsets.PreviousPositions, PoseOffsets.Positions);

			PositionsBuffer = Storage;
			PositionsOffset = PoseOffsets.Positions;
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

	void FVertexStreamBinder::UpdateVertexStreams(FRHICommandList& RHICmdList, FRHIBuffer* Storage, TConstArrayView<int32> RemovedLODs, TConstArrayView<FVertexStreamUpdate> Updates, uint32 FrameNumber)
	{
		if (ViewsStorage != Storage)
		{
			Bindings.Reset();
			ViewsStorage = Storage;
		}

		for (const int32 LODHandle : RemovedLODs)
		{
			if (Bindings.IsValidIndex(LODHandle))
			{
				Bindings[LODHandle] = {};
			}
		}

		for (const FVertexStreamUpdate& Update : Updates)
		{
			if (Bindings.Num() <= Update.LODHandle)
			{
				Bindings.SetNum(Update.LODHandle + 1);
			}

			FLODBinding& Binding = Bindings[Update.LODHandle];
			const TOptional<FStreamBinding> NewStream = SelectStreamBinding(Binding.Stream, Update, Storage);
			if (!NewStream.IsSet())
			{
				continue;
			}

			Binding.Stream = NewStream.GetValue();
			const bool bReadsStorage = Binding.Stream.bReadsStorage;

			if (Update.MeshViewParameters)
			{
				UpdateMeshViews(RHICmdList, Update, bReadsStorage ? Storage : nullptr, Binding, FrameNumber);
				continue;
			}

			if (!bReadsStorage)
			{
				RHICmdList.UpdateStreamSourceSlot(Update.Positions, Update.StaticPositions);
				RHICmdList.UpdateStreamSourceSlot(Update.Tangents, Update.StaticTangents);
				RHICmdList.UpdateStreamSourceSlot(Update.PreviousPositions, Update.StaticPositions);
				continue;
			}

			const FPoseOffsets& Offsets = Update.Offsets.GetValue();
			RHICmdList.UpdateStreamSourceSlot(Update.Positions, Storage, Offsets.Positions);
			RHICmdList.UpdateStreamSourceSlot(Update.Tangents, Storage, Offsets.Tangents);
			RHICmdList.UpdateStreamSourceSlot(Update.PreviousPositions, Storage, Offsets.PreviousPositions);
		}
	}
}
