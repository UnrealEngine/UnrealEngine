// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

/*=============================================================================
	MetalCommandQueue.h: Metal RHI command queue and allocator pool definitions.
=============================================================================*/

#pragma once

#include "MetalRHIPrivate.h"
#include "MetalSubmission.h"
#include "RHI.h"
#include "RHIFeatureLevel.h"
#include "Containers/LockFreeList.h"
#include "Containers/SpscQueue.h"
#include <atomic>

class FMetalCommandBuffer;
class FMetalDevice;
class FMetalCommandQueueBase;

/** MTL4CommandAllocator occupancy, summed across queues once per frame for STATGROUP_MetalRHI. */
struct FMetalCommandAllocatorStats
{
	uint32 LiveCount = 0;
	uint32 FreeCount = 0;

	// Ended this frame and reusable now, without waiting for the GPU.
	uint32 SameFrameCount = 0;

	// Most allocators simultaneously out of the pool last frame. This, not the end-of-frame
	// occupancy above, is what actually sizes it.
	uint32 PeakInUse = 0;

	uint64 FreeBytes = 0;

	// Climbing while LiveCount is flat means growth inside existing allocators: reset() never shrinks.
	uint64 LargestFreeBytes = 0;
};

#if STATS
void MetalUpdateCommandAllocatorStats(const FMetalCommandAllocatorStats& Stats);
#endif

/** r.Metal.CommandAllocatorPool.SameFrameReuse */
bool MetalCommandAllocatorSameFrameReuse();

/**
 * Pool of MTL4CommandAllocators. An allocator cannot be reset while the commands it already encoded
 * are in flight. Each allocator counts the command buffers created on it that have not yet completed
 * and been destroyed, and is reset only once that count is zero.
 *
 * reset() never shrinks an allocator, so capacity grown by a spike such as loading would otherwise
 * be kept for the session. Retired allocators are destroyed periodically to give it back
 * (r.Metal.CommandAllocatorPool.TrimIntervalFrames).
 */
class FMetalCommandAllocatorPool
{
public:
	FMetalCommandAllocatorPool(FMetalDevice& InDevice);
	~FMetalCommandAllocatorPool();

	/** Mints a new allocator if nothing free has retired yet. */
	MTL4::CommandAllocator* AcquireAllocator();

	/**
	 * @param FrameSignal frame the allocator was used in, which dates it for the stuck-allocator
	 * warning; 0 if never used.
	 */
	void ReleaseAllocator(MTL4::CommandAllocator* Allocator, uint64 FrameSignal = 0);

	/**
	 * Return an ended allocator for immediate reuse by any thread within this frame. Legal without
	 * reset once endCommandBuffer() has been called, so unlike ReleaseAllocator this needs no GPU
	 * wait.
	 */
	void ReleaseForSameFrameReuse(MTL4::CommandAllocator* Allocator);

	/** Hand this frame's reusable allocators to the GPU-gated free list, stamped with FrameSignal. */
	void DrainSameFrameReuse(uint64 FrameSignal);

	/** Peak simultaneous checkouts since the last call, and resets the tracker. */
	uint32 ConsumePeakInUse();

	/** Allocators currently handed out and not yet returned. */
	int32 GetCheckedOutCount() const;

	void AccumulateStats(FMetalCommandAllocatorStats& IOStats) const;

	/**
	 * Sum of every live allocator's last sampled allocatedSize().
	 */
	void GetTrackedAllocatedSize(uint64& OutBytes, uint32& OutLiveCount) const;

	/** A command buffer created on Allocator has completed on the GPU and been destroyed. */
	void NotifyCommandBufferRetired(MTL4::CommandAllocator* Allocator);

	/**
	 * Destroy every free allocator whose command buffers have all completed and been destroyed.
	 * @param bOnlyRetired only destroy allocators that RetireAllAllocators retired.
	 */
	int32 TrimAllocators(uint64 LastRetiredFrameSignal, bool bOnlyRetired);

	/**
	 * Stop handing out every allocator that exists now, including checked-out ones; each is destroyed
	 * by TrimAllocators once its command buffers are gone. Returns the number newly retired.
	 */
	int32 RetireAllAllocators();

	/** True while allocators retired by RetireAllAllocators are still waiting to be destroyed. Lock-free. */
	bool HasRetiredAllocators() const
	{
		return NumRetiredAlive.load(std::memory_order_relaxed) > 0;
	}

private:
	MTL4::CommandAllocator* MintAllocator();

	/** Defers the release. Call without PoolLock, after removing the allocator's bookkeeping. */
	void DestroyAllocator(MTL4::CommandAllocator* Allocator);

	struct FFreeAllocatorEntry
	{
		MTL4::CommandAllocator* Allocator;
		uint64 FrameSignal;
		// allocatedSize() when it was freed, so acquire picks the largest without a map lookup per entry.
		uint64 Size;
	};

	FMetalDevice& Device;

	mutable FCriticalSection PoolLock;

	TArray<FFreeAllocatorEntry> FreeAllocators;

	// Ended this frame and immediately reusable by any thread, no reset and no GPU wait. Drained
	// into FreeAllocators at the frame boundary so reset() stays gated and capacity growth stays
	// bounded to one frame's commands.
	TArray<MTL4::CommandAllocator*> SameFrameReuse;

	struct FAllocatorInfo
	{
		// Sampled only while no command buffer can be recording into the allocator.
		uint64 LastKnownSize = 0;

		// Command buffers created on the allocator that have not yet been destroyed.
		int32 OutstandingCommandBuffers = 0;

		bool bReportedStuck = false;

		// Set by RetireAllAllocators: never handed out again, destroyed once its command buffers are gone.
		bool bRetired = false;
	};
	TMap<MTL4::CommandAllocator*, FAllocatorInfo> AllocatorInfos;

	// Retired allocators not yet destroyed. Changed under PoolLock, read without it.
	std::atomic<int32> NumRetiredAlive { 0 };

	// Sum of LastKnownSize over AllocatorInfos, so the per-frame stats never walk the map.
	uint64 TrackedAllocatedBytes = 0;

	/** Call with PoolLock held. */
	void SetLastKnownSize(FAllocatorInfo& Info, uint64 Size);

	// Lifetime totals, not current occupancy.
	uint64 NumMinted = 0;
	uint64 NumDestroyed = 0;

	// Allocators handed out and not yet returned - Acquire is the only way out of the free list and
	// Release the only way back, so this is exactly (live - free), and its peak sizes the pool.
	int32 CheckedOutCount = 0;
	int32 PeakCheckedOut = 0;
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

	/** Create a new command buffer. */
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

	/*
	 * Attaches/detaches a whole residency set to the Metal 4 queue (no-op on Metal 3), applied at the
	 * next queue submit. Used for sets the RHI does not own, such as CAMetalLayer::residencySet().
	 * Removal must only be requested once the GPU has finished with the set's resources.
	 */
	void AddResidencySetDeferred(MTL::ResidencySet* InResidencySet);
	void RemoveResidencySetDeferred(MTL::ResidencySet* InResidencySet);

	/*
	 * Allocator-pool frame-signal bookkeeping and stats (no-op on Metal 3). Non-virtual: branch on
	 * bIsMetal4, same pattern as AddResidencyDeferred. Retire must only be called once that frame's
	 * GPU work is known done - see FMetalDynamicRHI::RHIEndFrame.
	 */
	void AdvanceAllocatorFrameSignal(uint64 NewFrameSignal);
	void MarkAllocatorFrameSignalRetired(uint64 FrameSignal);
	void AccumulateAllocatorStats(FMetalCommandAllocatorStats& IOStats);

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
	} PendingSubmission;

	// Single consumer; iteration is needed to report all pending payloads on timeout.
	TSpscQueue<FMetalPayload*> PendingInterrupt;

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

	/** Commits a command buffer whose only content holds back sparse mapping updates until earlier work has finished.
	 *  Call right before the updates, on the submission thread; the caller keeps the result until its feedback finishes. */
	FMetalCommandBuffer* CommitReservedResourceMappingFence();

	/**
	 * Holds back all work committed after this call until the sparse mapping updates issued before it have taken effect,
	 * by signalling and waiting on a queue event. Call once after a batch of mapping updates. Submission thread only.
	 */
	void WaitForReservedResourceMappingUpdates();

	/** Maps or unmaps NumTiles 64 KB tiles of SparseBuffer from FirstTile onto Heap from HeapOffsetInTiles. Submission thread only. */
	void UpdateBufferMapping(MTL::Buffer* SparseBuffer, MTL::Heap* Heap, MTL::SparseTextureMappingMode Mode, uint32 FirstTile, uint32 NumTiles, uint32 HeapOffsetInTiles);

	/** Applies the unmaps the driver holds back, if rhi.Metal.ReservedResources.UnmapFlushWorkaround is set.
	 *  Call after a commit that unmaps tiles. Submission thread only. */
	void FlushPendingReservedUnmaps();

	/** Gated on GPU retirement. For chain links, and for allocators that were never ended. */
	void ReleaseAllocator(MTL4::CommandAllocator* Allocator, uint64 FrameSignal = 0);

	/**
	 * Return an ended allocator for immediate reuse by any thread this frame.
	 *
	 * Every allocator comes here, chain links included. That is only safe while Metal 4 parallel
	 * render passes stay disabled (GRHIGlobals.ParallelRenderPasses.Supported, see MetalRHI.cpp):
	 * a resuming-side link's allocator corrupts the pass if it begins any new command buffer before
	 * the chain completes on the GPU (Apple driver bug, seen as MTL4CommandQueueErrorTimeout).
	 * Re-enabling them means restoring the GPU-signal gate for links.
	 */
	void ReleaseForSameFrameReuse(MTL4::CommandAllocator* Allocator);

	/**
	 * Called by whichever thread processes the interrupt queue, once a command buffer created on
	 * Allocator has completed and been destroyed.
	 */
	void NotifyCommandBufferRetired(MTL4::CommandAllocator* Allocator)
	{
		AllocatorPool.NotifyCommandBufferRetired(Allocator);
	}

	/*
	 * Metal-4 residency-set update. Reached via FMetalCommandQueueBase's non-virtual forwarder.
	 */
	void AddResidencyDeferredImpl(MTL::Allocation* Resource);
	void RemoveResidencyDeferredImpl(MTL::Allocation* Resource);
	void AddResidencySetDeferredImpl(MTL::ResidencySet* InResidencySet);
	void RemoveResidencySetDeferredImpl(MTL::ResidencySet* InResidencySet);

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
	 * Reached via FMetalCommandQueueBase's non-virtual forwarders.
	 */
	void AdvanceAllocatorFrameSignalImpl(uint64 NewFrameSignal);
	void MarkAllocatorFrameSignalRetiredImpl(uint64 FrameSignal);
	void AccumulateAllocatorStatsImpl(FMetalCommandAllocatorStats& IOStats);

	/*
	 * Applies every queued change in order and issues one commit, then attaches/detaches queued
	 * residency sets.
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

	struct FPendingResidencySetChange
	{
		MTLResidencySetPtr ResidencySet;
		bool bAdd = false;
	};

	struct FExternalResidencySet
	{
		MTLResidencySetPtr ResidencySet;
		int32 RefCount = 0;
		bool bAttached = false;
	};

	FMetalCommandAllocatorPool AllocatorPool;
	MTL4::CommandQueue* CommandQueue;

	// Signalled and waited on by WaitForReservedResourceMappingUpdates; submission thread only.
	MTLEventPtr ReservedResourceMappingEvent;
	uint64 ReservedResourceMappingEventValue = 0;

	// Dummy sparse buffer and heap mapped by FlushPendingReservedUnmaps; created on first use, submission thread only.
	NS::SharedPtr<MTL::Buffer> UnmapFlushBuffer;
	NS::SharedPtr<MTL::Heap> UnmapFlushHeap;

	std::atomic<uint64> CurrentAllocatorFrameSignal { 1 };
	std::atomic<uint64> LastRetiredAllocatorFrameSignal { 0 };

	// Runtime feature level at the last frame boundary; Num until the first one.
	ERHIFeatureLevel::Type LastSeenFeatureLevel = ERHIFeatureLevel::Num;

	// Peak simultaneous checkouts last frame.
	uint32 PeakInUseLastFrame = 0;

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

	// Guarded by ResidencyPendingLock, ordered for the same reason as PendingResidencyChanges.
	TArray<FPendingResidencySetChange> PendingResidencySetChanges;

	// Externally owned sets requested for CommandQueue, excluding ResidencySet, in request order. Refcounted because
	// a deferred remove can land after the same set was re-added. Sets beyond the queue limit stay unattached until a
	// slot frees. Submission thread only.
	TArray<FExternalResidencySet> ExternalResidencySets;
	int32 NumAttachedExternalResidencySets = 0;

	// Currently a single global residency set
	MTLResidencySetPtr ResidencySet;
};
