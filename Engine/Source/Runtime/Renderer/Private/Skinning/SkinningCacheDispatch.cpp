// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Skinning/SkinningCache.h"
#include "Skinning/SkinningCacheAdjacencyRegistry.h"
#include "Skinning/SkinningCacheRecomputeTangents.h"
#include "Skinning/SkinningDeformationInputs.h"
#include "RenderGraphBuilder.h"
#include "RenderGraphUtils.h"

DECLARE_GPU_STAT(SkinningRasterCache);

static int32 GSkinningRasterCacheAsyncCompute = 0;
static FAutoConsoleVariableRef CVarSkinningRasterCacheAsyncCompute(
	TEXT("r.Skinning.Cache.Raster.AsyncCompute"),
	GSkinningRasterCacheAsyncCompute,
	TEXT("Skins cache entries on the async compute queue when the platform supports efficient async compute."),
	ECVF_RenderThreadSafe);

#if !UE_BUILD_SHIPPING
static int32 GSkinningCacheValidateHistory = 0;
static FAutoConsoleVariableRef CVarSkinningCacheValidateHistory(
	TEXT("r.Skinning.Cache.ValidateHistory"),
	GSkinningCacheValidateHistory,
	TEXT("Reads back both poses of a few raster entries every frame and logs an error when the alternating history is wrong (a skin must keep the last frame's pose as the previous one, a hold must leave no motion)."),
	ECVF_RenderThreadSafe);
#endif

bool FSkinningCache::IsAsyncPlanSupported() const
{
#if !UE_BUILD_SHIPPING
	if (GSkinningCacheValidateHistory != 0 || UE::SkinningInstanceLOD::IsValidationEnabled())
	{
		return false;
	}
#endif

	return true;
}

void FSkinningCache::CommitPlan(FRDGBuilder& GraphBuilder, FUpdatePacket& Packet)
{
	// A reserved buffer commits its size when the graph runs, after this plan's allocations. Immediate mode runs that commit in
	// PrepareStorage, before the plan allocates, so commit again for the allocations this plan added.
	if (!Storage->IsReserved() || FRDGBuilder::IsImmediateMode())
	{
		Storage->Update(GraphBuilder, Packet.Capacities.RequiredStorageSize);
	}

	if (!Packet.StorageMoves.IsEmpty())
	{
		UE::SkinningCache::AddBlockMovePass(GraphBuilder, Storage->Register(GraphBuilder), Packet.StorageMoves);
		Packet.StorageMoves.Reset();
#if !UE_BUILD_SHIPPING
		HistoryValidation.InvalidateHistory();
#endif
	}

	UE::Tasks::FTask StateUploadTask = Instances.Upload(GraphBuilder, Packet.Capacities.States, Packet.PlanTask);

#if !UE_BUILD_SHIPPING
	if (UE::SkinningInstanceLOD::IsValidationEnabled())
	{
		// Validation turns the async plan off; the upload task fills the words compared here.
		StateUploadTask.Wait();

		// Only words of tracked instances are compared; free ranges hold stale words.
		const TConstArrayView<uint32> UploadedWords = Instances.GetUploadedStateWords();
		const bool bIsInitiallyTracked = false;
		TBitArray<> Tracked(bIsInitiallyTracked, UploadedWords.Num());
		const bool bIsTracked = true;

		for (const TUniquePtr<FPrimitive>& Primitive : Primitives)
		{
			const UE::SkinningCache::FInstanceRange& Range = Primitive->Instances;
			if (Range.NumInstances > 0)
			{
				Tracked.SetRange(int32(Range.FirstInstance), int32(Range.NumInstances), bIsTracked);
			}
		}

		const FSkinningCacheStateValidation::FExpectedStates Expected
		{
			.Words = UploadedWords,
			.InstanceIds = Instances.GetUploadedStateInstanceIds()
		};

		StateValidation.Validate(GraphBuilder, Expected, Tracked, Instances.GetInstanceStateBuffer());
	}
	else
	{
		StateValidation.Reset(GraphBuilder.RHICmdList);
	}
#endif
}

void FSkinningCache::Dispatch(FRDGBuilder& GraphBuilder, const UE::SkinningCache::FSceneInputs& SceneInputs, TConstArrayView<FRDGBufferRef> BuiltAdjacencies, FUpdatePacket& Packet)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(SkinningCache::Dispatch);

	if (Packet.bIsSkinPassAdded)
	{
		return;
	}

	Packet.bIsSkinPassAdded = true;

	FRDGBufferRef StorageBuffer = Storage->Register(GraphBuilder);
	if (!StorageBuffer)
	{
		return;
	}

	RDG_EVENT_SCOPE_STAT(GraphBuilder, SkinningRasterCache, "SkinningCache");

	const bool bUsesAsyncCompute = ((GSkinningRasterCacheAsyncCompute != 0) && GSupportsEfficientAsyncCompute) || GraphBuilder.IsEarlyAsyncComputeEnabled();
	const ERDGPassFlags PassFlags = bUsesAsyncCompute ? ERDGPassFlags::Compute | ERDGPassFlags::AsyncComputeWithProducers : ERDGPassFlags::Compute;

	// The plan may still be filling the slot write dispatches and slot writes, and queuing bounds clears: the passes read them when they execute.
	FRDGBufferRef DynamicMeshBoundsBuffer = DynamicMeshBounds->Update(GraphBuilder, PassFlags, Packet.PlanTask);

	FRDGBufferRef DeformationInputs = Packet.DeformationInputs ? Packet.DeformationInputs->RegisterStorage(GraphBuilder) : nullptr;
	FRDGBufferRef SlotWriteBuffer = UE::SkinningCache::AddSkinPass(GraphBuilder, PassFlags, SceneInputs, Packet.SlotWriteDispatches, Packet.SkinSpans, Packet.SlotWrites, Packet.ClothSections, Packet.BoneTransforms, DeformationInputs, StorageBuffer, DynamicMeshBoundsBuffer);

	if (Packet.Adjacencies)
	{
		UE::SkinningCache::RecomputeTangents::AddGatherPass(GraphBuilder, PassFlags, Packet.TangentGatherDispatches, BuiltAdjacencies, SlotWriteBuffer, StorageBuffer);
	}

#if !UE_BUILD_SHIPPING
	ValidateHistory(GraphBuilder, Packet, StorageBuffer);
#endif
}

void FSkinningCache::UseExternalAccessMode(FRDGBuilder& GraphBuilder) const
{
	if (!VertexStreams)
	{
		return;
	}

	if (FRDGBufferRef StorageBuffer = Storage->Register(GraphBuilder))
	{
		GraphBuilder.UseExternalAccessMode(StorageBuffer, ERHIAccess::VertexOrIndexBuffer | ERHIAccess::SRVMask, ERHIPipeline::All);
	}
}

#if !UE_BUILD_SHIPPING
void FSkinningCache::ValidateHistory(FRDGBuilder& GraphBuilder, const FUpdatePacket& Packet, FRDGBufferRef StorageBuffer)
{
	if (GSkinningCacheValidateHistory == 0)
	{
		HistoryValidation.Reset(GraphBuilder.RHICmdList);
		return;
	}

	// Validation turns the async plan off, so the plan's slot writes are complete.
	TArray<FSkinningCacheHistoryValidation::FSample, TInlineAllocator<FSkinningCacheHistoryValidation::MaxSamplesPerFrame>> Samples;

	for (const UE::SkinningCache::FSlotWriteDispatch& SlotWriteDispatch : Packet.SlotWriteDispatches)
	{
		if (!SlotWriteDispatch.bHasPreviousPositions || SlotWriteDispatch.NumSkinSpans == 0)
		{
			continue;
		}

		const UE::SkinningCache::FSkinSpan& Span = Packet.SkinSpans[int32(SlotWriteDispatch.FirstSkinSpan)];
		const uint32 NumPoseBytes = SlotWriteDispatch.Source.NumPoseBytes;
		const uint32 EndSlotWrite = SlotWriteDispatch.FirstSlotWrite + SlotWriteDispatch.NumSlotWrites;

		for (uint32 SlotWriteIndex = SlotWriteDispatch.FirstSlotWrite; SlotWriteIndex < EndSlotWrite; ++SlotWriteIndex)
		{
			if (Samples.Num() == FSkinningCacheHistoryValidation::MaxSamplesPerFrame)
			{
				break;
			}

			const UE::SkinningCache::Layout::FSlotWrite SlotWrite = UE::SkinningCache::Layout::GetSlotWrite(Packet.SlotWrites, SlotWriteIndex);
			Samples.Add(
			{
				  .EntryOffset = SlotWrite.EntryOffset
				, .FirstVertex = Span.FirstVertex
				, .NumVertices = Span.NumVertices
				, .NumPoseBytes = NumPoseBytes
				, .SlotWriteFlags = SlotWrite.Flags
			});
		}
	}

	HistoryValidation.Validate(GraphBuilder, StorageBuffer, Samples, Packet.FrameNumber);
}
#endif
