// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

/*==============================================================================
	MetalTransitionData.h: Metal RHI Resource Transition Definitions.
==============================================================================*/

#pragma once

#include "MetalRHIPrivate.h"
#include "RHITransition.h"

//------------------------------------------------------------------------------

#pragma mark - Metal RHI Resource Transition Info Array Type Definition -


typedef TArray<FRHITransitionInfo, TInlineAllocator<4> > FMetalTransitionInfoArray;
typedef TArray<FRHITransientAliasingInfo, TInlineAllocator<4> > FMetalTransitionAliasingInfoArray;


//------------------------------------------------------------------------------

#pragma mark - Metal RHI Resource Transition Data Class -

class IRHIComputeContext;
class FMetalTransitionData
{
public:
	explicit FMetalTransitionData(ERHIPipeline                                  InSrcPipelines,
								  ERHIPipeline                                  InDstPipelines,
								  ERHITransitionCreateFlags                     InCreateFlags,
								  TArrayView<const FRHITransitionInfo>          InInfos,
								  TArrayView<const FRHITransientAliasingInfo>   InAliasingInfos);

	// The default destructor is sufficient.
	~FMetalTransitionData() = default;

	// Disallow default, copy and move constructors.
	FMetalTransitionData()                             = delete;
	FMetalTransitionData(const FMetalTransitionData&)  = delete;
	FMetalTransitionData(const FMetalTransitionData&&) = delete;

	// End resource transitions. Consumer-side cross-encoder barrier + collects UAV->UAV consumer stages.
	template<typename TEnc>
	void EndResourceTransitions(IRHIComputeContext& Context, TEnc& Encoder, MTL::Stages& UAVConsumerStages) const;

	// Accumulates the producer (after) and consumer (before) stages for a Begin-time producer barrier.
	void GetBeginProducerStages(MTL::Stages& InOutAfterStages, MTL::Stages& InOutBeforeStages) const;

	bool HasAliasingAcquire() const;

	// First use of transient memory: an aliasing acquire, or a state change out of Discard.
	bool HasFirstUseOfDiscardedMemory() const;

private:
	// True when the first-use barrier covers every change: each starts or ends in Discard, or is a same-access UAV->UAV.
	bool AllStateChangesFromDiscard() const;

	// Resolves access via UE::RHICore::FResourceState and accumulates the Metal stage masks. Returns
	// false when no info needs a resource-state barrier (all discard or no-op), so callers skip emission.
	bool ComputeStages(IRHIComputeContext& Context, bool bIsMetal4, MTL::Stages& OutSrcStages, MTL::Stages& OutDstStages, bool& bOutHasUAVAccess) const;

	ERHIPipeline                      SrcPipelines   = ERHIPipeline::Num;
	ERHIPipeline                      DstPipelines   = ERHIPipeline::Num;
	ERHITransitionCreateFlags         CreateFlags    = ERHITransitionCreateFlags::None;
	bool                              bCrossPipeline = false;
	FMetalTransitionInfoArray         Infos          = {};
	FMetalTransitionAliasingInfoArray AliasingInfos  = {};
};
