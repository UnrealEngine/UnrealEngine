// Copyright Epic Games, Inc. All Rights Reserved.

/*=============================================================================
	RHICommandList.inl: RHI Command List inline definitions.
=============================================================================*/

#pragma once

class FRHICommandListBase;
class FRHICommandListExecutor;
class FRHICommandListImmediate;
class FRHIResource;
class FScopedRHIThreadStaller;
struct FRHICommandBase;

FORCEINLINE_DEBUGGABLE bool FRHICommandListBase::IsImmediate() const
{
	return PersistentState.bImmediate;
}

FORCEINLINE_DEBUGGABLE FRHICommandListImmediate& FRHICommandListBase::GetAsImmediate()
{
	checkf(IsImmediate(), TEXT("This operation expects the immediate command list."));
	return static_cast<FRHICommandListImmediate&>(*this);
}

FORCEINLINE_DEBUGGABLE bool FRHICommandListBase::Bypass() const
{
#if CAN_TOGGLE_COMMAND_LIST_BYPASS
	return GRHICommandList.Bypass() && IsImmediate();
#else
	return false;
#endif
}

FORCEINLINE_DEBUGGABLE FScopedRHIThreadStaller::FScopedRHIThreadStaller(class FRHICommandListImmediate& InImmed, bool bDoStall)
	: Immed(nullptr)
{
	if (bDoStall && IsRunningRHIInSeparateThread())
	{
		check(IsInRenderingThread());
		if (InImmed.StallRHIThread())
		{
			Immed = &InImmed;
		}
	}
}

FORCEINLINE_DEBUGGABLE FScopedRHIThreadStaller::~FScopedRHIThreadStaller()
{
	if (Immed)
	{
		Immed->UnStallRHIThread();
	}
}

namespace PipelineStateCache
{
	/* Evicts unused state entries based on r.pso.evictiontime time. Called in RHICommandList::BeginFrame */
	extern RHI_API void FlushResources();
}

inline void FRHIComputeCommandList::SubmitCommandsHint()
{
	if (IsImmediate())
	{
		static_cast<FRHICommandListImmediate&>(*this).SubmitCommandsHint();
	}
}

// Helper class for traversing a FRHICommandList
class FRHICommandListIterator
{
public:
	FRHICommandListIterator(FRHICommandListBase& CmdList)
	{
		CmdPtr = CmdList.Root;
#if DO_CHECK
		NumCommands = 0;
		CmdListNumCommands = CmdList.NumCommands;
#endif
	}
	~FRHICommandListIterator()
	{
#if DO_CHECK
		checkf(CmdListNumCommands == NumCommands, TEXT("Missed %d Commands!"), CmdListNumCommands - NumCommands);
#endif
	}

	FORCEINLINE_DEBUGGABLE bool HasCommandsLeft() const
	{
		return !!CmdPtr;
	}

	FORCEINLINE_DEBUGGABLE FRHICommandBase* NextCommand()
	{
		FRHICommandBase* RHICmd = CmdPtr;
		CmdPtr = RHICmd->Next;
#if DO_CHECK
		NumCommands++;
#endif
		return RHICmd;
	}

private:
	FRHICommandBase* CmdPtr;

#if DO_CHECK
	uint32 NumCommands;
	uint32 CmdListNumCommands;
#endif
};

inline FRHICommandListScopedFence::FRHICommandListScopedFence(FRHICommandListBase& RHICmdList)
    : RHICmdList(RHICmdList)
    , Previous(RHICmdList.PersistentState.CurrentFenceScope)
{
    RHICmdList.PersistentState.CurrentFenceScope = this;
}

inline FRHICommandListScopedFence::~FRHICommandListScopedFence()
{
    if (bFenceRequested)
    {
        RHICmdList.PersistentState.CurrentFenceScope = nullptr;
        RHICmdList.RHIThreadFence(true);
    }

    RHICmdList.PersistentState.CurrentFenceScope = Previous;
}

inline FRHICommandListScopedPipelineGuard::FRHICommandListScopedPipelineGuard(FRHICommandListBase& RHICmdList)
	: RHICmdList(RHICmdList)
{
	if (RHICmdList.GetPipeline() == ERHIPipeline::None)
	{
		RHICmdList.SwitchPipeline(ERHIPipeline::Graphics);
		bPipelineSet = true;
	}
}

inline FRHICommandListScopedPipelineGuard::~FRHICommandListScopedPipelineGuard()
{
	if (bPipelineSet)
	{
		RHICmdList.SwitchPipeline(ERHIPipeline::None);
	}
}

inline FRHIResourceReplaceBatcher::~FRHIResourceReplaceBatcher()
{
	RHICmdList.ReplaceResources(MoveTemp(Infos));
}

#if WITH_RHI_BREADCRUMBS

	namespace UE::RHI::Breadcrumbs::Private
	{
		static inline FRHIComputeCommandList& GetRHICmdList(FRHIComputeCommandList& RHICmdList) { return RHICmdList; }
		static inline FRHIComputeCommandList& GetRHICmdList(IRHIComputeContext    & RHIContext) { return static_cast<FRHIComputeCommandList&>(RHIContext.GetExecutingCommandList()); }

		static inline FString GetSafeBreadcrumbPath(auto&& RHICmdList_Or_RHIContext)
		{
			FRHICommandListBase& RHICmdList = GetRHICmdList(RHICmdList_Or_RHIContext);
			FRHIBreadcrumbNode* Node = RHICmdList.GetCurrentBreadcrumbRef();
			return Node ? Node->GetFullPath() : TEXT("NoBreadcrumb");
		}
	}

	template <typename TDesc, typename... TValues>
	inline FRHIBreadcrumbNode* FRHIBreadcrumbAllocator::AllocBreadcrumb(TRHIBreadcrumbInitializer<TDesc, TValues...> const& Args)
	{
		TDesc const* Desc = std::get<0>(Args);
		if (!Desc)
		{
			return nullptr;
		}

		return std::apply([&](auto&&... Values)
		{
			return Alloc<UE::RHI::Breadcrumbs::Private::TRHIBreadcrumb<TDesc>>(*this, *Desc, std::forward<decltype(Values)>(Values)...);
		}, std::get<1>(Args));
	}

	template <typename TDesc, typename... TValues>
	inline FRHIBreadcrumbScope::FRHIBreadcrumbScope(FRHIComputeCommandList& RHICmdList, TRHIBreadcrumbInitializer<TDesc, TValues...>&& Args)
		: FRHIBreadcrumbScope(RHICmdList, RHICmdList.GetBreadcrumbAllocator().AllocBreadcrumb(Args))
	{}

	inline FRHIBreadcrumbScope::FRHIBreadcrumbScope(FRHIComputeCommandList& RHICmdList, FRHIBreadcrumbNode* Node)
		: RHICmdList(RHICmdList)
		, Node(Node)
	{
		if (Node)
		{
			Node->SetParent(RHICmdList.PersistentState.LocalBreadcrumb);
			RHICmdList.BeginBreadcrumbCPU(Node, true);

			for (ERHIPipeline Pipeline : MakeFlagsRange(RHICmdList.GetPipelines()))
			{
				RHICmdList.BeginBreadcrumbGPU(Node, Pipeline);
			}
		}
	}

	inline FRHIBreadcrumbScope::~FRHIBreadcrumbScope()
	{
		if (Node)
		{
			for (ERHIPipeline Pipeline : MakeFlagsRange(RHICmdList.GetPipelines()))
			{
				RHICmdList.EndBreadcrumbGPU(Node, Pipeline);
			}

			RHICmdList.EndBreadcrumbCPU(Node, true);
		}
	}

	template <typename TDesc, typename... TValues>
	inline FRHIBreadcrumbEventManual::FRHIBreadcrumbEventManual(FRHIComputeCommandList& RHICmdList, TRHIBreadcrumbInitializer<TDesc, TValues...>&& Args)
		: Node(RHICmdList.GetBreadcrumbAllocator().AllocBreadcrumb(Args))
	#if DO_CHECK
		, Pipeline(RHICmdList.GetPipeline())
		, ThreadId(FPlatformTLS::GetCurrentThreadId())
	#endif
	{
	#if DO_CHECK
		check(Pipeline != ERHIPipeline::None);
	#endif

		Node->SetParent(RHICmdList.PersistentState.LocalBreadcrumb);
		RHICmdList.BeginBreadcrumbCPU(Node.Get(), true);
		RHICmdList.BeginBreadcrumbGPU(Node.Get(), RHICmdList.GetPipeline());
	}

	inline void FRHIBreadcrumbEventManual::End(FRHIComputeCommandList& RHICmdList)
	{
		checkf(Node, TEXT("Manual breadcrumb was already ended."));
	#if DO_CHECK
		checkf(Pipeline == RHICmdList.GetPipeline(), TEXT("Manual breadcrumb was started and ended on different pipelines. Start: %s, End: %s")
			, *GetRHIPipelineName(Pipeline)
			, *GetRHIPipelineName(RHICmdList.GetPipeline())
		);

		checkf(ThreadId == FPlatformTLS::GetCurrentThreadId(), TEXT("Manual breadcrumbs must be started and ended on the same thread."));
	#endif

		RHICmdList.EndBreadcrumbGPU(Node.Get(), RHICmdList.GetPipeline());
		RHICmdList.EndBreadcrumbCPU(Node.Get(), true);
		Node = {};
	}

	inline FRHIBreadcrumbEventManual::~FRHIBreadcrumbEventManual()
	{
		checkf(!Node, TEXT("Manual breadcrumb was destructed before it was ended."));
	}

#endif // WITH_RHI_BREADCRUMBS

template <typename RHICmdListType, typename LAMBDA>
inline void TRHILambdaCommandMultiPipe<RHICmdListType, LAMBDA>::ExecuteAndDestruct(FRHICommandListBase& CmdList)
{
	TRACE_CPUPROFILER_EVENT_SCOPE_TEXT_ON_CHANNEL(Name, RHICommandsChannel);

	FRHIContextArray Contexts { InPlace, nullptr };
	for (ERHIPipeline Pipeline : MakeFlagsRange(Pipelines))
	{
		Contexts[Pipeline] = CmdList.Contexts[Pipeline];
		check(Contexts[Pipeline]);
	}

	// Static cast to enforce const type in lambda args
	Lambda(static_cast<FRHIContextArray const&>(Contexts));
	Lambda.~LAMBDA();
}

FORCEINLINE_DEBUGGABLE void FRHICommandListBase::UpdateTrackedAccessInPlace(TArrayView<const FRHITransition*> Transitions)
{
	check(Bypass());

	if (!NeedsAllPlanes())
	{
		return;
	}

	for (const FRHITransition* Transition : Transitions)
	{
		FRHITransitionCreateInfoData* TransitionCreateInfoData = Transition->CreationInfoData;
		if (TransitionCreateInfoData)
		{
			const ERHIPipeline SrcPipeline = TransitionCreateInfoData->SrcPipelines;
			const ERHIPipeline DestPipeline = TransitionCreateInfoData->DstPipelines;

			if (SrcPipeline != DestPipeline)
			{
				continue;
			}

			for (int32 i = 0; i < TransitionCreateInfoData->TransitionInfos.Num(); i++)
			{
				const FRHITransitionInfo& TransitionInfo = TransitionCreateInfoData->TransitionInfos[i];

				if ((TransitionInfo.Type == FRHITransitionInfo::EType::Buffer) && (GRHIGlobals.SupportImplicitBufferStateTracking))
				{
					// This RHI supports Buffers state tracking at platform level, so we don't need to track them
					continue;
				}

				FRHIViewableResource* TransitionViewableResource = GetViewableResource(TransitionInfo);
				if (TransitionViewableResource)
				{
					const bool bShouldSkipAfterState = ((EnumHasAnyFlags(TransitionInfo.Flags, EResourceTransitionFlags::IgnoreAfterState)) || (TransitionInfo.AccessAfter == ERHIAccess::Unknown));
					const bool bNeedUpdateAfterState = (bShouldSkipAfterState == false);

					if (bNeedUpdateAfterState)
					{
						TransitionViewableResource->TrackedAccess.SetSubresourceState(TransitionInfo, TransitionInfo.AccessAfter);
						TransitionViewableResource->TrackedAccess.CheckAllSubresourceSame();
					}
				}
			}

			Transition->CleanupInfoData();
		}
	}
}

FORCEINLINE_DEBUGGABLE void FRHICommandListBase::PatchTransitionsInPlace(FRHITransitionInfo* TransitionInfo, const ERHIPipeline SrcPipeline, const ERHIPipeline DestPipeline, bool bForceTrackingUpdate)
{
	if ((TransitionInfo->Type == FRHITransitionInfo::EType::Buffer) && (GRHIGlobals.SupportImplicitBufferStateTracking))
	{
		// This RHI supports Buffers state tracking at platform level, so we don't need to track them
		return;
	}

	const FRHISubresourceRange SubResourceIndex = *TransitionInfo;
	FRHIViewableResource* TransitionViewableResource = GetViewableResource(*TransitionInfo);

	// Both Unknown is not a supported case
	check(!((TransitionInfo->AccessBefore == ERHIAccess::Unknown) && (TransitionInfo->AccessAfter == ERHIAccess::Unknown)));
	// Discard to Unknown is not a supported case
	check(!((TransitionInfo->AccessBefore == ERHIAccess::Discard) && (TransitionInfo->AccessAfter == ERHIAccess::Unknown)));

	if (TransitionViewableResource)
	{
		// Some RHI will not transition to initial state on After = Discard when running on the Async queue
		bool bDiscardOnAsync = false;
		if (NeedsExtraTransitions())
		{
			if ((TransitionInfo->AccessAfter == ERHIAccess::Discard)
				&& ((SrcPipeline == ERHIPipeline::AsyncCompute) || (SrcPipeline == ERHIPipeline::All))
				&& (DestPipeline == ERHIPipeline::AsyncCompute))
			{
				bDiscardOnAsync = true;
			}
		}
		const bool bShouldSkipAfterState = ((EnumHasAnyFlags(TransitionInfo->Flags, EResourceTransitionFlags::IgnoreAfterState)) || (TransitionInfo->AccessAfter == ERHIAccess::Unknown));
		const bool bNeedUpdateAfterState = (bShouldSkipAfterState == false) && (bDiscardOnAsync == false);
		
		// Some RHI needs extra information on transition from Discard
		const bool bBeforeIsDiscard = NeedsExtraTransitions() && (TransitionInfo->AccessBefore == ERHIAccess::Discard);

		if (bBeforeIsDiscard)
		{
			TransitionInfo->DiscardAccessBefore = TransitionViewableResource->TrackedAccess.GetSubresourceState(SubResourceIndex);
		}
		else if (TransitionInfo->AccessBefore == ERHIAccess::Unknown)
		{
			TransitionInfo->AccessBefore = TransitionViewableResource->TrackedAccess.GetSubresourceState(SubResourceIndex);
		}
		else if (TransitionInfo->AccessAfter == ERHIAccess::Unknown)
		{
			TransitionInfo->AccessAfter = TransitionViewableResource->TrackedAccess.GetSubresourceState(SubResourceIndex);
		}

		// When NeedsAllPlanes is active, we might have a RenderPass querying TrackedAccess between the Begin/End if we remain on the Graphics pipe
		const bool bCanUpdate = (bForceTrackingUpdate || !NeedsAllPlanes() || 
			!EnumHasAnyFlags(SrcPipeline, ERHIPipeline::Graphics) || 
			!EnumHasAnyFlags(DestPipeline, ERHIPipeline::Graphics));
		if (bNeedUpdateAfterState && bCanUpdate)
		{
			TransitionViewableResource->TrackedAccess.SetSubresourceState(SubResourceIndex, TransitionInfo->AccessAfter);
			TransitionViewableResource->TrackedAccess.CheckAllSubresourceSame();
		}
		
		check(TransitionInfo->AccessBefore != ERHIAccess::Unknown);
		check(TransitionInfo->AccessAfter != ERHIAccess::Unknown);

		// Some RHI need all planes of a DepthStencil texture to transition
		if (NeedsAllPlanes() && (TransitionInfo->Type == FRHITransitionInfo::EType::Texture) && !SubResourceIndex.IsAllPlaneSlices())
		{
			// Only applies to texture formats with a stencil
			FRHITexture* Texture = (FRHITexture*)TransitionViewableResource;
			if (IsStencilFormat(TransitionInfo->Texture->GetDesc().Format))
			{
				// Set the OtherPlaneState for all single plane transitions, less work than tracking the set planes per subresource
				const FRHISubresourceRange OtherResourceIndex(
					SubResourceIndex.MipIndex,
					SubResourceIndex.ArraySlice,
					(SubResourceIndex.PlaneSlice == FRHISubresourceRange::kDepthPlaneSlice) ? FRHISubresourceRange::kStencilPlaneSlice : FRHISubresourceRange::kDepthPlaneSlice
				);

				TransitionInfo->OtherPlaneAccess = TransitionViewableResource->TrackedAccess.GetSubresourceState(OtherResourceIndex);
				TransitionInfo->Flags |= EResourceTransitionFlags::FillOtherPlaneState;
			}
		}
	}
}


FORCEINLINE_DEBUGGABLE void FRHICommandListBase::PatchTransitionsInPlace(TArrayView<const FRHITransition*> Transitions)
{
	check(Bypass());

	for (const FRHITransition* Transition : Transitions)
	{
		FRHITransitionCreateInfoData* TransitionCreateInfoData = Transition->CreationInfoData;
		if (TransitionCreateInfoData)
		{
			for (int32 i = 0; i < TransitionCreateInfoData->TransitionInfos.Num(); i++)
			{
				PatchTransitionsInPlace((FRHITransitionInfo*)&TransitionCreateInfoData->TransitionInfos[i], TransitionCreateInfoData->SrcPipelines, TransitionCreateInfoData->DstPipelines);
			}
		}
	}
}

FORCEINLINE_DEBUGGABLE void FRHICommandListBase::ResolveNopAccessInPlace(FRHIRenderPassInfo& InInfo)
{
	if (!InInfo.DepthStencilRenderTarget.ExclusiveDepthStencil.IsUsingDepth())
	{
		const FRHISubresourceRange SubResourceIndex(0, 0, FRHISubresourceRange::kDepthPlaneSlice);
		InInfo.NopAccess = InInfo.DepthStencilRenderTarget.DepthStencilTarget->TrackedAccess.GetSubresourceState(SubResourceIndex);
	}
	else if (!InInfo.DepthStencilRenderTarget.ExclusiveDepthStencil.IsUsingStencil())
	{
		const FRHISubresourceRange SubResourceIndex(0, 0, FRHISubresourceRange::kStencilPlaneSlice);
		InInfo.NopAccess = InInfo.DepthStencilRenderTarget.DepthStencilTarget->TrackedAccess.GetSubresourceState(SubResourceIndex);
	}
}

FORCEINLINE_DEBUGGABLE void FRHICommandListBase::TrackNopAccess(const FRHIRenderPassInfo& InInfo)
{
	checkSlow(NeedsAllPlanes());
	if (InInfo.DepthStencilRenderTarget.DepthStencilTarget)
	{
		ERHIAccess NopState = ERHIAccess::Unknown;

		if (ActiveTransitionContainer* TransitionArray = ActiveTransitions.Find(InInfo.DepthStencilRenderTarget.DepthStencilTarget))
		{
			for (const FRHITransitionInfo* TransitionInfo : *TransitionArray)
			{
				if (!InInfo.DepthStencilRenderTarget.ExclusiveDepthStencil.IsUsingDepth())
				{
					if (TransitionInfo->IsAllPlaneSlices() || TransitionInfo->PlaneSlice == FRHISubresourceRange::kDepthPlaneSlice)
					{
						NopState = TransitionInfo->AccessBefore;
						break;
					}
				}
				else if (!InInfo.DepthStencilRenderTarget.ExclusiveDepthStencil.IsUsingStencil())
				{
					if (TransitionInfo->IsAllPlaneSlices() || TransitionInfo->PlaneSlice == FRHISubresourceRange::kStencilPlaneSlice)
					{
						NopState = TransitionInfo->AccessBefore;
						break;
					}
				}
			}
		}

		if (NopState == ERHIAccess::Unknown)
		{
			TRHIResourceState<FRHICmdListBaseArrayAllocator>* TrackedResourceState = TrackedResources.Find(InInfo.DepthStencilRenderTarget.DepthStencilTarget);
			if (TrackedResourceState)
			{
				if (!InInfo.DepthStencilRenderTarget.ExclusiveDepthStencil.IsUsingDepth())
				{
					const FRHISubresourceRange SubResourceIndex(0, 0, FRHISubresourceRange::kDepthPlaneSlice);
					NopState = TrackedResourceState->GetSubresourceState(SubResourceIndex);
				}
				else if (!InInfo.DepthStencilRenderTarget.ExclusiveDepthStencil.IsUsingStencil())
				{
					const FRHISubresourceRange SubResourceIndex(0, 0, FRHISubresourceRange::kStencilPlaneSlice);
					NopState = TrackedResourceState->GetSubresourceState(SubResourceIndex);
				}
			}
		}

		// Note: even if the state is a valid state we cannot write into FRHIRenderPassInfo since we are recording the cmdlist
		RenderPassInfoToPatch.Push(FRenderPassPatchInfo((FRHIRenderPassInfo*)&InInfo, NopState));
	}
}
