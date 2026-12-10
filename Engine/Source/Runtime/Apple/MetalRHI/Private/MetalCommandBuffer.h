// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

/*=============================================================================
	MetalCommandBuffer.h: Metal RHI command buffer definitions.
=============================================================================*/

#pragma once

#include "MetalThirdParty.h"
#include "MetalResources.h"
#include "MetalShaderResources.h"
#include "RHIBreadcrumbs.h"
#include "MetalProfiler.h"
#include "MetalCommandQueue.h"
#include "MetalCommandTrace.h"
#include "Metal4TimestampPool.h"

class FMetalCommandBuffer
{
public:
	/** Metal 3 constructor */
	FMetalCommandBuffer(MTL::CommandBuffer* InCommandBuffer, FMetalCommandQueueBase& InQueue)
		: Queue(InQueue)
		, CommandBuffer(InCommandBuffer)
		, CommandAllocator(nullptr)
		, bIsMetal4(false)
		, EventStream(InQueue.GetProfilerQueue())
	{
		CommandBuffer->retain();
	}

	/** Metal 4 constructor. Takes ownership of InAllocator until it is taken back. */
	FMetalCommandBuffer(MTL4::CommandBuffer* InMetal4CommandBuffer, FMetalCommandQueueBase& InQueue,
		MTL4::CommandAllocator* InAllocator, uint64 InAllocatorFrameSignal)
		: Queue(InQueue)
		, CommandBuffer(reinterpret_cast<MTL::CommandBuffer*>(InMetal4CommandBuffer))
		, CommandAllocator(InAllocator)
		, RetirementAllocator(InAllocator)
		, AllocatorFrameSignal(InAllocatorFrameSignal)
#if METAL_DEBUG_OPTIONS
		, TraceAllocator(InAllocator)
#endif
		, bIsMetal4(true)
		, EventStream(InQueue.GetProfilerQueue())
	{
	}

	~FMetalCommandBuffer();

	FORCEINLINE MTL::CommandBuffer*& GetMTLCmdBuffer() { return CommandBuffer; }

	/** Get the Metal 4 command buffer (only valid if bIsMetal4 is true) */
	FORCEINLINE MTL4::CommandBuffer* GetMTL4CmdBuffer()
	{
		check(bIsMetal4);
		return reinterpret_cast<MTL4::CommandBuffer*>(CommandBuffer);
	}

	/** Check if this is a Metal 4 command buffer */
	FORCEINLINE bool IsMetal4() const { return bIsMetal4; }

	/**
	 * End the command buffer. Idempotent: encoder-owned buffers end at record time, the rest at
	 * commit, and ending twice would touch an allocator already reissued.
	 */
	FORCEINLINE void EndMetal4CommandBuffer()
	{
		check(bIsMetal4);

		if (bCommandBufferEnded)
		{
			return;
		}

		GetMTL4CmdBuffer()->endCommandBuffer();
		bCommandBufferEnded = true;

		// Otherwise the allocator stays with this buffer until it is destroyed after completion: starting
		// another command buffer on it while this one is in flight strands a kernel-command chunk.
		if (MetalCommandAllocatorSameFrameReuse())
		{
			static_cast<FMetal4CommandQueue&>(Queue).ReleaseForSameFrameReuse(TakeAllocator());
		}
	}

#if WITH_RHI_BREADCRUMBS
	void BeginBreadcrumb(FMetalBreadcrumbInstance* Instance)
	{
		FMetalBreadcrumbTrackerObject TrackerObject;
		TrackerObject.Type = EMetalBreadcrumbTrackerType::Begin;
		TrackerObject.CmdBuffer = this;
		TrackerObject.Instance = Instance;
		BreadcrumbTrackerStream.Add(TrackerObject);
	}

	void EndBreadcrumb(FMetalBreadcrumbInstance* Instance)
	{
		FMetalBreadcrumbTrackerObject TrackerObject;
		TrackerObject.Type = EMetalBreadcrumbTrackerType::End;
		TrackerObject.CmdBuffer = this;
		TrackerObject.Instance = Instance;
		BreadcrumbTrackerStream.Add(TrackerObject);
	}
#endif
    
	void AddCounterSample(FMetalCounterSamplePtr CounterSample)
	{
		if(!CounterSample)
		{
			return;
		}
		
	#if WITH_RHI_BREADCRUMBS
		FMetalBreadcrumbTrackerObject TrackerObject;
		TrackerObject.Type = EMetalBreadcrumbTrackerType::Encode;
		TrackerObject.CmdBuffer = this;
		TrackerObject.CounterSample = CounterSample;
		BreadcrumbTrackerStream.Add(TrackerObject);
	#endif
		
		CounterSamples.Add(CounterSample);
	}

	// Metal 4 only: queue a timestamp query for resolve after this CB completes. Returns its index.
	int32 AddTimestampQuery(const FMetal4TimestampQuery& Query)
	{
		return Metal4TimestampQueries.Add(Query);
	}

	// Metal 4 only: point a recorded placeholder at the query it borrows its value from.
	void SetTimestampQueryAlias(int32 PlaceholderIndex, int32 SourceIndex)
	{
		check(!Metal4TimestampQueries[PlaceholderIndex].Heap);
		Metal4TimestampQueries[PlaceholderIndex].Index = uint32(SourceIndex);
	}

	void SetBeginWorkTimestamp(uint64_t* Timestamp)
	{
		BeginWorkTimestamp = Timestamp;
	}
	
	void SetEndWorkTimestamp(uint64_t* Timestamp)
	{
		EndWorkTimestamp = Timestamp;
	}

	template <typename TEventType, typename... TArgs>
	TEventType& EmplaceProfilerEvent(TArgs&&... Args)
	{
		TEventType& Data = EventStream.Emplace<TEventType>(Forward<TArgs>(Args)...);

		if constexpr (std::is_same_v<UE::RHI::GPUProfiler::FEvent::FBeginWork, TEventType>)
		{
			// Store BeginEvents in a separate array as the CPUTimestamp field needs updating at submit time.
			BeginEvents.Add(&Data);
		}
		
		return Data;
	}
	
	void FlushProfilerEvents(UE::RHI::GPUProfiler::FEventStream& Destination, uint64 CPUTimestamp)
	{
		for (UE::RHI::GPUProfiler::FEvent::FBeginWork* BeginEvent : BeginEvents)
		{
			BeginEvent->CPUTimestamp = CPUTimestamp;
		}
		BeginEvents.Reset();
		Destination.Append(MoveTemp(EventStream));
	}

	bool IsFeedbackFinished()
	{
		// Acquire load: pairs with release store in MarkFeedbackFinished so GPU-callback writes are visible after this returns true.
		return bFeedbackFinished.load(std::memory_order_acquire);
	}
	
	void MarkFeedbackFinished()
	{
		// Release store: publishes all prior GPU-callback writes to threads that acquire-load bFeedbackFinished.
		bFeedbackFinished.store(true, std::memory_order_release);
	}

	/**
	 * Register a callback to be invoked when this command buffer completes.
	 */
	void AddCompletedHandler(MetalCommandBufferCompletionCallback Callback)
	{
		CompletionCallbacks.Add(MoveTemp(Callback));
	}

	/** Get access to callbacks for invocation by the queue */
	const TArray<MetalCommandBufferCompletionCallback>& GetCompletionCallbacks() const
	{
		return CompletionCallbacks;
	}

	/**
	 * Register an event to be signaled when this command buffer commits.
	 * For Metal 3: encodeSignalEvent is called on the command buffer
	 * For Metal 4: signalEvent is called on the command queue
	 */
	void AddSignalEvent(MTL::Event* Event, uint64 Value)
	{
		EventsToSignal.Add(TPair<MTL::Event*, uint64>(Event, Value));
	}

	/**
	 * Register an event to wait on before this command buffer executes.
	 * For Metal 3: encodeWait is called on the command buffer
	 * For Metal 4: wait is called on the command queue
	 */
	void AddWaitEvent(MTL::Event* Event, uint64 Value)
	{
		EventsToWait.Add(TPair<MTL::Event*, uint64>(Event, Value));
	}

	/**
	 * Register a shared event to be signaled when this command buffer commits.
	 */
	void AddSignalSharedEvent(MTL::SharedEvent* Event, uint64 Value)
	{
		SharedEventsToSignal.Add(TPair<MTL::SharedEvent*, uint64>(Event, Value));
	}

	/**
	 * Register a shared event to wait on before this command buffer executes.
	 */
	void AddWaitSharedEvent(MTL::SharedEvent* Event, uint64 Value)
	{
		SharedEventsToWait.Add(TPair<MTL::SharedEvent*, uint64>(Event, Value));
	}

	/** Get events to signal for invocation by the queue */
	const TArray<TPair<MTL::Event*, uint64>>& GetEventsToSignal() const
	{
		return EventsToSignal;
	}

	/** Get events to wait on for invocation by the queue */
	const TArray<TPair<MTL::Event*, uint64>>& GetEventsToWait() const
	{
		return EventsToWait;
	}

	/** Get shared events to signal for invocation by the queue */
	const TArray<TPair<MTL::SharedEvent*, uint64>>& GetSharedEventsToSignal() const
	{
		return SharedEventsToSignal;
	}

	/** Get shared events to wait on for invocation by the queue */
	const TArray<TPair<MTL::SharedEvent*, uint64>>& GetSharedEventsToWait() const
	{
		return SharedEventsToWait;
	}

	/** A drawable queued for presentation, with an optional minimum on-screen duration
	 *  for the previous frame (iOS present pacing). Duration 0 => plain present(). */
	struct FPresentableDrawable
	{
		NS::SharedPtr<CA::MetalDrawable> Drawable;   // CB owns its retain
		double MinPresentDuration = 0.0;             // seconds; 0 => present()
	};

	/**
	 * Add a drawable to be presented when this command buffer is committed.
	 */
	void AddDrawable(CA::MetalDrawable* Drawable, double MinPresentDuration = 0.0)
	{
		Drawables.Add(FPresentableDrawable{ NS::RetainPtr(Drawable), MinPresentDuration });   // RetainPtr retains; CB owns this ref
	}

	/** Get drawables to present for invocation by the queue */
	const TArray<FPresentableDrawable>& GetDrawables() const
	{
		return Drawables;
	}

#if METAL_DEBUG_OPTIONS
	/**
	 * Add a trace entry to this command buffer's trace log.
	 * Called by METAL_TRACE_CMD macros to record command execution.
	 */
	void AddTraceEntry(const FMetalTraceEntry& Entry);

	/**
	 * Called when beginning a new encoder to update trace context.
	 * @param EncoderType The type of encoder being started
	 * @param EncoderName Optional name describing the encoder's purpose (e.g., "RHIBeginRenderPass", "CopyBuffer")
	 */
	void TraceBeginEncoder(EMetalTraceEncoderType EncoderType, const TCHAR* EncoderName = nullptr);

	/**
	 * Called when ending an encoder to update trace context.
	 */
	void TraceEndEncoder();

	/**
	 * Get the command trace as a formatted string for logging.
	 * @return Human-readable trace log
	 */
	FString GetTraceLog() const;

	/** cb/allocator/frame identity line, prefixed to a dumped trace. */
	FString GetTraceIdentity() const;

	/**
	 * Get read-only access to the command trace entries.
	 * @return Array of trace entries
	 */
	const TArray<FMetalTraceEntry>& GetCommandTrace() const { return CommandTrace; }

	/**
	 * Get the current trace sequence number.
	 * @return Current sequence number
	 */
	uint32 GetTraceSequenceNumber() const { return TraceSequenceNumber; }
#endif // METAL_DEBUG_OPTIONS

private:
	/** Relinquish the Metal 4 allocator, or nullptr if it has already been handed back. */
	FORCEINLINE MTL4::CommandAllocator* TakeAllocator()
	{
		MTL4::CommandAllocator* Result = CommandAllocator;
		CommandAllocator = nullptr;
		return Result;
	}

	FMetalCommandQueueBase& Queue;
	MTL::CommandBuffer* CommandBuffer;

	// Metal 4 only. An allocator services one command buffer at a time, so this is never shared
	// with another that is still open.
	MTL4::CommandAllocator* CommandAllocator;

	// The allocator this buffer was created on, kept after CommandAllocator is handed back so the
	// pool can count the buffer as retired once it is destroyed after GPU completion.
	MTL4::CommandAllocator* RetirementAllocator = nullptr;

	uint64 AllocatorFrameSignal = 0;

#if METAL_DEBUG_OPTIONS
	// CommandAllocator is nulled once handed back, so keep a copy for the fault dump.
	const void* TraceAllocator = nullptr;
#endif
	bool bCommandBufferEnded = false;

	std::atomic<bool> bFeedbackFinished = false;

	bool bIsMetal4;

	/** Callbacks to invoke when this command buffer completes */
	TArray<MetalCommandBufferCompletionCallback> CompletionCallbacks;

	/** Events to signal when this command buffer is committed */
	TArray<TPair<MTL::Event*, uint64>> EventsToSignal;

	/** Events to wait on before this command buffer executes */
	TArray<TPair<MTL::Event*, uint64>> EventsToWait;

	/** SharedEvents to signal when this command buffer is committed (for cross-process sync) */
	TArray<TPair<MTL::SharedEvent*, uint64>> SharedEventsToSignal;

	/** SharedEvents to wait on before this command buffer executes */
	TArray<TPair<MTL::SharedEvent*, uint64>> SharedEventsToWait;

	/** Drawables to present when this command buffer is committed (Metal 4).*/
	TArray<FPresentableDrawable> Drawables;

#if METAL_DEBUG_OPTIONS
	/** Command trace entries for debugging GPU errors */
	TArray<FMetalTraceEntry> CommandTrace;

	/** Current sequence number for trace ordering */
	uint32 TraceSequenceNumber = 0;

	/** Current encoder index (incremented on each BeginXxxEncoding) */
	uint16 TraceEncoderIndex = 0;

	/** Current encoder type for trace context */
	EMetalTraceEncoderType TraceEncoderType = EMetalTraceEncoderType::None;
#endif // METAL_DEBUG_OPTIONS
	
public:
	TArray<FMetalRHIRenderQuery*> TimestampQueries;
	TArray<FMetalRHIRenderQuery*> OcclusionQueries;
	TArray<FMetalCounterSamplePtr> CounterSamples;
	TArray<FMetal4TimestampQuery> Metal4TimestampQueries;

	UE::RHI::GPUProfiler::FEventStream EventStream;
	TArray<UE::RHI::GPUProfiler::FEvent::FBeginWork*, TInlineAllocator<8>> BeginEvents;
	
#if WITH_RHI_BREADCRUMBS
	TArray<FMetalBreadcrumbTrackerObject> BreadcrumbTrackerStream;

	// Last encoded breadcrumb end; bounds GPU progress once this command buffer completes.
	FRHIBreadcrumbNode* LastEndedBreadcrumb = nullptr;
#endif
	
	uint64_t* BeginWorkTimestamp = nullptr;
	uint64_t* EndWorkTimestamp = nullptr;

	/** GPU timing data - set by feedback/completion handlers */
	uint64 GPUTimeStart = 0;
	uint64 GPUTimeEnd = 0;

	/** Completion error (if any) - set by feedback/completion handlers. SharedPtr so the autoreleased error outlives the handler's pool. */
	NS::SharedPtr<NS::Error> CompletionError;
};
