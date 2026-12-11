// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Async/TaskGraphInterfaces.h"
#include "Containers/Array.h"
#include "HAL/CriticalSection.h"
#include "Mass/ProcessingTypes.h"
#include "Mass/ProcessingQueueTypes.h"
#include "Mass/CommandBufferPool.h"

class UMassProcessor;
struct FMassExecutionContext;

#define UE_API MASSCORE_API

#define MASS_CONCURRENCY_STATS (!UE_BUILD_SHIPPING) && MASS_DO_PARALLEL

namespace UE::Mass
{
	/** Whether Execute_GetEventRef waits for worker-thread processors and the command flush before returning. */
	enum class EBlockMainThread : uint8
	{
		No,
		Yes
	};

	struct FProcessingQueue
	{
	public:
		/** Add a processor to the queue and resolve dependencies */
		UE_API void AddProcessor(TNotNull<UMassProcessor*> InProcessor);

		/** Add processors from a pipeline to the queue and resolve dependencies */
		UE_API void AddProcessors(FMassRuntimePipeline& InPipeline);

		/** Add processors to the queue and resolve dependencies */
		UE_API void AddProcessors(TConstArrayView<UMassProcessor*> InProcessors);

		/** Clear the processing queue and re-initialize with the provided array */
		UE_API void SetProcessors(TConstArrayView<UMassProcessor*> InProcessors);

		/** Forces the queue to be rebuilt before the next execution, picking up any changes to the processors themselves. */
		void MarkProcessorListDirty() { bProcessorListDirty = true; }

		/**
		 * Makes a blocking execution run every processor on the calling thread, without launching the runner task or a processor worker task.
		 * Parallel chunk queries still dispatch their chunks to worker tasks.
		 * For a queue whose processors mostly require the calling thread, where the runner task only costs a launch, a worker wake-up and a wait.
		 * An execution that does not block the main thread ignores it.
		 * The processors then run outside any task of the queue, so a processor must not call UE::Tasks::AddNested.
		 * The call asserts when the caller is in no task, and otherwise nests under the caller's task, which the queue does not wait on.
		 * A build without MASS_DO_PARALLEL, a dedicated server for one, runs every execution this way whatever this is set to.
		 */
		void SetRunInline(bool bInRunInline)
		{
			bRunInline = bInRunInline;
		}

		/**
		 * Immediately executes the queue's processors, blocking the calling thread until completion.
		 * The optional notification callbacks fire on the calling thread before this returns.
		 */
		UE_API void Execute(FProcessingContext&& ProcessingContext, ENamedThreads::Type CurrentThread
			, const TFunction<void()>& OnDoneNotification = {}, const TFunction<void()>& OnPreCommandFlushNotification = {});

		UE_DEPRECATED(6.0, "Use the Execute overload taking CurrentThread before the notification callbacks.")
		void Execute(FProcessingContext&& ProcessingContext, TFunction<void()> OnDoneNotification, ENamedThreads::Type CurrentThread, TFunction<void()> OnPreCommandFlushNotification)
		{
			Execute(MoveTemp(ProcessingContext), CurrentThread, OnDoneNotification, OnPreCommandFlushNotification);
		}

		/**
		 * Immediately executes the queue's processors and returns a graph event the caller can chain on.
		 * Game-thread processors always complete before this returns; EBlockMainThread::Yes additionally waits for
		 * the worker-thread processors and the command flush, while No leaves those to a deferred cleanup task.
		 * The optional notification callbacks fire once all processors are done: with Yes on the calling thread
		 * before this returns, with No on the game thread from the cleanup task. Builds without MASS_DO_PARALLEL
		 * always fire them on the calling thread.
		 */
		UE_API FGraphEventRef Execute_GetEventRef(FProcessingContext&& ProcessingContext, ENamedThreads::Type CurrentThread, EBlockMainThread BlockMainThread
			, TFunction<void()> OnDoneNotification = {}, TFunction<void()> OnPreCommandFlushNotification = {});

		UE_DEPRECATED(6.0, "Use the Execute_GetEventRef overload taking CurrentThread and EBlockMainThread before the notification callbacks.")
		FGraphEventRef Execute_GetEventRef(FProcessingContext&& ProcessingContext, TFunction<void()> OnDoneNotification, ENamedThreads::Type CurrentThread
			, TFunction<void()> OnPreCommandFlushNotification, bool bBlockMainThread)
		{
			return Execute_GetEventRef(MoveTemp(ProcessingContext), CurrentThread, bBlockMainThread ? EBlockMainThread::Yes : EBlockMainThread::No
				, MoveTemp(OnDoneNotification), MoveTemp(OnPreCommandFlushNotification));
		}

		/**  Resolve dependencies and build the contention matrices for the current processor list */
		UE_API void InitQueue();

#if WITH_MASSENTITY_DEBUG
		/**
		 * Tells whether the contention matrix marks two contenders as mutually exclusive, regardless of the chunks involved.
		 * A contender is either a processor's execute function or the chunk processing of one of the processor's owned queries.
		 * Explicit execution order and the sequencing of a single processor's own contenders are not reflected.
		 * Reflects the state built by the most recent InitQueue call.
		 * @param ProcessorA the processor of the first contender; needs to be in the queue
		 * @param QueryIndexA index into ProcessorA's owned queries, or INDEX_NONE for ProcessorA's execute function
		 * @param ProcessorB the processor of the second contender; needs to be in the queue
		 * @param QueryIndexB index into ProcessorB's owned queries, or INDEX_NONE for ProcessorB's execute function
		 * @return true if the matrix marks the two contenders mutually exclusive, false otherwise or when a query index is out of range
		 */
		UE_API bool DebugHasGlobalContention(TNotNull<const UMassProcessor*> ProcessorA, int32 QueryIndexA
			, TNotNull<const UMassProcessor*> ProcessorB, int32 QueryIndexB) const;
#endif // WITH_MASSENTITY_DEBUG

	private:
		friend FProcessorWorker;
		friend FChunkWorker;
		friend FLazyCommandBufferScope;

		/**
		 * Main-thread runner. Prefers processors that require the main thread, falls back to the main thread's
		 * critical path (see FQueuedProcessor::bIsMainThreadCritical) and finally to the async list, rather than
		 * idling while the work it's waiting on runs elsewhere. Returns as soon as every main-thread processor
		 * is done, or, with MainThreadBlocking set to Yes, once the whole queue has been claimed.
		 * In RunInline the main-thread list holds the whole queue, so there is no preference: claims go in FQueuedProcessor::CommandMergeRank order.
		 */
		void RunMainThread(FMassExecutionContext& ExecutionContext);
		void Run(FMassExecutionContext& ExecutionContext);

		/**
		 * Runs the whole queue of a blocking execution to completion on the calling thread through RunMainThread, with no runner task.
		 * Relies on RunMainThread executing every processor it claims inline.
		 */
		void RunInline(FMassExecutionContext& ExecutionContext);

		/**
		 * Post-runner cleanup shared by blocking and non-blocking paths: spin on the entity manager's
		 * processing flag, drain the workers' accumulated command buffers into the execution context, fire
		 * callbacks, and flush deferred commands.
		 * The spin covers the first of the caller's obligations below, not the second. Any FScopedProcessing the
		 * caller owns must be destroyed before this is invoked; the spin assumes the only outstanding scope was
		 * their own. Every worker must also have handed its command buffer back, which the runners' task
		 * ordering provides rather than the spin.
		 * RunInline has no runner task: FProcessorWorker::Cleanup hands the buffer back synchronously, and
		 * FProcessorWorker::ProcessChunks waits on its chunk tasks before the processor finishes.
		 */
		void FinalizeAsyncCleanup(FMassExecutionContext& ExecutionContext,
			const TFunction<void()>& OnDoneNotification,
			const TFunction<void()>& OnPreCommandFlushNotification);

		enum class EThreadFlag : uint8
		{
			MainThread = 1 << 0,
			OffMainThread = 1 << 1,

			Any = MainThread | OffMainThread
		};

		/**
		 * Claims the first ready, uncontended entry: sets its state to running and updates contention tracking and other bookkeeping.
		 * Removal keeps the list's order, so a runner that holds the whole queue in one list and finishes each processor before its next claim
		 * executes in FQueuedProcessor::CommandMergeRank order.
		 * Caller must own the list: only for RemainingMainThreadProcessorIndices, which no other runner touches.
		 */
		FQueuedProcessor* GetNextReadyProcessor(TArray<int32>& InOutRemainingIndices);

		/** GetNextReadyProcessor for the lists both runners claim from (critical-path and async). */
		FQueuedProcessor* GetNextReadySharedProcessor(TArray<int32>& InOutRemainingIndices);

		/** Flags every non-main-thread processor a main-thread processor transitively depends on. */
		void IdentifyMainThreadCriticalProcessors();

		bool IsComplete() const;
		std::atomic<int32> PendingMainThreadProcessorCount;
		std::atomic<int32> PendingMainThreadCriticalProcessorCount;
		std::atomic<int32> PendingProcessorCount;
		std::atomic<int32> CompletedProcessorCount;
#if MASS_CONCURRENCY_STATS
		std::atomic<int32> ActiveProcessorCount{0};
		std::atomic<int32> ExecutionConcurrencyHWM{0};
#endif

		/** Removes RequestorIndex from ActiveItems */
		void Release(int32 RequestorIndex);

		/** Checks if bits in Contention collide with bits in ActiveItems, if not, adds RequestorIndex to ActiveItems */
		bool TryReserve(int32 RequestorIndex);
		/** TryReserve then if that fails, wait until contending items are released and try again */
		void Reserve(int32 RequestorIndex);

		/** Release a reservation and immediately attempt TryReserve on a different index */
		bool ReleaseAndTryReserve(int32 IndexToRelease, int32 IndexToReserve);
		/** ReleaseAndReserve, then if that fails immediately Reserve (which will wait) */
		void ReleaseAndReserve(int32 IndexToRelease, int32 IndexToReserve);

		/** Report that a processor is finished, set its internal state and update queue bookkeeping */
		void ProcessorFinished(FQueuedProcessor& CompletedProcessor);

		/**
		 * Make a processor worker and immediately execute the assigned processor
		 * If bInline is true then the processor is executed immediately on this thread and this method won't return until it's complete
		 * Otherwise, a task is created to run the processor worker and execute the processor asynchronously.
		 */
		void MakeProcessorWorker(FMassExecutionContext& ExecutionContext, FQueuedProcessor* AssignedProcessor = nullptr, bool bInLine = false);
		void MakeChunkWorker(FQueuedChunk* AssignedChunk = nullptr, bool bInline = false);
		TSharedPtr<FMassCommandBuffer> AcquireCommandBuffer();
		/**
		 * Parks a filled worker buffer for the finalize drain.
		 * ProducerSortKey orders the merge (see FAccumulatingCommandBufferPool::DrainTo).
		 */
		void HandOverCommandBuffer(TSharedPtr<FMassCommandBuffer>&& InCommandBuffer, int32 ProducerSortKey);
		void InitializeExplicitDependencies();
		/**
		 * Asserts on a dependency cycle where DO_CHECK is enabled, otherwise returns false.
		 * Also assigns FQueuedProcessor::CommandMergeRank to every processor not in or downstream of one.
		 */
		bool CheckForValidDependencies();

		/** Precompute per-query direct-chunk-contention color masks (edge clique cover) for O(1) per-chunk gating. */
		void AssignContentionColors();

		/** Recursively computes dependency depth */
		int32 ComputeGraphDepthRecursive(int32 ProcessorIndex, TArray<int32>& Memo);

		/** Tracks all global contention */
		FContentionMatrix ContentionMatrix;

		/** Tracks active global contention */
		FActiveContentionTracker ActiveContentionTracker{ ContentionMatrix };

		/** Direct-chunk conflict graph, built at InitQueue and consumed by AssignContentionColors. */
		FContentionMatrix ChunkContentionMatrix;

		TArray<FQueuedProcessor> ProcessorQueue;

		/**
		 * array of indices in ProcessorQueue that still need to execute on the main thread. Claimed by the main-thread runner only.
		 * Holds every index when one runner executes the whole queue (RunInline, builds without MASS_DO_PARALLEL).
		 */
		TArray<int32> RemainingMainThreadProcessorIndices;

		/**
		 * array of indices in ProcessorQueue that don't require the main thread but are on its critical path
		 * (see FQueuedProcessor::bIsMainThreadCritical). Both runners claim from it, under SharedIndicesCriticalSection.
		 */
		TArray<int32> RemainingMainThreadCriticalProcessorIndices;

		/**
		 * array of indices in ProcessorQueue that still need to execute, none of them on the main thread's
		 * critical path. Claimed by the async runner, and by the main-thread runner once it has nothing else
		 * to do, so also guarded by SharedIndicesCriticalSection.
		 */
		TArray<int32> RemainingProcessorIndices;

		/** Guards the two remaining-index lists both runners claim from. Never held across a blocking wait. */
		FCriticalSection SharedIndicesCriticalSection;

		bool bProcessorListDirty = false;

		/** See SetRunInline. */
		bool bRunInline = false;

		/** The current execution's blocking mode. Set by Execute_GetEventRef before either runner starts. */
		EBlockMainThread MainThreadBlocking = EBlockMainThread::Yes;

		FMassRuntimePipeline Processors;
		int32 MainThreadProcessorCount = 0;
		int32 MainThreadCriticalProcessorCount = 0;

		FChangeTracker QueueChangeTracker;

		/**
		 * Workers acquire their command buffers here and hand them back still-full via HandOverCommandBuffer;
		 * FinalizeAsyncCleanup drains the accumulated commands into the execution context and recycles the buffers.
		 */
		FAccumulatingCommandBufferPool CommandBufferPool;
	};

} // namespace UE::Mass



#undef UE_API
