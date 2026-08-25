// Copyright Epic Games, Inc. All Rights Reserved.

/*=============================================================================
	MetalCommandQueue.cpp: Metal command queue wrapper.
=============================================================================*/

#include "MetalCommandQueue.h"
#include "Apple/ScopeAutoreleasePool.h"
#include "MetalCommandBuffer.h"
#include "MetalDevice.h"
#include "MetalProfiler.h"
#include "MetalRHIPrivate.h"
#include "Misc/ConfigCacheIni.h"
#include "MetalDynamicRHI.h"

#if !UE_BUILD_SHIPPING
#import "MetalThirdParty.h"
#endif

FMetalCommandAllocatorPool::FMetalCommandAllocatorPool(FMetalDevice& InDevice)
	: Device(InDevice)
{
}

FMetalCommandAllocatorPool::~FMetalCommandAllocatorPool()
{
	FScopeLock Lock(&PoolLock);

	for (MTL4::CommandAllocator* Allocator : FreeAllocators)
	{
		if (Allocator)
		{
			Allocator->release();
		}
	}
	FreeAllocators.Empty();
}

MTL4::CommandAllocator* FMetalCommandAllocatorPool::AcquireAllocator()
{
	FScopeLock Lock(&PoolLock);

	if (FreeAllocators.Num() > 0)
	{
		MTL4::CommandAllocator* Allocator = FreeAllocators.Pop();
		Allocator->reset();
		return Allocator;
	}

	MTL4::CommandAllocatorDescriptor* Descriptor = MTL4::CommandAllocatorDescriptor::alloc()->init();
	check(Descriptor);

	NS::Error* Error = nullptr;
	MTL4::CommandAllocator* NewAllocator = Device.GetDevice()->newCommandAllocator(Descriptor, &Error);

	Descriptor->release();

	if (!NewAllocator)
	{
		UE_LOGF(LogMetal, Error, "Failed to create MTL4CommandAllocator: %ls",
			Error ? *NSStringToFString(Error->localizedDescription()) : TEXT("Unknown error"));
		return nullptr;
	}

	return NewAllocator;
}

void FMetalCommandAllocatorPool::ReleaseAllocator(MTL4::CommandAllocator* Allocator)
{
	if (!Allocator)
	{
		return;
	}

	FScopeLock Lock(&PoolLock);
	FreeAllocators.Add(Allocator);
}

FMetalTiming::FMetalTiming(FMetalCommandQueueBase& InQueue)
	: Queue(InQueue)
	, EventStream(Queue.GetProfilerQueue())
{
}

#pragma mark - Private C++ Statics -
NS::UInteger FMetalCommandQueueBase::PermittedOptions = 0;

bool GMetalCommandBufferDebuggingEnabled = 0;

#pragma mark - Public C++ Boilerplate -

FMetalCommandQueueBase::FMetalCommandQueueBase(FMetalDevice& MetalDevice, bool bInIsMetal4)
	: Device(MetalDevice)
	, bIsMetal4(bInIsMetal4)
	, RuntimeDebuggingLevel(EMetalDebugLevelOff)
{
	int32 MetalShaderVersion = 0;
#if PLATFORM_MAC
	const TCHAR* const Settings = TEXT("/Script/MacTargetPlatform.MacTargetSettings");
#else
	const TCHAR* const Settings = TEXT("/Script/IOSRuntimeSettings.IOSRuntimeSettings");
#endif
	GConfig->GetInt(Settings, TEXT("MetalLanguageVersion"), MetalShaderVersion, GEngineIni);

	MTL::LanguageVersion ShaderVersion = ValidateVersion(MetalShaderVersion);
	if(Device.IsShaderValidationEnabled() && ShaderVersion < MTL::LanguageVersion3_0)
	{
		UE_LOGF(LogMetal, Warning, "Shader validation is enabled, but ShaderVersion is less than 3.0, change MetalLanguageVersion to 3.0+ for Line/Trace info");
	}

#if PLATFORM_IOS
#if !PLATFORM_TVOS
	if (Device.GetDevice()->supportsFeatureSet(MTL::FeatureSet_iOS_GPUFamily4_v1))
	{
		// The below implies tile shaders which are necessary to order the draw calls and generate a buffer that shows what PSOs/draws ran on each tile.
#if UE_BUILD_SHIPPING || UE_BUILD_TEST
		GMetalCommandBufferDebuggingEnabled = UE::RHI::UseGPUCrashDebugging() || FParse::Param(FCommandLine::Get(), TEXT("metalgpudebug"));
#else
		GMetalCommandBufferDebuggingEnabled = true;
#endif
	}
#endif
#else // Assume that Mac & other platforms all support these from the start. They can diverge later.

#if UE_BUILD_SHIPPING || UE_BUILD_TEST
	GMetalCommandBufferDebuggingEnabled = UE::RHI::UseGPUCrashDebugging() || FParse::Param(FCommandLine::Get(),TEXT("metalgpudebug"));
#else
	GMetalCommandBufferDebuggingEnabled = true;
#endif
#endif

	PermittedOptions = 0;
	PermittedOptions |= MTL::ResourceCPUCacheModeDefaultCache;
	PermittedOptions |= MTL::ResourceCPUCacheModeWriteCombined;

	PermittedOptions |= MTL::ResourceStorageModeShared;
	PermittedOptions |= MTL::ResourceStorageModePrivate;
#if !PLATFORM_MAC
	PermittedOptions |= MTL::ResourceStorageModeMemoryless;
#endif
	if(Device.IsMetal4Device())
	{
		PermittedOptions |= MTL::ResourceHazardTrackingModeUntracked;	
	}
	PermittedOptions |= MTL::ResourceHazardTrackingModeTracked;

	SignalEvent.MetalEvent = Device.GetDevice()->newSharedEvent();
	CompletionListener = MTL::SharedEventListener::alloc()->init();
}

FMetalCommandQueueBase::~FMetalCommandQueueBase()
{
	SignalEvent.MetalEvent->release();
	CompletionListener->release();
}

MTL::ResourceOptions FMetalCommandQueueBase::GetCompatibleResourceOptions(MTL::ResourceOptions Options)
{
	return (MTL::ResourceOptions)(Options & PermittedOptions);
}

UE::RHI::GPUProfiler::FQueue FMetalCommandQueueBase::GetProfilerQueue() const
{
	UE::RHI::GPUProfiler::FQueue Queue;
	Queue.GPU = 0;
	Queue.Index = 0;

	// TODO - Carl: Multiple queues
	Queue.Type = UE::RHI::GPUProfiler::FQueue::EType::Graphics;

	return Queue;
}

FMetal3CommandQueue::FMetal3CommandQueue(FMetalDevice& MetalDevice, uint32 MaxNumCommandBuffers)
	: FMetalCommandQueueBase(MetalDevice, false)
{
	if(MaxNumCommandBuffers == 0)
	{
		CommandQueue = Device.GetDevice()->newCommandQueue();
	}
	else
	{
		CommandQueue = Device.GetDevice()->newCommandQueue(MaxNumCommandBuffers);
	}
	check(CommandQueue);
}

FMetal3CommandQueue::~FMetal3CommandQueue()
{
	if (CommandQueue)
	{
		CommandQueue->release();
		CommandQueue = nullptr;
	}
}

FMetalCommandBuffer* FMetal3CommandQueue::CreateCommandBuffer()
{
	MTL_SCOPED_AUTORELEASE_POOL;

#if PLATFORM_MAC
	static bool bUnretainedRefs = FParse::Param(FCommandLine::Get(),TEXT("metalunretained"))
	|| !FParse::Param(FCommandLine::Get(),TEXT("metalretainrefs"));
#else
	static bool bUnretainedRefs = !FParse::Param(FCommandLine::Get(),TEXT("metalretainrefs"));
#endif

	MTL::CommandBufferDescriptor* CmdBufferDesc = MTL::CommandBufferDescriptor::alloc()->init();
	check(CmdBufferDesc);

	CmdBufferDesc->setRetainedReferences(!bUnretainedRefs);
	CmdBufferDesc->setErrorOptions(GMetalCommandBufferDebuggingEnabled ? MTL::CommandBufferErrorOptionEncoderExecutionStatus : MTL::CommandBufferErrorOptionNone);

	MTL::CommandBuffer* CmdBuffer = CommandQueue->commandBuffer(CmdBufferDesc);
	FMetalCommandBuffer* CommandBuffer = new FMetalCommandBuffer(CmdBuffer, *this);

	CmdBufferDesc->release();

	METAL_TRACE_CMD_SIMPLE(CommandBuffer, CommandBufferCreate);

	INC_DWORD_STAT(STAT_MetalCommandBufferCreatedPerFrame);
	return CommandBuffer;
}

void FMetal3CommandQueue::CommitCommandBuffer(FMetalCommandBuffer* CommandBuffer)
{
	check(CommandBuffer);

	METAL_TRACE_CMD_SIMPLE(CommandBuffer, CommandBufferCommit);

	INC_DWORD_STAT(STAT_MetalCommandBufferCommittedPerFrame);

	// Encode wait events before any work (GPU waits before executing)
	for (const auto& [Event, Value] : CommandBuffer->GetEventsToWait())
	{
		CommandBuffer->GetMTLCmdBuffer()->encodeWait(Event, Value);
	}
	for (const auto& [Event, Value] : CommandBuffer->GetSharedEventsToWait())
	{
		CommandBuffer->GetMTLCmdBuffer()->encodeWait(Event, Value);
	}

	// Encode signal events after all work (signaled after GPU work completes)
	for (const auto& [Event, Value] : CommandBuffer->GetEventsToSignal())
	{
		CommandBuffer->GetMTLCmdBuffer()->encodeSignalEvent(Event, Value);
	}
	for (const auto& [Event, Value] : CommandBuffer->GetSharedEventsToSignal())
	{
		CommandBuffer->GetMTLCmdBuffer()->encodeSignalEvent(Event, Value);
	}

	// MarkFeedbackFinished reports the CPU completion notification, which ProcessInterruptQueue waits
	// on before resolving: Metal 3 GPUStartTime/EndTime and shared-storage counter samples are only
	// valid once it fires. Completion callbacks run in ProcessPendingCommandBuffers after that gate.
	MTL::HandlerFunction FeedbackHandler = [CommandBuffer](MTL::CommandBuffer* MTLCommandBuffer)
	{
		if(MTLCommandBuffer->error())
		{
			CommandBuffer->CompletionError = NS::RetainPtr(MTLCommandBuffer->error());
			if(MTLCommandBuffer->status() != MTL::CommandBufferStatusError)
			{
				FMetalCommandQueueBase::HandleMetalCommandBufferFailure(MTLCommandBuffer->error(), CommandBuffer);
			}
		}

		CommandBuffer->MarkFeedbackFinished();
	};

	CommandBuffer->GetMTLCmdBuffer()->addCompletedHandler(FeedbackHandler);

	CommandBuffer->GetMTLCmdBuffer()->commit();

	// Wait for completion when debugging command-buffers.
	if (RuntimeDebuggingLevel >= EMetalDebugLevelWaitForComplete)
	{
		CommandBuffer->GetMTLCmdBuffer()->waitUntilCompleted();
	}
}

void FMetal3CommandQueue::InsertDebugCaptureBoundary()
{
	CommandQueue->insertDebugCaptureBoundary();
}

FMetal4CommandQueue::FMetal4CommandQueue(FMetalDevice& MetalDevice)
	: FMetalCommandQueueBase(MetalDevice, true)
	, AllocatorPool(MetalDevice)
{
	MTL::ResidencySetDescriptor* ResidencySetDesc = MTL::ResidencySetDescriptor::alloc()->init();

	ResidencySetDesc->setLabel(NS::String::string("Global Residency Set", NS::UTF8StringEncoding));

	NS::Error* Error = nullptr;
	ResidencySet = NS::TransferPtr(Device.GetDevice()->newResidencySet(ResidencySetDesc, &Error));
	
	UE_CLOGF((ResidencySet.get() == nullptr), LogMetal, Fatal, "Failed to create residency set:\n\n %ls\n\n", Error ? *NSStringToFString(Error->localizedDescription()) : TEXT("Unknown error"));
	
	CommandQueue = Device.GetDevice()->newMTL4CommandQueue();
	CommandQueue->addResidencySet(ResidencySet.get());
}

FMetal4CommandQueue::~FMetal4CommandQueue()
{
	if (CommandQueue)
	{
		CommandQueue->release();
		CommandQueue = nullptr;
	}
	
	{
		FScopeLock PendingLock(&ResidencyPendingLock);
		PendingResidencyChanges.Reset();
	}

	if (ResidencySet)
	{
		FScopeLock Lock(&ResidencySetLock);
		ResidencySet->removeAllAllocations();
	}
}

FMetalCommandBuffer* FMetal4CommandQueue::CreateCommandBuffer()
{
	MTL4::CommandAllocator* Allocator = AllocatorPool.AcquireAllocator();
	if (!Allocator)
	{
		return nullptr;
	}

	MTL4::CommandBuffer* Metal4CmdBuffer = Device.GetDevice()->newCommandBuffer();
	if (!Metal4CmdBuffer)
	{
		AllocatorPool.ReleaseAllocator(Allocator);
		return nullptr;
	}

	Metal4CmdBuffer->beginCommandBuffer(Allocator);
	
	FMetalCommandBuffer* CommandBuffer = new FMetalCommandBuffer(Metal4CmdBuffer, Allocator, *this);

	METAL_TRACE_CMD_SIMPLE(CommandBuffer, CommandBufferCreate);

	INC_DWORD_STAT(STAT_MetalCommandBufferCreatedPerFrame);
	return CommandBuffer;
}

void FMetal4CommandQueue::WaitForDrawable(CA::MetalDrawable* Drawable)
{
	CommandQueue->wait(Drawable);
}

void FMetal4CommandQueue::CommitCommandBuffer(FMetalCommandBuffer* CommandBuffer)
{
	check(CommandBuffer);
	check(CommandBuffer->IsMetal4());

	METAL_TRACE_CMD_SIMPLE(CommandBuffer, CommandBufferCommit);

	INC_DWORD_STAT(STAT_MetalCommandBufferCommittedPerFrame);

	// Wait on events via command queue before commit
	for (const auto& [Event, Value] : CommandBuffer->GetEventsToWait())
	{
		CommandQueue->wait(Event, Value);
	}
	for (const auto& [Event, Value] : CommandBuffer->GetSharedEventsToWait())
	{
		CommandQueue->wait(Event, Value);
	}

	MTL4::CommandBuffer* MTLCmdBuffer = CommandBuffer->GetMTL4CmdBuffer();

	// MarkFeedbackFinished reports the CPU completion notification, which ProcessInterruptQueue waits
	// on before resolving and freeing the CB. Completion callbacks run in ProcessPendingCommandBuffers.
	MTL4::CommitFeedbackHandlerFunction FeedbackHandler = [CommandBuffer](MTL4::CommitFeedback* Feedback)
	{
		if(Feedback->error())
		{
			CommandBuffer->CompletionError = NS::RetainPtr(Feedback->error());
			if(Feedback->error()->code() != MTL4::CommandQueueErrorNone)
			{
				FMetalCommandQueueBase::HandleMetal4CommandQueueError(Feedback->error(), CommandBuffer);
			}
		}

		CommandBuffer->MarkFeedbackFinished();
	};

	// commit() consumes the options during the call (feedback handler blocks are copied by the
	// framework), so scope-end release is safe — same pattern as CommitCommandBufferBatch.
	NS::SharedPtr<MTL4::CommitOptions> CommitOptions = NS::TransferPtr(MTL4::CommitOptions::alloc()->init());
	CommitOptions->addFeedbackHandler(FeedbackHandler);

	MTLCmdBuffer->endCommandBuffer();

	FlushResidencyChanges();

	CommandQueue->commit(&MTLCmdBuffer, 1, CommitOptions.get());

	// Signal and present drawables AFTER commit so the drawable's "ready for present" signal is
	// recorded on the queue's submission timeline behind this command buffer's GPU work.
	for (const FMetalCommandBuffer::FPresentableDrawable& Presentable : CommandBuffer->GetDrawables())
	{
		CommandQueue->signalDrawable(Presentable.Drawable.get());
		if (Presentable.MinPresentDuration > 0.0)
		{
			Presentable.Drawable->presentAfterMinimumDuration(Presentable.MinPresentDuration);
		}
		else
		{
			Presentable.Drawable->present();
		}
	}

	for (const auto& [Event, Value] : CommandBuffer->GetEventsToSignal())
	{
		CommandQueue->signalEvent(Event, Value);
	}
	for (const auto& [Event, Value] : CommandBuffer->GetSharedEventsToSignal())
	{
		CommandQueue->signalEvent(Event, Value);
	}
}

void FMetal4CommandQueue::CommitCommandBufferBatch(TConstArrayView<FMetalCommandBuffer*> CommandBuffers)
{
	check(CommandBuffers.Num() > 0);

	for (FMetalCommandBuffer* CB : CommandBuffers)
	{
		check(CB);
		check(CB->IsMetal4());
		METAL_TRACE_CMD_SIMPLE(CB, CommandBufferCommit);
		INC_DWORD_STAT(STAT_MetalCommandBufferCommittedPerFrame);
	}

	for (FMetalCommandBuffer* CB : CommandBuffers)
	{
		for (const auto& [Event, Value] : CB->GetEventsToWait())
		{
			CommandQueue->wait(Event, Value);
		}
		for (const auto& [Event, Value] : CB->GetSharedEventsToWait())
		{
			CommandQueue->wait(Event, Value);
		}
	}

	// End each CB and build the raw MTL4::CommandBuffer* array Metal expects.
	TArray<const MTL4::CommandBuffer*, TInlineAllocator<8>> RawCBs;
	RawCBs.Reserve(CommandBuffers.Num());
	for (FMetalCommandBuffer* CB : CommandBuffers)
	{
		CB->GetMTL4CmdBuffer()->endCommandBuffer();
		RawCBs.Add(CB->GetMTL4CmdBuffer());
	}

	// One CommitOptions + feedback handler shared across the whole batch.
	NS::SharedPtr<MTL4::CommitOptions> CommitOptions =
		NS::TransferPtr(MTL4::CommitOptions::alloc()->init());

	TArray<FMetalCommandBuffer*> CBsForHandler(CommandBuffers.GetData(), CommandBuffers.Num());

	MTL4::CommitFeedbackHandlerFunction FeedbackHandler =
		[CBsForHandler = MoveTemp(CBsForHandler)](MTL4::CommitFeedback* Feedback)
		{
			NS::Error* const ErrorPtr = Feedback->error();

			for (FMetalCommandBuffer* CB : CBsForHandler)
			{
				if (ErrorPtr)
				{
					CB->CompletionError = NS::RetainPtr(ErrorPtr);
					if (ErrorPtr->code() != MTL4::CommandQueueErrorNone)
					{
						FMetalCommandQueueBase::HandleMetal4CommandQueueError(ErrorPtr, CB);
					}
				}

				CB->MarkFeedbackFinished();
			}
		};
	CommitOptions->addFeedbackHandler(FeedbackHandler);

	FlushResidencyChanges();

	CommandQueue->commit(RawCBs.GetData(), RawCBs.Num(), CommitOptions.get());

	// Present per CB after commit.
	for (FMetalCommandBuffer* CB : CommandBuffers)
	{
		for (const FMetalCommandBuffer::FPresentableDrawable& Presentable : CB->GetDrawables())
		{
			CommandQueue->signalDrawable(Presentable.Drawable.get());
			if (Presentable.MinPresentDuration > 0.0)
			{
				Presentable.Drawable->presentAfterMinimumDuration(Presentable.MinPresentDuration);
			}
			else
			{
				Presentable.Drawable->present();
			}
		}
	}

	// Queue signals from every CB, in CB order
	for (FMetalCommandBuffer* CB : CommandBuffers)
	{
		for (const auto& [Event, Value] : CB->GetEventsToSignal())
		{
			CommandQueue->signalEvent(Event, Value);
		}
		for (const auto& [Event, Value] : CB->GetSharedEventsToSignal())
		{
			CommandQueue->signalEvent(Event, Value);
		}
	}
}

void FMetal4CommandQueue::InsertDebugCaptureBoundary()
{
	// Metal 4 doesn't use traditional command queues for debug capture
	// The capture is managed at the device level
}

void FMetal4CommandQueue::ReleaseAllocator(MTL4::CommandAllocator* Allocator)
{
	if (Allocator)
	{
		AllocatorPool.ReleaseAllocator(Allocator);
	}
}

void FMetal4CommandQueue::AddResidencyDeferredImpl(MTL::Allocation* Resource)
{
	FScopeLock PendingLock(&ResidencyPendingLock);
	PendingResidencyChanges.Add({ NS::RetainPtr(Resource), true });
}

void FMetal4CommandQueue::RemoveResidencyDeferredImpl(MTL::Allocation* Resource)
{
	FScopeLock PendingLock(&ResidencyPendingLock);
	PendingResidencyChanges.Add({ NS::RetainPtr(Resource), false });
}

void FMetal4CommandQueue::FlushResidencyChanges()
{
	TArray<FPendingResidencyChange> Changes;
	{
		FScopeLock PendingLock(&ResidencyPendingLock);
		if (PendingResidencyChanges.IsEmpty())
		{
			return;
		}
		Changes = MoveTemp(PendingResidencyChanges);
	}

	FScopeLock Lock(&ResidencySetLock);
	for (const FPendingResidencyChange& Change : Changes)
	{
		if (Change.bAdd)
		{
			ResidencySet->addAllocation(Change.Resource.get());
		}
		else
		{
			ResidencySet->removeAllocation(Change.Resource.get());
		}
	}
	ResidencySet->commit();
}

void FMetalCommandQueueBase::AddResidencyDeferred(MTL::Allocation* Resource)
{
	if (bIsMetal4)
	{
		static_cast<FMetal4CommandQueue*>(this)->AddResidencyDeferredImpl(Resource);
	}
}

void FMetalCommandQueueBase::RemoveResidencyDeferred(MTL::Allocation* Resource)
{
	if (bIsMetal4)
	{
		static_cast<FMetal4CommandQueue*>(this)->RemoveResidencyDeferredImpl(Resource);
	}
}
