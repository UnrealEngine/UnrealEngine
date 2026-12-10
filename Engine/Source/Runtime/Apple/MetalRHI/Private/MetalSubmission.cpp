// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

/*=============================================================================
	MetalSubmission.cpp: Metal RHI submission pipe implementation.
=============================================================================*/

#include "MetalSubmission.h"
#include "Apple/ScopeAutoreleasePool.h"
#include "MetalRHIPrivate.h"
#include "MetalDynamicRHI.h"
#include "MetalCommandBuffer.h"
#include "MetalCommandQueue.h"
#include "MetalResources.h"
#include "HAL/Runnable.h"
#include "HAL/RunnableThread.h"
#include "IRenderCaptureProvider.h"
#include "MetalProfiler.h"

static TAutoConsoleVariable<int32> CVarMetalRHIUseInterruptThread(
	TEXT("MetalRHI.UseInterruptThread"),
	1,
	TEXT("Whether to enable the Metal RHI's interrupt thread.\n")
	TEXT("  0: No\n")
	TEXT("  1: Yes\n"),
	ECVF_ReadOnly);

static TAutoConsoleVariable<int32> CVarMetalRHIUseSubmissionThread(
	TEXT("MetalRHI.UseSubmissionThread"),
	1,
	TEXT("Whether to enable the Metal RHI's submission thread.\n")
	TEXT("  0: No\n")
	TEXT("  1: Yes\n"),
	ECVF_ReadOnly);

static TAutoConsoleVariable<int32> CVarMetalRHIBlockOnSubmit(
	TEXT("MetalRHI.BlockOnSubmit"),
	0,
	TEXT("Debug CVar to wait on the GPU when submitting a payload.\n")
	TEXT("  0: No\n")
	TEXT("  1: Yes\n"),
	ECVF_Default);

static float GMetalSubmissionTimeout = 10.f;
static FAutoConsoleVariableRef CVarMetalSubmissionTimeout(
	TEXT("r.Metal.SubmissionTimeout"),
	GMetalSubmissionTimeout,
	TEXT("Seconds a submitted payload may stay incomplete before the GPU is assumed to have hung and the process exits with a GPU crash report. 0 disables the check.\n")
	TEXT("Metal does not reliably fail a hung command buffer, so without this a GPU hang is only caught by the game thread hang detector."),
	ECVF_Default);

extern CORE_API bool GIsGPUCrashed;
#if PLATFORM_IOS
extern bool GIsSuspended;
#endif

#if WITH_RHI_BREADCRUMBS
// Metal reports progress only per command buffer: breadcrumbs that ended in completed command buffers are finished.
// What the GPU is running within the first incomplete command buffer is unknown, so later breadcrumbs stay active.
static bool ReadGPUProgress(FMetalCommandQueueBase& Queue, FRHIBreadcrumbState& OutState)
{
	bool bFoundProgress = false;
	for (FMetalPayload* Pending : Queue.PendingInterrupt)
	{
		if (!Pending->bSubmitted.load(std::memory_order_acquire))
		{
			break;
		}

		for (FMetalCommandBuffer* CommandBuffer : Pending->CommandBuffersToExecute)
		{
			if (!CommandBuffer->IsFeedbackFinished())
			{
				return bFoundProgress;
			}

			if (CommandBuffer->LastEndedBreadcrumb)
			{
				OutState.Devices[0].Pipelines[Pending->BreadcrumbPipeline].MarkerOut = CommandBuffer->LastEndedBreadcrumb->ID;
				bFoundProgress = true;
			}
		}
	}
	return bFoundProgress;
}
#endif

#if WITH_RHI_BREADCRUMBS
// Interrupt consumer only. Dump all pending payload ranges; gaps may reference freed nodes.
static void DumpPendingBreadcrumbs(FMetalCommandQueueBase& Queue)
{
	TMap<FRHIBreadcrumbState::FQueueID, TArray<FRHIBreadcrumbRange>> QueueRanges;
	for (FMetalPayload* Pending : Queue.PendingInterrupt)
	{
		if (Pending->BreadcrumbRange)
		{
			QueueRanges.FindOrAdd({ 0, Pending->BreadcrumbPipeline }).AddUnique(Pending->BreadcrumbRange);
		}
	}

	if (!QueueRanges.IsEmpty())
	{
		FRHIBreadcrumbState BreadcrumbState;
		if (!ReadGPUProgress(Queue, BreadcrumbState))
		{
			UE_LOGF(LogMetal, Error, "No breadcrumb completion boundary is available; all pending breadcrumbs are listed as active.");
		}

		BreadcrumbState.DumpActiveBreadcrumbs(QueueRanges, FRHIBreadcrumbState::EVerbosity::Error);
	}
}
#endif

#define METAL_USE_INTERRUPT_THREAD 1
#define METAL_USE_SUBMISSION_THREAD 1

class FMetalThread final : private FRunnable
{
public:
	typedef FMetalDynamicRHI::FProcessResult(FMetalDynamicRHI::*FQueueFunc)();

	FMetalThread(TCHAR const* Name, EThreadPriority Priority, FMetalDynamicRHI* RHI, FQueueFunc QueueFunc)
		: RHI(RHI)
		, QueueFunc(QueueFunc)
		, Event(FPlatformProcess::GetSynchEventFromPool(true))
		, Thread(FRunnableThread::Create(this, Name, 0, Priority))
	{}

	virtual ~FMetalThread()
	{
		bExit = true;

		Event->Trigger();
		
		Thread->WaitForCompletion();
		delete Thread;
	}

	void Kick() const
	{
		check(Event);
		Event->Trigger();
	}

	void Join() const
	{
		Thread->WaitForCompletion();
	}

private:
	virtual uint32 Run() override
	{
		while (!bExit)
		{
			// Process the queue until no more progress is made
			FMetalDynamicRHI::FProcessResult Result;
			do { Result = (RHI->*QueueFunc)(); }
			while (EnumHasAllFlags(Result.Status, FMetalDynamicRHI::EQueueStatus::Processed));
	
			Event->Wait(1);
			Event->Reset();
		}

		// Drain any remaining work in the queue
		while (EnumHasAllFlags((RHI->*QueueFunc)().Status, FMetalDynamicRHI::EQueueStatus::Pending)) {}

		return 0;
	}

	FMetalDynamicRHI* RHI;
	FQueueFunc QueueFunc;
	FEvent* Event;
	bool bExit = false;
	
private:
	FRunnableThread* Thread = nullptr;
};

// Set by ProcessInterruptQueueOnGPUCrash; the interrupt thread terminates on its next pass.
static std::atomic<bool> GMetalGPUCrashDetected{ false };
static FString GMetalGPUCrashMessage;
// Created on first use so the completion callback and the interrupt thread never race on the pointer.
static FEvent* GetGPUCrashBreadcrumbsDumpedEvent()
{
	static FEvent* const Event = FPlatformProcess::GetSynchEventFromPool(true);
	return Event;
}

void FMetalDynamicRHI::ProcessInterruptQueueOnGPUCrash(const FString& Message)
{
	// Later failures return at once so completion callbacks keep running; the first reporter owns termination.
	static std::atomic<bool> bReported{ false };
	if (bReported.exchange(true))
	{
		return;
	}

	GIsGPUCrashed = true;

	GMetalGPUCrashMessage = Message;

	if (!InterruptThread)
	{
		// Never block on InterruptCS: its owner may be waiting for this callback, and reports the crash on its next interrupt-queue pass.
		// Not returning until then keeps the failed payload pending, so its breadcrumbs are dumped.
		GMetalGPUCrashDetected.store(true, std::memory_order_release);
		const double StartTime = FPlatformTime::Seconds();
		while (GMetalGPUCrashDetected.load(std::memory_order_acquire))
		{
			if (InterruptCS.TryLock())
			{
				if (GMetalGPUCrashDetected.exchange(false, std::memory_order_acquire))
				{
					TerminateOnGPUCrash(Message);
				}
				InterruptCS.Unlock();
				return;
			}

			if (FPlatformTime::Seconds() - StartTime > 5.0)
			{
				TerminateOnGPUCrash(Message, false);
				return;
			}

			FPlatformProcess::SleepNoStats(0);
		}
		return;
	}

	FEvent* const BreadcrumbsDumped = GetGPUCrashBreadcrumbsDumpedEvent();
	GMetalGPUCrashDetected.store(true, std::memory_order_release);

	// Keep the failed payload alive until breadcrumbs are dumped, then let completion callbacks resume.
	InterruptThread->Kick();
	if (!BreadcrumbsDumped->Wait(5000))
	{
		TerminateOnGPUCrash(Message, false);
	}
}

void FMetalDynamicRHI::TerminateOnGPUCrash(const FString& Message, bool bDumpBreadcrumbs)
{
	GIsGPUCrashed = true;

#if WITH_RHI_BREADCRUMBS
	if (bDumpBreadcrumbs)
	{
		ForEachQueue([](FMetalCommandQueueBase& Queue) { DumpPendingBreadcrumbs(Queue); });
	}
#endif

	GetGPUCrashBreadcrumbsDumpedEvent()->Trigger();

	// The completion callback's fallback can race the interrupt thread; only one of them terminates.
	static std::atomic<bool> bTerminating{ false };
	if (bTerminating.exchange(true))
	{
		return;
	}

#if PLATFORM_IOS
	UE_LOGF(LogMetal, Error, "%ls", *Message);
	// The PLCrashReporter handler may not flush the log, so flush here while still off the signal path.
	GLog->Panic();
	FIOSPlatformMisc::GPUAssert();
#else
	UE_LOGF(LogMetal, Fatal, "%ls", *Message);
#endif
}

void FMetalDynamicRHI::InitializeSubmissionPipe()
{
	if (FPlatformProcess::SupportsMultithreading())
	{
#if METAL_USE_INTERRUPT_THREAD
		bool bUseInterruptThread = CVarMetalRHIUseInterruptThread.GetValueOnAnyThread() == 1;
		if (bUseInterruptThread)
		{
			InterruptThread = new FMetalThread(TEXT("RHIInterruptThread"), TPri_Highest, this, &FMetalDynamicRHI::ProcessInterruptQueue);
		}
#endif

#if METAL_USE_SUBMISSION_THREAD
		bool bUseSubmissionThread = false;
		switch (CVarMetalRHIUseSubmissionThread.GetValueOnAnyThread())
		{
		case 1: bUseSubmissionThread = true; break;
		}
		
		if (bUseSubmissionThread)
		{
			SubmissionThread = new FMetalThread(TEXT("RHISubmissionThread"), TPri_Highest, this, &FMetalDynamicRHI::ProcessSubmissionQueue);
		}
#endif
	}

	// Initialize the timing structs in each queue, and the engine GPU profilers
	{
		TArray<FMetalPayload*> Payloads;
		TArray<UE::RHI::GPUProfiler::FQueue> ProfilerQueues;
		
		ForEachQueue([&](FMetalCommandQueueBase& Queue)
		{			
			FMetalPayload* Payload = Payloads.Emplace_GetRef(new FMetalPayload(Queue));
			Payload->Timing = CurrentTimingPerQueue.CreateNew(Queue);

			ProfilerQueues.Add(Queue.GetProfilerQueue());
		});

		UE::RHI::GPUProfiler::InitializeQueues(ProfilerQueues);
	
		SubmitPayloads(MoveTemp(Payloads));
	}
}

void FMetalDynamicRHI::ShutdownSubmissionPipe()
{
	delete SubmissionThread;
	SubmissionThread = nullptr;

	delete InterruptThread;
	InterruptThread = nullptr;

	if (EopTask)
	{
		ProcessInterruptQueueUntil(EopTask);
		EopTask = nullptr;
	}
}

static TLockFreePointerListUnordered<FMetalRHIUploadContext, PLATFORM_CACHE_LINE_SIZE> MetalUploadContextPool;

IRHIUploadContext* FMetalDynamicRHI::RHIGetUploadContext()
{
	FMetalRHIUploadContext* Context = MetalUploadContextPool.Pop();
	if (!Context)
	{
		Context = new FMetalRHIUploadContext(*Device);
	}
	
	return static_cast<IRHIUploadContext*>(Context);
}

FDynamicRHI::FRHIFinalizeContextsResult FMetalDynamicRHI::RHIFinalizeContexts(FRHIFinalizeContextsArgs&& Args)
{
	MTL_SCOPED_AUTORELEASE_POOL;
	
	FRHIFinalizeContextsResult Result;
	
	if (FMetalRHIUploadContext* UploadContext = static_cast<FMetalRHIUploadContext*>(Args.UploadContext))
	{
		FMetalFinalizedCommands Commands;
		UploadContext->Finalize(Commands);
		MetalUploadContextPool.Push(UploadContext);

		if (Commands.Num())
		{
			Result.UploadCommandList = new FMetalFinalizedCommands(MoveTemp(Commands));
		}
	}
	
	for (ERHIPipeline Pipeline : MakeFlagsRange(ERHIPipeline::All))
	{
		if (FMetalRHICommandContext* Context = static_cast<FMetalRHICommandContext*>(Args.Contexts[Pipeline]))
		{
			const bool bIsParallelChild = Context->GetParallelInfo() != nullptr;

			FMetalFinalizedCommands Commands;
			Context->Finalize(Commands);
			Context->ResetContext();

			MetalCommandContextPool.Push(Context);

			// Parallel children redirect their payloads into ParallelInfo->ChildPayloads inside Finalize.
			// An empty command list would advance the shared breadcrumb chain into allocators no payload keeps alive.
			if (!bIsParallelChild && Commands.Num() > 0)
			{
			#if WITH_RHI_BREADCRUMBS
				for (FMetalPayload* Payload : Commands)
				{
					Payload->BreadcrumbPipeline = Pipeline;
				}
			#endif
				Result.CommandLists[Pipeline] = new FMetalFinalizedCommands(MoveTemp(Commands));
			}
		}
	}

	return Result;
}

void FMetalDynamicRHI::RHISubmitCommandLists(FRHISubmitCommandListsArgs&& Args)
{
	SubmitCommands(MakeArrayView(reinterpret_cast<FMetalFinalizedCommands**>(Args.CommandLists.GetData()), Args.CommandLists.Num()));
}

void FMetalDynamicRHI::SubmitCommands(TConstArrayView<FMetalFinalizedCommands*> Commands)
{	
	SCOPED_NAMED_EVENT_TEXT("CommandList_Submit", FColor::Magenta);

	TArray<FMetalPayload*> AllPayloads;
	for (FMetalFinalizedCommands* Payloads : Commands)
	{
	#if WITH_RHI_BREADCRUMBS
		TSharedPtr<FRHIBreadcrumbAllocatorArray> BreadcrumbAllocators {};
		if (Payloads->BreadcrumbAllocators.Num())
		{
			BreadcrumbAllocators = MakeShared<FRHIBreadcrumbAllocatorArray>(MoveTemp(Payloads->BreadcrumbAllocators));
		}

		for (FMetalPayload* Payload : *Payloads)
		{
			Payload->BreadcrumbRange = Payloads->BreadcrumbRange;
			if (BreadcrumbAllocators.IsValid())
			{
				check(!Payload->BreadcrumbAllocators.IsValid());
				Payload->BreadcrumbAllocators = BreadcrumbAllocators;
			}
		}
	#endif

		AllPayloads.Append(MoveTemp(*Payloads));
		delete Payloads;
	}

	SubmitPayloads(MoveTemp(AllPayloads));
	
	if(CVarMetalRHIBlockOnSubmit.GetValueOnAnyThread() == 1)
	{
		RHIBlockUntilGPUIdle();
	}
}

void FMetalDynamicRHI::SubmitPayloads(TArray<FMetalPayload*>&& Payloads)
{
	if (Payloads.Num())
	{
		PendingPayloadsForSubmission.Enqueue(new TArray<FMetalPayload*>(MoveTemp(Payloads)));
	}

	if (SubmissionThread)
	{
		SubmissionThread->Kick();
	}
	else
	{
		// Since we're processing directly on the calling thread, we need to take a scope lock.
		// Multiple engine threads might be calling Submit().
		{
			FScopeLock Lock(&SubmissionCS);

			// Process the submission queue until no further progress is being made.
			while (EnumHasAnyFlags(ProcessSubmissionQueue().Status, EQueueStatus::Processed)) {}
		}
	}

	// Use this opportunity to pump the interrupt queue
	ProcessInterruptQueueUntil(nullptr);
}

static int32 GetMaxExecuteBatchSize()
{
	return
#if UE_BUILD_DEBUG
		GRHIGlobals.IsDebugLayerEnabled ? 1 :
#endif
		TNumericLimits<int32>::Max();
}

FMetalDynamicRHI::FProcessResult FMetalDynamicRHI::ProcessSubmissionQueue()
{
	SCOPED_NAMED_EVENT_TEXT("SubmissionQueue_Process", FColor::Turquoise);
	LLM_SCOPE_BYNAME(TEXT("RHIMisc/ProcessSubmissionQueue"));

	// The submission thread's only pool spans its whole lifetime (FRunnableThreadApple::PreRun/PostRun),
	// so objects autoreleased by command buffer commits would otherwise never be drained.
	MTL_SCOPED_AUTORELEASE_POOL;

	FMetalCommandQueueBase::FPayloadArray PayloadsToHandDown;
	FProcessResult Result;

	auto FlushPayloads = [&PayloadsToHandDown, &Result, DynamicRHI = this]()
	{
		if (PayloadsToHandDown.Num() > 0)
		{
			Result.Status |= EQueueStatus::Processed;
			DynamicRHI->FlushBatchedPayloads(PayloadsToHandDown);
		}
	};

	bool bProgress;
	bool bKickInterruptThread = false;

	do
	{
		bProgress = false;
		EnumRemoveFlags(Result.Status, EQueueStatus::Pending);

		// Push all pending payloads into the ordered per-device, per-pipe pending queues
		{
			TArray<FMetalPayload*>* Array;
			while (PendingPayloadsForSubmission.Dequeue(Array))
			{
				for (FMetalPayload* Payload : *Array)
				{
					Payload->Queue.PendingSubmission.Enqueue(Payload);
				}
				delete Array;
			}
		}

		//
		// Fence values for FMetalSyncPoint are determined on the submission thread,
		// where each queue has a monotonically incrementing fence value.
		//
		// We might receive work that waits on a sync point which has not yet been submitted
		// to the queue that will signal it, so we need to delay processing of those
		// payloads until the fence value is known.
		//

		// Process all queues (across all devices and adapters) to flush work.
		// Any sync point waits where the fence value is unknown will be left in the 
		// appropriate queue, to be processed the next time commands are submitted.
		ForEachQueue([&](FMetalCommandQueueBase& CurrentQueue)
		{
			while (true)
			{
				TArray<FMetalCommandQueueBase*, TInlineAllocator<GMetalMaxNumQueues>> QueuesWithPayloads;
				{
					FMetalPayload* Payload = CurrentQueue.PendingSubmission.Peek();
					if (!Payload)
						return;

					// Accumulate the list of fences to await, and their maximum values
					while (Payload->SyncPointsToWait.Index < Payload->SyncPointsToWait.Num())
					{
						FMetalSyncPointRef& SyncPoint = Payload->SyncPointsToWait[Payload->SyncPointsToWait.Index];
						if (!SyncPoint->ResolvedFence.IsSet())
						{
							// Need to wait on a sync point, but the fence value has not been resolved yet
							// (no other payloads have signaled the sync point yet).
						
							// Skip processing this queue, and move on to the next. We will retry later when
							// further work is submitted, which may contain the sync point we need.
							Result.Status |= EQueueStatus::Pending;
							return;
						}

						Payload->AddQueueFenceWait(
							SyncPoint->ResolvedFence->Fence,
							SyncPoint->ResolvedFence->Value
						);

						Payload->SyncPointsToWait.Index++;
						bProgress = true;
					}
				
					// All necessary sync points have been resolved.
					Payload->SyncPointsToWait = {};
					CurrentQueue.PendingSubmission.Pop();
					bProgress = true;

					check(!CurrentQueue.PayloadToSubmit);
					CurrentQueue.PayloadToSubmit = Payload;
					QueuesWithPayloads.Add(&CurrentQueue);
					Result.Status |= EQueueStatus::Processed;
					bKickInterruptThread = true;

					for (int32 Index = 0; Index < Payload->CommandBuffersToExecute.Num(); Index++)
					{
						FMetalCommandBuffer* CurrentCommandBuffer = Payload->CommandBuffersToExecute[Index];
						
#if !UE_BUILD_SHIPPING
						if(!Device->IsMetal4Device())
						{
							MTL::CommandBuffer* MTLCmdBuffer = CurrentCommandBuffer->GetMTLCmdBuffer();
							
							id<MTLLogContainer> logs = (__bridge id<MTLLogContainer>)MTLCmdBuffer->logs();
							for (id<MTLFunctionLog> log : logs)
							{
								MTL::FunctionLog* FunctionLog = (__bridge MTL::FunctionLog*)log;
								if(FunctionLog)
								{
									MTL::FunctionLogDebugLocation* DebugLocation = FunctionLog->debugLocation();
									
									if(DebugLocation)
									{
										UE_LOGF(LogMetal, Warning, "Shader Validation Log:\n functionName: %ls\nencoder: %ls\nline: %llu\ncolumn: %llu", *NSStringToFString(DebugLocation->functionName()), *NSStringToFString(FunctionLog->encoderLabel()), DebugLocation->line(), DebugLocation->column());
									}
								}
							}
						}
#endif
						
						CurrentQueue.OcclusionQueries.Append(MoveTemp(CurrentCommandBuffer->OcclusionQueries));
						CurrentQueue.TimestampQueries.Append(MoveTemp(CurrentCommandBuffer->TimestampQueries));
					}
				}

				// Queues with work to submit other than the current one (CurrentQueue) are performing barrier operations.
				// Submit this work first, followed by a fence signal + enqueued wait.
				for (FMetalCommandQueueBase* OtherQueue : QueuesWithPayloads)
				{
					if (OtherQueue != &CurrentQueue)
					{
						uint64 ValueSignaled = OtherQueue->FinalizePayload(true, PayloadsToHandDown);
						CurrentQueue.PayloadToSubmit->AddQueueFenceWait(OtherQueue->GetSignalEvent(), ValueSignaled);
					}
					FlushPayloads();
				}

				// Now submit the original payload
				CurrentQueue.FinalizePayload(false, PayloadsToHandDown);
				FlushPayloads();
			}
		});
	} while (bProgress);

	FlushPayloads();

	if (InterruptThread && bKickInterruptThread)
	{
		InterruptThread->Kick();
	}

	return Result;
}

uint64 FMetalCommandQueueBase::FinalizePayload(bool bRequiresSignal, FPayloadArray& PayloadsToHandDown)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(ExecuteCommandList);
	LLM_SCOPE_BYNAME(TEXT("RHIMisc/ExecuteCommandLists"));

	check(PayloadToSubmit && this == &PayloadToSubmit->Queue);
	check(PayloadToSubmit->SyncPointsToWait.Num() == 0);
	check(!PayloadToSubmit->SignalCommandBuffer);
	check(!PayloadToSubmit->ReservedResourceFenceCommandBuffer);
	
	// Keep the latest fence value in the submitted payload.
	// The interrupt thread uses this to determine when work has completed.
	PayloadToSubmit->CompletionFenceValue = ++SignalEvent.NextCompletionValue;
	PayloadToSubmit->bAlwaysSignal |= bRequiresSignal;

	// Set the fence/value pair into any sync points we need to signal.
	for (FMetalSyncPointRef& SyncPoint : PayloadToSubmit->SyncPointsToSignal)
	{
		check(!SyncPoint->ResolvedFence.IsSet());
		SyncPoint->ResolvedFence.Emplace(SignalEvent, PayloadToSubmit->CompletionFenceValue);
	}

	PayloadToSubmit->BatchedObjects.OcclusionQueries = MoveTemp(OcclusionQueries);
	PayloadToSubmit->BatchedObjects.TimestampQueries = MoveTemp(TimestampQueries);
	
	PayloadsToHandDown.Add(PayloadToSubmit);
	PayloadToSubmit = nullptr;

	return SignalEvent.NextCompletionValue;
}

void FMetalDynamicRHI::FlushBatchedPayloads(FMetalCommandQueueBase::FPayloadArray& PayloadsToSubmit)
{
	uint32 FirstPayload = 0, LastPayload = 0;

	// Wake the interrupt thread when the GPU advances SignalEvent to a payload's value, so it
	// stops polling and resolves. (The ~1ms tick and submission kick are independent backstops.)
	auto ArmCompletionKick = [this](FMetalCommandQueueBase& Queue, uint64 Value)
	{
		MTL::SharedEventNotificationFunction Kick = [this](MTL::SharedEvent*, uint64_t) { if (InterruptThread) { InterruptThread->Kick(); } };
		Queue.GetSignalEvent().MetalEvent->notifyListener(Queue.GetCompletionListener(), Value, Kick);
	};

	auto Flush = [&]()
	{
		if (FirstPayload == LastPayload)
			return;

		FMetalCommandQueueBase& Queue = PayloadsToSubmit[FirstPayload]->Queue;

		uint64 Time = FPlatformTime::Cycles64();

		// Each payload's CBs are committed as one atomic batch via CommitCommandBufferBatch.
		// On Metal 4 this maps to a single MTL4::CommandQueue::commit(CBs[], N, opts) call,
		// which is the trigger Apple requires for suspend/resume render-encoder merging
		// (see Metal4Submission.md §2.3). On Metal 3 the base-class default falls back to
		// per-CB commits — identical to the prior submission path.
		for (uint32 Index = FirstPayload; Index < LastPayload; ++Index)
		{
			FMetalPayload* Payload = PayloadsToSubmit[Index];
			check(&Payload->Queue == &Queue);

			if (Payload->CommandBuffersToExecute.Num() == 0)
			{
				continue;
			}

			// Metal 3: encodeWait gates only commands encoded after it, but the work CBs are already
			// recorded by submit time — so gate via a dedicated wait-only CB committed ahead of them.
			// Metal 4 applies the waits as queue ops in its batch commit, so the first work CB is fine.
			if (Payload->QueueFencesToWait.Num())
			{
				if (Queue.GetDevice().IsMetal4Device())
				{
					for (auto& [Fence, Value] : Payload->QueueFencesToWait)
					{
						Payload->CommandBuffersToExecute[0]->AddWaitEvent(Fence.MetalEvent, Value);
					}
				}
				else
				{
					FMetalCommandBuffer* WaitCommandBuffer = Queue.CreateCommandBuffer();
					for (auto& [Fence, Value] : Payload->QueueFencesToWait)
					{
						WaitCommandBuffer->AddWaitEvent(Fence.MetalEvent, Value);
					}
					Payload->CommandBuffersToExecute.Insert(WaitCommandBuffer, 0);
				}
			}
			Payload->CommandBuffersToExecute.Last()->AddSignalSharedEvent(Queue.GetSignalEvent().MetalEvent, Payload->CompletionFenceValue);

			for (FMetalCommandBuffer* CommandBuffer : Payload->CommandBuffersToExecute)
			{
				CommandBuffer->FlushProfilerEvents(Payload->EventStream, Time);
			}

			Queue.CommitCommandBufferBatch(Payload->CommandBuffersToExecute);

			ArmCompletionKick(Queue, Payload->CompletionFenceValue);
		}

		FirstPayload = LastPayload;
	};

	// Payloads with no work CBs can't ride one for their completion / fence signal, so they get
	// a dedicated CB that waits (if specified) then signals CompletionFenceValue. Also handles
	// the submission-side EndFrame / SubmissionEvent for every payload routed here.
	auto Signal = [&](FMetalPayload* Payload)
	{
		FMetalCommandQueueBase& Queue = Payload->Queue;

		if (Payload->CommandBuffersToExecute.Num() == 0)
		{
			FMetalCommandBuffer* CommandBuffer = Queue.CreateCommandBuffer();

			for (auto& [Fence, Value] : Payload->QueueFencesToWait)
			{
				CommandBuffer->AddWaitEvent(Fence.MetalEvent, Value);
			}

			CommandBuffer->AddSignalSharedEvent(Queue.GetSignalEvent().MetalEvent, Payload->CompletionFenceValue);
			Payload->SignalCommandBuffer = CommandBuffer;

			Queue.CommitCommandBuffer(CommandBuffer);

			ArmCompletionKick(Queue, Payload->CompletionFenceValue);
		}

		if (Payload->EndFrameEvent.IsSet())
		{
			if (Device->IsMetal4Device())
			{
				// Only publishes frames whose commits have all reported; lags a frame or two.
				FMetal4CommandQueue& Metal4Queue = static_cast<FMetal4CommandQueue&>(Payload->Queue);

				const uint32 FrameNumber = Payload->EndFrameEvent->FrameNumber;

				Payload->ExternalGPUTime = Metal4Queue.CalculateFrameGPUBusyTime(FrameNumber);
				if (Payload->ExternalGPUTime.IsSet())
				{
					Payload->EventStream.Emplace<UE::RHI::GPUProfiler::FEvent::FFrameTime>(*Payload->ExternalGPUTime);
				}

				Metal4Queue.CloseFrameWindow(FrameNumber);
			}

			Payload->EndFrameEvent->CPUTimestamp = FPlatformTime::Cycles64();
			Payload->EventStream.Emplace<UE::RHI::GPUProfiler::FEvent::FFrameBoundary>(*Payload->EndFrameEvent);
		}

		// Submission of this payload is completed. Signal the submission event if one was provided.
		if (Payload->SubmissionEvent)
		{
			Payload->SubmissionEvent->DispatchSubsequents();
		}
	};

	// Mapping updates are queue operations, ordered after everything Flush() has already committed.
	auto UpdateReservedResources = [this](FMetalPayload* Payload)
	{
		checkf(Device->SupportsReservedResources(), TEXT("Reserved resource commits require a Metal 4 device with placement sparse support."));
		FMetal4CommandQueue& Metal4Queue = static_cast<FMetal4CommandQueue&>(Payload->Queue);

		// Flush() would encode these waits ahead of the payload's first command buffer, which is after
		// the mapping update. Issue them now so the update also waits.
		for (auto& [Fence, Value] : Payload->QueueFencesToWait)
		{
			Metal4Queue.GetMTLCommandQueue()->wait(Fence.MetalEvent, Value);
		}
		Payload->QueueFencesToWait.Reset();

		// Mapping updates don't wait for earlier command buffers by themselves; without this fence they can
		// take effect under work committed before them.
		check(!Payload->ReservedResourceFenceCommandBuffer);
		Payload->ReservedResourceFenceCommandBuffer = Metal4Queue.CommitReservedResourceMappingFence();

		for (FMetalCommitReservedResourceDesc& CommitDesc : Payload->ReservedResourcesToCommit)
		{
			CommitDesc.Buffer->CommitReservedSize(Metal4Queue, CommitDesc.CommitSizeInBytes, CommitDesc.HeapReleaseIds);
		}

		// Later work doesn't wait for mapping updates by itself, in this payload's command buffers or any after it.
		Metal4Queue.WaitForReservedResourceMappingUpdates();
	};

	FMetalCommandQueueBase* PrevQueue = nullptr;
	for (FMetalPayload* Payload : PayloadsToSubmit)
	{
		if (PrevQueue != &Payload->Queue)
		{
			Flush();
			PrevQueue = &Payload->Queue;
		}

		Payload->Queue.PendingInterrupt.Enqueue(Payload);

		if (Payload->HasUpdateReservedResourcesWork())
		{
			Flush();
			UpdateReservedResources(Payload);
		}

		if (Payload->HasPreExecuteWork())
		{
			Flush();
			Payload->PreExecute();
		}

		LastPayload++;

		// Work-bearing payloads signal completion via their work CBs (in Flush). Payloads with
		// no work CBs, or with submission-side signal work, are finalised through Signal().
		if (Payload->CommandBuffersToExecute.Num() == 0 || Payload->HasSignalWork())
		{
			Flush();
			Signal(Payload);
		}
	}

	Flush();

	for (FMetalPayload* Payload : PayloadsToSubmit)
	{
		// Only set this bool to true once we'll never touch the payload again on this thread.
		// This is because the bool hands ownership to the interrupt thread, which might delete the payload.
		Payload->bSubmitted = true;
	}

	PayloadsToSubmit.Reset();	
}

void FMetalPayload::AddQueueFenceWait(FMetalSignalEvent& InFence, uint64 InValue)
{
	for (auto& [Fence, Value] : QueueFencesToWait)
	{
		if (&Fence == &InFence)
		{
			Value = FMath::Max(Value, InValue);
			return;
		}
	}

	QueueFencesToWait.Add({ InFence, InValue });
}

void FMetalSyncPoint::Wait() const
{
	checkf(GraphEvent, TEXT("This sync point was not created with a CPU event. Cannot wait for completion on the CPU."));

	if (!GraphEvent->IsComplete())
	{
		// Block the calling thread until the graph event is signaled by the interrupt thread.
		SCOPED_NAMED_EVENT_TEXT("SyncPoint_Wait", FColor::Turquoise);
		FMetalDynamicRHI::Get().ProcessInterruptQueueUntil(GraphEvent);
	}

	check(GraphEvent->IsComplete());
}

void FMetalDynamicRHI::ProcessInterruptQueueUntil(FGraphEvent* GraphEvent)
{
	if (InterruptThread)
	{
		if (GraphEvent && !GraphEvent->IsComplete())
		{
			InterruptThread->Kick();
			GraphEvent->Wait();
		}
	}
	else
	{
		// Use the current thread to process the interrupt queue until the sync point we're waiting for is signaled.
		// If GraphEvent is nullptr, process the queue until no further progress is made (assuming we can acquire the lock), then return.
		if (!GraphEvent || !GraphEvent->IsComplete())
		{
			// If we're waiting for a sync point, accumulate the idle time
			UE::Stats::FThreadIdleStats::FScopeIdle IdleScope(GraphEvent == nullptr);

		Retry:
			if (InterruptCS.TryLock())
			{
				FProcessResult Result;
				do { Result = ProcessInterruptQueue(); }
				// If we have a sync point, keep processing until the sync point is signaled.
				// Otherwise, process until no more progress is being made.
				while (GraphEvent
					? !GraphEvent->IsComplete()
					: EnumHasAllFlags(Result.Status, EQueueStatus::Processed)
				);

				InterruptCS.Unlock();
			}
			else if (GraphEvent && !GraphEvent->IsComplete())
			{
				// Failed to get the lock. Another thread is processing the interrupt queue. Try again...
				FPlatformProcess::SleepNoStats(0);
				goto Retry;
			}
		}
	}
}

void FMetalDynamicRHI::ProcessPendingCommandBuffers(TArrayView<FMetalCommandBuffer*> CommandBuffers)
{
	const double SecondsPerCycle = FPlatformTime::GetSecondsPerCycle64();

	for (FMetalCommandBuffer* CommandBuffer : CommandBuffers)
	{
		check(CommandBuffer);

#if WITH_RHI_BREADCRUMBS
		FMetalBreadcrumbProfiler::GetInstance()->ResolveBreadcrumbTrackerStream(CommandBuffer->BreadcrumbTrackerStream);
#endif

		// Every reserved slot must be resolved or its heap page leaks (see FMetal4TimestampPool).
		if (CommandBuffer->Metal4TimestampQueries.Num())
		{
			FMetal4TimestampPool* Pool = Device->GetTimestampPool();
			check(Pool);
			Pool->ResolveQueries(CommandBuffer->Metal4TimestampQueries);
		}

		uint64_t* Start = CommandBuffer->BeginWorkTimestamp;
		uint64_t* End = CommandBuffer->EndWorkTimestamp;

		// Null for internal command buffers (e.g. signal CBs) with no profiler timing slot.
		if (Start && End)
		{
			if (Device->IsMetal4Device())
			{
				// Filled by ResolveQueries above; relaxed-granularity TBDR timestamps can be coarse.
				// 0 is an unwritten slot, so a lone valid side stands in for both rather than being clamped to 0.
				if (*Start == 0 || *End == 0)
				{
					*Start = *End = FMath::Max(*Start, *End);
				}
				else if (*Start > *End)
				{
					*Start = *End;
				}
			}
			else if (CommandBuffer->CounterSamples.Num())
			{
				for (FMetalCounterSamplePtr Sample : CommandBuffer->CounterSamples)
				{
					uint64_t StartTime, EndTime;
					Sample->ResolveStageCounters(StartTime, EndTime);

					*Start = *Start > 0 ? FMath::Min(StartTime, *Start) : StartTime;
					*End = *End > 0 ? FMath::Max(EndTime, *End) : EndTime;
				}
			}
			else
			{
				// Read GPU times directly from the completed CB (no completion handler caches them).
				*Start = CommandBuffer->GetMTLCmdBuffer()->GPUStartTime() / SecondsPerCycle;
				*End = CommandBuffer->GetMTLCmdBuffer()->GPUEndTime() / SecondsPerCycle;
			}
		}

		// Run completion callbacks here (drawable release, frame-semaphore signal, ring-buffer free)
		// rather than in the async feedback handler, so they can't race the CB's deletion.
		for (const MetalCommandBufferCompletionCallback& Callback : CommandBuffer->GetCompletionCallbacks())
		{
			Callback(CommandBuffer, 0, 0, CommandBuffer->CompletionError.get());
		}

		delete CommandBuffer;
	}
}

FMetalDynamicRHI::FProcessResult FMetalDynamicRHI::ProcessInterruptQueue()
{
	SCOPED_NAMED_EVENT_TEXT("InterruptQueue_Process", FColor::Yellow);
	LLM_SCOPE_BYNAME(TEXT("RHIMisc/ProcessInterruptQueue"));

	// As in ProcessSubmissionQueue: drain objects autoreleased while resolving completed command buffers.
	MTL_SCOPED_AUTORELEASE_POOL;

	// Timer that clamps each tick to prevent false positive GPU timeouts
	// when a debugger is attached and the process is broken.
	struct FTimer
	{
		uint64 Elapsed;
		uint64 Last;

		FTimer()
			: Elapsed(0)
			, Last(FPlatformTime::Cycles64())
		{}

		void Tick()
		{
			static const uint64 MaxDeltaCycles = uint64(1.0 / FPlatformTime::GetSecondsPerCycle64()); // 1 second
			uint64 Current = FPlatformTime::Cycles64();
			Elapsed += FMath::Min(MaxDeltaCycles, Current - Last);
			Last = Current;
		}
	} static Timer;

	Timer.Tick();

	FProcessResult Result;
	ForEachQueue([&](FMetalCommandQueueBase& CurrentQueue)
	{
		while (FMetalPayload** PayloadPtr = CurrentQueue.PendingInterrupt.Peek())
		{
			FMetalPayload* Payload = *PayloadPtr;

			if (!Payload->bSubmitted)
				break;

			if (CurrentQueue.GetSignalEvent().MetalEvent->signaledValue() < Payload->CompletionFenceValue)
			{
				Result.Status |= EQueueStatus::Pending;

			#if PLATFORM_IOS
				if (GIsSuspended)
				{
					// A suspended app's GPU work does not run, so restart the clock when it resumes.
					Payload->SubmissionTime.Reset();
					break;
				}
			#endif

				// Start timing when this payload first blocks retirement.
				if (!Payload->SubmissionTime.IsSet())
				{
					Payload->SubmissionTime = Timer.Elapsed;
				}

				const float SubmissionTimeout = GMetalSubmissionTimeout;
				if (SubmissionTimeout > 0.f)
				{
					static const double CyclesPerSecond = 1.0 / FPlatformTime::GetSecondsPerCycle64();
					const uint64 TimeoutCycles = FMath::TruncToInt64(SubmissionTimeout * CyclesPerSecond);
					const uint64 ElapsedCycles = Timer.Elapsed - Payload->SubmissionTime.GetValue();

					if (ElapsedCycles > TimeoutCycles)
					{
						UE_LOGF(LogMetal, Error, "GPU timeout: a payload (%p) on the Metal command queue has not completed after %.2f seconds.", Payload, ElapsedCycles * FPlatformTime::GetSecondsPerCycle64());
						TerminateOnGPUCrash(FString::Printf(TEXT("GPU timeout: the GPU has hung (r.Metal.SubmissionTimeout=%.2f)."), SubmissionTimeout));
					}
				}
				break;
			}

			bool bFeedbackFinished = !Payload->SignalCommandBuffer || Payload->SignalCommandBuffer->IsFeedbackFinished();
			bFeedbackFinished &= !Payload->ReservedResourceFenceCommandBuffer || Payload->ReservedResourceFenceCommandBuffer->IsFeedbackFinished();
			for (FMetalCommandBuffer* CommandBuffer : Payload->CommandBuffersToExecute)
			{
				bFeedbackFinished &= CommandBuffer->IsFeedbackFinished();
			}
			if (!bFeedbackFinished)
			{
				Result.Status |= EQueueStatus::Pending;
				break;
			}

			if (!Payload->EventStream.IsEmpty())
			{			
				check(CurrentQueue.Timing);
				CurrentQueue.Timing->EventStream.Append(MoveTemp(Payload->EventStream));
			}
			
			if (Payload->Timing.IsSet())
			{
				// Switch the new timing struct into the queue. This redirects timestamp results to separate each frame's work.
				CurrentQueue.Timing = Payload->Timing.GetValue();
			}

			// Resolve query results
			{
				for (FMetalRHIRenderQuery* OcclusionQuery : Payload->BatchedObjects.OcclusionQueries)
				{
					OcclusionQuery->SampleOcclusionResult();
				}
				
				for (FMetalRHIRenderQuery* TimestampQuery : Payload->BatchedObjects.TimestampQueries)
				{
					if (!Device->IsMetal4Device())
					{
						MTL::CommandBuffer* CmdBuffer = TimestampQuery->CommandBuffer->GetMTLCmdBuffer();

						// If there are no commands in the command buffer then this can be zero
						// In this case GPU start time is also not correct - we need to fall back standard behaviour
						// Only seen empty command buffers at the very end of a frame

						// Convert seconds to microseconds
						TimestampQuery->Result = uint64(CmdBuffer->GPUEndTime()) * 1000000;
					}

					if(TimestampQuery->Result == 0)
					{
						TimestampQuery->Result = (FPlatformTime::ToMilliseconds64(mach_absolute_time()) * 1000.0);
					}
					
					TimestampQuery->Release();
				}
			}
		
			// Resolve and destroy every CB the payload owns (work CBs plus its signal and mapping fence CBs, if any).
			// The shared-event gate above guarantees their GPU work is complete.
			TArray<FMetalCommandBuffer*, TInlineAllocator<8>> PayloadCommandBuffers;
			if (Payload->ReservedResourceFenceCommandBuffer)
			{
				PayloadCommandBuffers.Add(Payload->ReservedResourceFenceCommandBuffer);
			}
			PayloadCommandBuffers.Append(Payload->CommandBuffersToExecute);
			if (Payload->SignalCommandBuffer)
			{
				PayloadCommandBuffers.Add(Payload->SignalCommandBuffer);
			}
			ProcessPendingCommandBuffers(PayloadCommandBuffers);

			// Signal the CPU events of all sync points associated with this batch.
			for (FMetalSyncPointRef& SyncPoint : Payload->SyncPointsToSignal)
			{
				if (SyncPoint->GraphEvent)
				{
					SyncPoint->GraphEvent->DispatchSubsequents();
				}
			}

			// Backing heaps that the payload's commits unmapped were last used by GPU work that has now completed.
			for (FMetalCommitReservedResourceDesc& CommitDesc : Payload->ReservedResourcesToCommit)
			{
				CommitDesc.Buffer->ReleaseRetiredReservedHeaps(CommitDesc.HeapReleaseIds);
				CommitDesc.HeapReleaseIds.Empty();
			}

			// At this point, the current command list has completed on the GPU.
			CurrentQueue.PendingInterrupt.Dequeue();
			Result.Status |= EQueueStatus::Processed;
			
			// GPU resources the payload is holding a reference to will be cleaned up here.
			// E.g. command list allocators, which get recycled on the parent device.
			delete Payload;
		}
	});

	if (GMetalGPUCrashDetected.exchange(false, std::memory_order_acquire))
	{
		TerminateOnGPUCrash(GMetalGPUCrashMessage);
	}

	return Result;
}

FMetalPayload::FMetalPayload(FMetalCommandQueueBase& Queue)
	: Queue(Queue)
	, EventStream(Queue.GetProfilerQueue())
{}

FMetalPayload::~FMetalPayload()
{
}

void FMetalPayload::PreExecute()
{
	if (PreExecuteCallback)
	{
		PreExecuteCallback(Queue.GetQueue());
	}
}

void FMetalPayload::Merge(FMetalPayload& Other)
{
	// Both payloads must target the same queue — chain CBs commit through one queue commit call.
	check(&Queue == &Other.Queue);

	// Child payloads only carry recording-time state. Submission-time fields are populated
	// by the submission pipeline on the merged parent payload AFTER this Merge runs, so the
	// child's copies must be empty. Mirrors the assert structure of VulkanSubmission.cpp:47-64.
	check(Other.SignalCommandBuffer == nullptr);
	check(Other.ReservedResourceFenceCommandBuffer == nullptr);
	check(!Other.PreExecuteCallback);
	// Commits can't be recorded inside a render pass, so a parallel child never carries any. Merging
	// one would also move its mapping update after the parent's earlier command buffers in the batch.
	check(Other.ReservedResourcesToCommit.IsEmpty());
	check(Other.CompletionFenceValue == 0);
	check(!Other.SubmissionEvent.IsValid());
	check(!Other.SubmissionTime.IsSet());
	check(!Other.Timing.IsSet());
	check(!Other.EndFrameEvent.IsSet());
	check(Other.QueueFencesToWait.IsEmpty());
	check(!Other.bSubmitted.load(std::memory_order_relaxed));

	// Append recording-time fields. SyncPointsToWait's TArray base is appended directly; the
	// Index field stays at this payload's value (submission-thread iteration state).
	CommandBuffersToExecute.Append(MoveTemp(Other.CommandBuffersToExecute));

	static_cast<TArray<FMetalSyncPointRef>&>(SyncPointsToWait).Append(MoveTemp(static_cast<TArray<FMetalSyncPointRef>&>(Other.SyncPointsToWait)));
	SyncPointsToSignal.Append(MoveTemp(Other.SyncPointsToSignal));

	// Per-CB query batches from the child's CBs. Append both arrays — the submission pipeline
	// drains them when CBs complete (see MetalSubmission.cpp:846-851).
	BatchedObjects.OcclusionQueries.Append(MoveTemp(Other.BatchedObjects.OcclusionQueries));
	BatchedObjects.TimestampQueries.Append(MoveTemp(Other.BatchedObjects.TimestampQueries));

	// Profiler event stream — child's recorded events become part of the parent's stream.
	EventStream.Append(MoveTemp(Other.EventStream));

#if WITH_RHI_BREADCRUMBS
	// Breadcrumb allocator array: the TSharedPtr is constructed once per FMetalFinalizedCommands
	// and shared across all payloads in that Finalize batch (MetalSubmission.cpp:222-237).
	// We must NOT MoveTemp out of *Other.BreadcrumbAllocators — that would empty the array seen
	// by sibling payloads that share the same TSharedPtr.
	if (Other.BreadcrumbAllocators.IsValid() && Other.BreadcrumbAllocators.Get() != BreadcrumbAllocators.Get())
	{
		if (BreadcrumbAllocators.IsValid())
		{
			// Copy-append. Each element is a TSharedRef<FRHIBreadcrumbAllocator> — cheap to copy.
			BreadcrumbAllocators->Append(*Other.BreadcrumbAllocators);
		}
		else
		{
			// Parent has nothing yet; share the child's TSharedPtr without copying contents.
			BreadcrumbAllocators = Other.BreadcrumbAllocators;
		}
	}
	// BreadcrumbRange (linked-list pair {First, Last}) is established by the engine's breadcrumb
	// tracker, not the child payload's Finalize. Children do not produce independent ranges to
	// merge — the engine threads the range through the parent's recording. Left untouched here.
#endif

	// OR the bAlwaysSignal flag: if any child wants the merged payload to signal, it must.
	bAlwaysSignal |= Other.bAlwaysSignal;
}

bool FMetalPayload::IsEmpty() const
{
	return SyncPointsToWait.IsEmpty()
		&& !HasWaitWork()
		&& !HasPreExecuteWork()
		&& !HasUpdateReservedResourcesWork()
		&& !ReservedResourceFenceCommandBuffer
		&& CommandBuffersToExecute.IsEmpty()
		&& !SignalCommandBuffer
		&& !HasSignalWork()
		&& BatchedObjects.IsEmpty()
		&& EventStream.IsEmpty()
		&& !Timing.IsSet()
		&& !EndFrameEvent.IsSet()
#if WITH_RHI_BREADCRUMBS
		&& !BreadcrumbRange
#endif
		;
}
