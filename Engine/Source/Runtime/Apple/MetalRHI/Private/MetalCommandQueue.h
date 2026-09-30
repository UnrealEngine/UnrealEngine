// Copyright Epic Games, Inc. All Rights Reserved.

/*=============================================================================
	MetalCommandQueue.h: Metal RHI command queue and allocator pool definitions.
=============================================================================*/

#pragma once

#include "MetalRHIPrivate.h"
#include "MetalSubmission.h"
#include "RHI.h"
#include "RHIFeatureLevel.h"
#include "Containers/LockFreeList.h"
#include <atomic>

class FMetalCommandBuffer;
class FMetalDevice;
class FMetalCommandQueueBase;

/**
 * FMetalCommandAllocatorPool:
 *	Manages a pool of MTL4CommandAllocators for efficient reuse.
 *	Allocators can only be reused after the GPU has completed their commands.
 */
class FMetalCommandAllocatorPool
{
public:
	FMetalCommandAllocatorPool(FMetalDevice& InDevice);
	~FMetalCommandAllocatorPool();

	/**
	 * Acquire an allocator for recording commands.
	 * May create a new allocator if none are available.
	 */
	MTL4::CommandAllocator* AcquireAllocator();

	/**
	 * Release an allocator back to the pool after GPU completion.
	 * @param Allocator The allocator to release
	 */
	void ReleaseAllocator(MTL4::CommandAllocator* Allocator);

private:
	FMetalDevice& Device;

	FCriticalSection PoolLock;

	TArray<MTL4::CommandAllocator*> FreeAllocators;
};

class FMetalTiming
{
public:
	FMetalCommandQueueBase& Queue;

	// Timer calibration data
	uint64 GPUFrequency = 0, GPUTimestamp = 0;
	uint64 CPUFrequency = 0, CPUTimestamp = 0;

	UE::RHI::GPUProfiler::FEventStream EventStream;

	FMetalTiming(FMetalCommandQueueBase& Queue);
};

typedef TFunction<void(FMetalCommandBuffer*, uint64_t, uint64_t, NS::Error* Error)> MetalCommandBufferCompletionCallback;

/**
 * FMetalCommandQueueBase:
 *	Abstract base class for Metal command queues.
 *	Provides common functionality for both Metal 3 and Metal 4 implementations.
 */
class FMetalCommandQueueBase
{
public:
#pragma mark - Public C++ Boilerplate -

	/**
	 * Constructor
	 * @param Device The Metal device to create on.
	 */
	FMetalCommandQueueBase(FMetalDevice& Device, bool bInIsMetal4);

	/** Destructor */
	virtual ~FMetalCommandQueueBase();

#pragma mark - Public Command Buffer Mutators -

	/**
	 * Create a new command buffer.
	 * @return The new command buffer
	 */
	virtual FMetalCommandBuffer* CreateCommandBuffer() = 0;

	/**
	 * Commit the supplied command buffer immediately.
	 * @param CommandBuffer The command buffer to commit, must not be null
	 */
	virtual void CommitCommandBuffer(FMetalCommandBuffer* CommandBuffer) = 0;

	/**
	 * Commit multiple command buffers,  Metal 4 overrides this to submit atomically
	 */
	virtual void CommitCommandBufferBatch(TConstArrayView<FMetalCommandBuffer*> CommandBuffers)
	{
		for (FMetalCommandBuffer* CommandBuffer : CommandBuffers)
		{
			CommitCommandBuffer(CommandBuffer);
		}
	}

	/*
	 * Adds/removes a resource from the Metal4 MTL::ResidencySet (no-op on Metal 3). The commit is
	 * batched to the next queue submit rather than issued synchronously.
	 * Non-virtual: branches on bIsMetal4 to the Metal-4 impl (no-op on Metal 3).
	 */
	void AddResidencyDeferred(MTL::Allocation* Resource);
	void RemoveResidencyDeferred(MTL::Allocation* Resource);

	virtual void WaitForDrawable(CA::MetalDrawable* Drawable) {};

#pragma mark - Public Command Queue Accessors -

	/** @returns The command queue's native device. */
	FMetalDevice& GetDevice() { return Device; }

	/**
	 * @returns The native Metal command queue, or nullptr for Metal 4.
	 * Only FMetal3CommandQueue has a native command queue.
	 */
	virtual MTL::CommandQueue* GetQueue() { return nullptr; }

	/** Converts a Metal v1.1+ resource option to something valid on the current version. */
	static MTL::ResourceOptions GetCompatibleResourceOptions(MTL::ResourceOptions Options);

	/**
	* @param InFeature A specific Metal feature to check for.
	* @returns True if RHISupportsSeparateMSAAAndResolveTextures will be true.
	* Currently Mac only.
	*/
	static inline bool SupportsSeparateMSAAAndResolveTarget() { return (PLATFORM_MAC != 0 || GMaxRHIFeatureLevel >= ERHIFeatureLevel::SM5); }

	/** @returns True on UMA system; false otherwise.  */
	static inline bool IsUMASystem() { return IsRHIDeviceApple(); }

#pragma mark - Public Debug Support -

	/** Inserts a boundary that marks the end of a frame for the debug capture tool. */
	virtual void InsertDebugCaptureBoundary() = 0;

	struct : public TQueue<FMetalPayload*, EQueueMode::Mpsc>
	{
		FMetalPayload* Peek()
		{
			if (FMetalPayload** Result = TQueue::Peek())
			{
				return *Result;
			}

			return nullptr;
		}
	} PendingSubmission, PendingInterrupt;

	FMetalPayload* PayloadToSubmit = nullptr;

	using FPayloadArray = TArray<FMetalPayload*>;

	// Batches the current payload's command lists, returning the latest fence value signaled for this queue.
	uint64 FinalizePayload(bool bRequiresSignal, FPayloadArray& PayloadsToHandDown);

	FMetalSignalEvent& GetSignalEvent()
	{
		return SignalEvent;
	}

	// Wakes the interrupt thread when the GPU advances SignalEvent (see FlushBatchedPayloads).
	MTL::SharedEventListener* GetCompletionListener()
	{
		return CompletionListener;
	}

	TArray<FMetalRHIRenderQuery*> TimestampQueries;
	TArray<FMetalRHIRenderQuery*> OcclusionQueries;
	TArray<FMetalCounterSamplePtr> CounterSamples;

	UE::RHI::GPUProfiler::FQueue GetProfilerQueue() const;
	FMetalTiming* Timing = nullptr;

	/**
	 * Metal 4 Command Queue failure reporting function.
	 * @param Error The error from the failed command queue.
	 * @param CommandBuffer Optional command buffer for trace dumping on error.
	 */
	static void HandleMetal4CommandQueueError(NS::Error* Error, FMetalCommandBuffer* CommandBuffer = nullptr);

	/**
	 * Command buffer failure reporting function.
	 * @param Error The error from the failed command buffer.
	 * @param CommandBuffer Optional command buffer for trace dumping on error.
	 */
	static void HandleMetalCommandBufferFailure(NS::Error* Error, FMetalCommandBuffer* CommandBuffer = nullptr);

protected:
#pragma mark - Protected Member Variables -
	FMetalDevice& Device;
	const bool bIsMetal4;
	int32 RuntimeDebuggingLevel;
	static NS::UInteger PermittedOptions;

	FMetalSignalEvent SignalEvent;
	MTL::SharedEventListener* CompletionListener = nullptr;
};

/**
 * FMetal3CommandQueue:
 *	Metal 3 implementation of the command queue.
 *	Uses MTL::CommandQueue for command buffer creation.
 */
class FMetal3CommandQueue : public FMetalCommandQueueBase
{
public:
	/**
	 * Constructor
	 * @param Device The Metal device to create on.
	 * @param MaxNumCommandBuffers The maximum number of incomplete command-buffers, defaults to 0 which implies the system default.
	 */
	FMetal3CommandQueue(FMetalDevice& Device, uint32 MaxNumCommandBuffers = 0);

	virtual ~FMetal3CommandQueue();

	virtual FMetalCommandBuffer* CreateCommandBuffer() override;
	virtual void CommitCommandBuffer(FMetalCommandBuffer* CommandBuffer) override;
	virtual void InsertDebugCaptureBoundary() override;

	virtual MTL::CommandQueue* GetQueue() override { return CommandQueue; }

private:
	MTL::CommandQueue* CommandQueue;
};

/**
 * FMetal4CommandQueue:
 *	Metal 4 implementation of the command queue.
 *	Uses FMetalCommandAllocatorPool for command buffer creation.
 */
class FMetal4CommandQueue : public FMetalCommandQueueBase
{
public:
	/**
	 * Constructor
	 * @param Device The Metal device to create on.
	 */
	FMetal4CommandQueue(FMetalDevice& Device);

	virtual ~FMetal4CommandQueue();

	virtual FMetalCommandBuffer* CreateCommandBuffer() override;
	virtual void CommitCommandBuffer(FMetalCommandBuffer* CommandBuffer) override;
	virtual void CommitCommandBufferBatch(TConstArrayView<FMetalCommandBuffer*> CommandBuffers) override;
	virtual void InsertDebugCaptureBoundary() override;

	/**
	 * Release a Metal 4 command allocator back to the pool.
	 * Should be called after GPU completion (typically via DeferredDelete).
	 * @param Allocator The allocator to release
	 */
	void ReleaseAllocator(MTL4::CommandAllocator* Allocator);
	
	/*
	 * Metal-4 residency-set update. Reached via FMetalCommandQueueBase's non-virtual forwarder.
	 */
	void AddResidencyDeferredImpl(MTL::Allocation* Resource);
	void RemoveResidencyDeferredImpl(MTL::Allocation* Resource);

	/** Submission thread only. Returns the commit's sequence number for its feedback handler. */
	uint64 MarkCommitIssued() { return CommitsIssued.fetch_add(1, std::memory_order_relaxed); }

	/** Driver feedback thread. */
	void AccumulateFeedbackGPUTime(uint64 CommitSeq, double GPUStartTimeSeconds, double GPUEndTimeSeconds);

	/**
	 * GPU busy cycles for the newest fully completed engine frame, or the last value published if none
	 * is ready. Unset only before the first. Frame boundary only.
	 */
	TOptional<uint64> CalculateFrameGPUBusyTime(uint32 CurrentFrameNumber);

	/** Frame boundary only, after CalculateFrameGPUBusyTime. */
	void CloseFrameWindow(uint32 FrameNumber);

	/*
	 * Applies every queued change in order and issues one commit.
	 */
	void FlushResidencyChanges();

	virtual void WaitForDrawable(CA::MetalDrawable* Drawable) override final;

	MTL4::CommandQueue* GetMTLCommandQueue()
	{
		return CommandQueue;
	}

private:
	struct FPendingResidencyChange
	{
		NS::SharedPtr<MTL::Allocation> Resource;
		bool bAdd = false;
	};

	FMetalCommandAllocatorPool AllocatorPool;
	MTL4::CommandQueue* CommandQueue;

	// A frame's busy time is the union of all intervals overlapping its wall-clock window, including
	// earlier frames' work running into it, so feedback needs no frame identity.
	struct FGPUInterval
	{
		// Seqlock: 0 while writing, else WriteIndex+1.
		std::atomic<uint64> Seq { 0 };
		std::atomic<uint64> Start { 0 };
		std::atomic<uint64> End   { 0 };
	};

	static constexpr uint32 MaxGPUIntervals = 512;
	FGPUInterval GPUIntervals[MaxGPUIntervals];
	std::atomic<uint64> GPUIntervalWriteIndex { 0 };

	// Keyed by engine FrameNumber, so busy time can never exceed its frame.
	static constexpr uint32 NumFrameBoundaries = 16;
	uint64 FrameBoundaries[NumFrameBoundaries] = {};

	// FrameNumber + 1 of the frame each slot holds; 0 means never written.
	uint64 FrameBoundaryTags[NumFrameBoundaries] = {};

	// A window is complete once every commit issued before its end has reported. Feedback can
	// arrive out of order, so completion is tracked per commit and only counted once contiguous.
	std::atomic<uint64> CommitsIssued { 0 };
	static constexpr uint32 MaxTrackedCommits = 1024;
	std::atomic<uint64> CommitCompletions[MaxTrackedCommits] = {};	// CommitSeq + 1 once reported.
	uint64 ContiguousCommitsCompleted = 0;	// Submission thread only.
	uint64 FrameIssuedWatermark[NumFrameBoundaries] = {};

	// Submission thread only.
	uint64 LastPublishedGPUTimeFrame = 0;
	TOptional<uint64> LastPublishedGPUBusyCycles;

	// Residency sets are not inherently thread safe
	FCriticalSection ResidencySetLock;

	// Separate from ResidencySetLock so the batched commit does not block resource-creating thread.
	FCriticalSection ResidencyPendingLock;

	// Ordered, never split into add/remove sets: a freed heap's address can be reused by a later
	// newHeap, so only strict program order reproduces the intended final state.
	TArray<FPendingResidencyChange> PendingResidencyChanges;

	// Currently a single global residency set
	MTLResidencySetPtr ResidencySet;
};
