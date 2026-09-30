// Copyright Epic Games, Inc. All Rights Reserved.

/*==============================================================================
	MetalTransitionData.cpp: Metal RHI Resource Transition Implementation.
==============================================================================*/

#include "MetalTransitionData.h"
#include "MetalRHIContext.h"
#include "MetalRHICommandContextT.h"
#include "MetalRHIPrivate.h"
#include "RHICoreTransitions.h"

//------------------------------------------------------------------------------

#pragma mark - Metal RHI Resource Transition Data Definitions -

//------------------------------------------------------------------------------

/**
 * Maps ERHIAccess flags to Metal pipeline stages for precise barrier synchronization.
 *
 * @param Access The RHI access flags to map
 * @return MTL::Stages bitmask representing the Metal pipeline stages
 */
static MTL::Stages GetMetalStagesForAccess(ERHIAccess Access)
{
	MTL::Stages Stages = 0;

	// Vertex / index buffers are vertex-stage input only.
	if (EnumHasAnyFlags(Access, ERHIAccess::VertexOrIndexBuffer))
	{
		Stages |= MTL::StageVertex;
	}

	// Indirect arguments: read by whichever stage launches the draw/dispatch.
	if (EnumHasAnyFlags(Access, ERHIAccess::IndirectArgs))
	{
		Stages |= MTL::StageVertex | MTL::StageDispatch | MTL::StageObject | MTL::StageMesh;
	}

	// Graphics SRV reads in the pixel/fragment stage.
	if (EnumHasAnyFlags(Access, ERHIAccess::SRVGraphicsPixel))
	{
		Stages |= MTL::StageFragment;
	}

	// "Non-pixel" graphics SRV reads = anything graphics that isn't fragment.
	if (EnumHasAnyFlags(Access, ERHIAccess::SRVGraphicsNonPixel))
	{
		Stages |= MTL::StageVertex | MTL::StageObject | MTL::StageMesh | MTL::StageTile;
	}

	// Compute shader SRV / UAV reads/writes run in the dispatch stage.
	if (EnumHasAnyFlags(Access, ERHIAccess::SRVCompute | ERHIAccess::UAVCompute))
	{
		Stages |= MTL::StageDispatch;
	}

	// Graphics UAV read-modify-write.
	if (EnumHasAnyFlags(Access, ERHIAccess::UAVGraphics))
	{
		Stages |= MTL::StageVertex | MTL::StageFragment | MTL::StageTile | MTL::StageObject | MTL::StageMesh;
	}

	// Render targets / depth / stencil are written and read at the end of fragment processing.
	if (EnumHasAnyFlags(Access, ERHIAccess::RTV | ERHIAccess::DSVRead | ERHIAccess::DSVWrite))
	{
		Stages |= MTL::StageFragment;
	}

	// Copy / resolve operations run on the blit stage (unified compute encoder on Metal 4,
	// dedicated blit encoder on Metal 3).
	if (EnumHasAnyFlags(Access, ERHIAccess::CopySrc | ERHIAccess::CopyDest |
								 ERHIAccess::ResolveSrc | ERHIAccess::ResolveDst))
	{
		Stages |= MTL::StageBlit;
	}

#if METAL_RHI_RAYTRACING
	// AS build / refit / copy produces the structure on the acceleration-structure stage.
	if (EnumHasAnyFlags(Access, ERHIAccess::BVHWrite))
	{
		Stages |= MTL::StageAccelerationStructure;
	}

	// AS reads happen on the ray-tracing dispatch (RGS traversal) and on a TLAS build reading its
	// BLASes.
	if (EnumHasAnyFlags(Access, ERHIAccess::BVHRead))
	{
		Stages |= MTL::StageDispatch | MTL::StageAccelerationStructure;
	}
#endif

	if (EnumHasAnyFlags(Access, ERHIAccess::ShadingRateSource))
	{
		Stages |= MTL::StageFragment;
	}

	// CPU readback: the only GPU-side op is the synchronize/blit (host has no Metal stage).
	if (EnumHasAnyFlags(Access, ERHIAccess::CPURead))
	{
		Stages |= MTL::StageBlit;
	}

	// Present: content is finalized at color-output; the display read is outside the stage model.
	if (EnumHasAnyFlags(Access, ERHIAccess::Present))
	{
		Stages |= MTL::StageFragment;
	}

	// Unknown (and Discard-as-before) requires a full barrier.
	if (EnumHasAnyFlags(Access, ERHIAccess::Unknown) || Stages == 0)
	{
		return MTL::StageAll;
	}

	return Stages;
}

//------------------------------------------------------------------------------

#pragma mark - Metal RHI Resource Transition Data Implementation -


FMetalTransitionData::FMetalTransitionData(ERHIPipeline                                InSrcPipelines,
										   ERHIPipeline                                InDstPipelines,
										   ERHITransitionCreateFlags                   InCreateFlags,
										   TArrayView<const FRHITransitionInfo>        InInfos,
										   TArrayView<const FRHITransientAliasingInfo> InAliasingInfos)
{
	SrcPipelines   = InSrcPipelines;
	DstPipelines   = InDstPipelines;
	CreateFlags    = InCreateFlags;

	bCrossPipeline = (SrcPipelines != DstPipelines);

	Infos.Append(InInfos.GetData(), InInfos.Num());
	AliasingInfos.Append(InAliasingInfos.GetData(), InAliasingInfos.Num());
}

bool FMetalTransitionData::ComputeStages(IRHIComputeContext& Context, bool bIsMetal4, MTL::Stages& OutSrcStages, MTL::Stages& OutDstStages, bool& bOutHasUAVAccess) const
{
	OutSrcStages     = 0;
	OutDstStages     = 0;
	bOutHasUAVAccess = false;

	bool bHasStageWork = false;

	// bIsMetal4: Metal 4 orders one-sided UAV<->SRV via its stage barrier, so it only needs the compute
	// memoryBarrier for a UAV->UAV RMW. Metal 3's stage barriers are no-ops, so any UAV producer read later
	// (e.g. the SkyAtmosphere Transmittance UAV write consumed as an SRV by MultiScattering) needs the
	// memoryBarrier too, else the read races the write under concurrent dispatch.

	for (const FRHITransitionInfo& Info : Infos)
	{
		if (!Info.Resource || Info.AccessAfter == ERHIAccess::Discard)
		{
			continue;
		}

		// Resolve Unknown/Discard before-state to the resource's tracked access, as D3D12/Vulkan do.
		const UE::RHICore::FResourceState State(Context, SrcPipelines, DstPipelines, Info);

		const bool bBeforeUAV = EnumHasAnyFlags(State.AccessBefore, ERHIAccess::UAVMask);
		const bool bAfterUAV  = EnumHasAnyFlags(State.AccessAfter,  ERHIAccess::UAVMask);
		const bool bIsUAVToUAV = bBeforeUAV && bAfterUAV;
		bOutHasUAVAccess |= bIsMetal4 ? bIsUAVToUAV : (bBeforeUAV || bAfterUAV);

		// Skip no-op transitions. UAV->UAV is excluded above so its stages still contribute.
		if (State.AccessBefore == State.AccessAfter && !bIsUAVToUAV)
		{
			continue;
		}

		OutSrcStages |= GetMetalStagesForAccess(State.AccessBefore);
		OutDstStages |= GetMetalStagesForAccess(State.AccessAfter);
		bHasStageWork = true;

		checkSlow(Info.Type == FRHITransitionInfo::EType::Texture ||
				  Info.Type == FRHITransitionInfo::EType::Buffer  ||
				  Info.Type == FRHITransitionInfo::EType::UAV     ||
				  Info.Type == FRHITransitionInfo::EType::BVH);
	}

	// Conservative fallback for the transient-aliasing barrier, which reads DstStages even with no
	// state change. Never reached while bHasStageWork is true.
	if (OutSrcStages == 0)
	{
		OutSrcStages = MTL::StageAll;
	}
	if (OutDstStages == 0)
	{
		OutDstStages = MTL::StageAll;
	}

	return bHasStageWork;
}

void FMetalTransitionData::GetBeginProducerStages(MTL::Stages& InOutAfterStages, MTL::Stages& InOutBeforeStages) const
{
	for (const FRHITransitionInfo& Info : Infos)
	{
		if (!Info.Resource)
		{
			continue;
		}

		const bool bIsUAVToUAV = EnumHasAnyFlags(Info.AccessBefore, ERHIAccess::UAVMask) && EnumHasAnyFlags(Info.AccessAfter, ERHIAccess::UAVMask);
		if (Info.AccessBefore == Info.AccessAfter && !bIsUAVToUAV)
		{
			continue;
		}

		InOutAfterStages  |= GetMetalStagesForAccess(Info.AccessBefore);
		// The next occupant of discarded (aliased) memory is unknown.
		InOutBeforeStages |= (Info.AccessAfter == ERHIAccess::Discard) ? MTL::StageAll : GetMetalStagesForAccess(Info.AccessAfter);
	}

	for (const FRHITransientAliasingInfo& AliasingInfo : AliasingInfos)
	{
		if (AliasingInfo.Action == FRHITransientAliasingInfo::EAction::Discard)
		{
			InOutAfterStages  |= MTL::StageAll;
			InOutBeforeStages |= MTL::StageAll;
		}
	}
}

template<typename TEnc>
void FMetalTransitionData::EndResourceTransitions(IRHIComputeContext& Context, TEnc& Encoder, MTL::Stages& UAVConsumerStages) const
{
	check(SrcPipelines == DstPipelines);

	MTL::Stages SrcStages, DstStages;
	bool bHasUAVAccess;
	const bool bHasStageWork = ComputeStages(Context, TEnc::bIsMetal4, SrcStages, DstStages, bHasUAVAccess);
	if (bHasUAVAccess)
	{
		UAVConsumerStages |= DstStages;
	}

	// Determine which stages the current encoder can actually use. Shared with the aliasing barrier below.
	MTL::Stages IntraPassStage = 0;
	if (Encoder.IsComputeCommandEncoderActive())
	{
		IntraPassStage = MTL::StageDispatch | MTL::StageBlit | MTL::StageAccelerationStructure;
	}
	else if (Encoder.IsBlitCommandEncoderActive())
	{
		IntraPassStage = MTL::StageBlit;
	}
	else if (Encoder.IsRenderCommandEncoderActive())
	{
		// Any graphics stage the render encoder can host.
		IntraPassStage = MTL::StageVertex | MTL::StageFragment | MTL::StageTile | MTL::StageObject | MTL::StageMesh;
	}

	// Resource-state barrier — only when an access actually changed.
	if (bHasStageWork)
	{
		// Only an intra-encoder hazard needs this barrier. If the producer stages don't intersect the
		// active encoder, the producer ran on a prior encoder and the consumer barrier below covers it.
		const MTL::Stages EffectiveSrcStages = SrcStages & IntraPassStage;
		if (EffectiveSrcStages != 0)
		{
			Encoder.SetIntraPassBarrier(EffectiveSrcStages, DstStages);

			// The consumer may land in a later encoder: the intra barrier dies with this encoder and the
			// consumer barrier below only orders against prior encoders — gate future encoders too.
			Encoder.EmitProducerBarrier(EffectiveSrcStages, DstStages);
		}

		// Consumer-side cross-encoder barrier. Gates this encoder's upcoming consumer stages against
		// any queue-wide producer from a prior, already-ended encoder.
		Encoder.EmitConsumerBarrier(SrcStages, DstStages);
	}

	// Transient aliasing: when RDG's transient allocator hands the same heap memory from one
	// resource to another, order the new resource's first use against the prior occupant's work.
	// Independent of the state barrier - a transition may carry only aliasing info.
	bool bHasAcquire = false;
	for (const FRHITransientAliasingInfo& AliasingInfo : AliasingInfos)
	{
		if (AliasingInfo.Action == FRHITransientAliasingInfo::EAction::Acquire)
		{
			bHasAcquire = true;
			break;
		}
	}

	if (bHasAcquire)
	{
		if (IntraPassStage)
		{
			Encoder.SetIntraPassBarrier(IntraPassStage, DstStages);
		}
		Encoder.EmitConsumerBarrier(MTL::StageAll, DstStages);
	}
}

template void FMetalTransitionData::EndResourceTransitions<FMetal3CommandEncoder>(IRHIComputeContext&, FMetal3CommandEncoder&, MTL::Stages&) const;
template void FMetalTransitionData::EndResourceTransitions<FMetal4CommandEncoder>(IRHIComputeContext&, FMetal4CommandEncoder&, MTL::Stages&) const;

template<typename TEnc>
void TMetalRHICommandContext<TEnc>::RHIBeginTransitions(TArrayView<const FRHITransition*> Transitions)
{
	if constexpr (TEnc::bIsMetal4)
	{
		// The End's consumer barrier only gates the encoder it lands on, and under parallel translate
		// that may be a context with no encoder at all. A producer barrier here, on the producer's
		// encoder, gates every later encoder on the queue in submission order.
		MTL::Stages AfterStages = 0;
		MTL::Stages BeforeStages = 0;
		for (const FRHITransition* Transition : Transitions)
		{
			Transition->GetPrivateData<FMetalTransitionData>()->GetBeginProducerStages(AfterStages, BeforeStages);
		}

		if (AfterStages != 0 && BeforeStages != 0)
		{
			Encoder.EmitBeginTransitionProducerBarrier(AfterStages, BeforeStages);
		}
	}
}

template<typename TEnc>
void TMetalRHICommandContext<TEnc>::RHIEndTransitions(TArrayView<const FRHITransition*> Transitions)
{
	MTL_SCOPED_AUTORELEASE_POOL;

	MTL::Stages UAVConsumerStages = 0;

	for (auto Transition : Transitions)
	{
		Transition->GetPrivateData<FMetalTransitionData>()->EndResourceTransitions(*this, Encoder, UAVConsumerStages);
	}

	if (UAVConsumerStages != 0)
	{
		InsertComputeMemoryBarrier(UAVConsumerStages);
	}
}

template<typename TEnc>
void TMetalRHICommandContext<TEnc>::InsertComputeMemoryBarrier(MTL::Stages ConsumerStages)
{
	MTL_SCOPED_AUTORELEASE_POOL;

	if (Encoder.IsComputeCommandEncoderActive())
	{
		if constexpr (TEnc::bIsMetal4)
		{
			// Device visibility suffices for a UAV RMW (ResourceAlias is for aliased VAs); gate only the actual next-readers.
			// Same-encoder ordering is already handled by EndResourceTransitions' SetIntraPassBarrier; this adds the producer axis for future encoders.
			Encoder.EmitProducerBarrier(MTL::StageDispatch, ConsumerStages, /*bResourceAlias=*/false);
			Encoder.FlushBarriers();
		}
		else
		{
			Encoder.GetComputeCommandEncoder()->memoryBarrier(MTL::BarrierScopeBuffers | MTL::BarrierScopeTextures);
		}
	}
}

#define METAL_INSTANTIATE_CONTEXT_TRANSITIONS(TEnc) \
	template void TMetalRHICommandContext<TEnc>::RHIBeginTransitions(TArrayView<const FRHITransition*>); \
	template void TMetalRHICommandContext<TEnc>::RHIEndTransitions(TArrayView<const FRHITransition*>); \
	template void TMetalRHICommandContext<TEnc>::InsertComputeMemoryBarrier(MTL::Stages);

METAL_INSTANTIATE_CONTEXT_TRANSITIONS(FMetal3CommandEncoder)
METAL_INSTANTIATE_CONTEXT_TRANSITIONS(FMetal4CommandEncoder)
#undef METAL_INSTANTIATE_CONTEXT_TRANSITIONS
