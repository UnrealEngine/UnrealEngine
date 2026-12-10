// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "WebRHIExecutor.h"
#include "WebRHIDevice.h"
#include "HAL/Event.h"
#include "HAL/PlatformProcess.h"
#include "HAL/RunnableThread.h"
#include "Async/TaskGraphInterfaces.h"
#include "ProfilingDebugging/CsvProfiler.h"

#if !WITH_WEBGPU_DAWN_NATIVE
#include <emscripten/proxying.h>
#include <emscripten/threading.h>
#endif

namespace UE::WebRHI
{
	FWebRHIExecutor& GetExecutor()
	{
		static FWebRHIExecutor Executor;
		return Executor;
	}

#if !WITH_WEBGPU_DAWN_NATIVE
	static void DrainOnMainThread(void* Executor)
	{
		FTaskTagScope::SetTagNone();
		static_cast<FWebRHIExecutor*>(Executor)->DrainFromEventLoop();
	}
#endif
}

void FWebRHIExecutor::Start(WGPUInstance InInstance)
{
	Instance = InInstance;
	bStopping = false;
	bThreaded = true;
#if WITH_WEBGPU_DAWN_NATIVE
	WakeEvent = FPlatformProcess::GetSynchEventFromPool(false);
	Thread = FRunnableThread::Create(this, TEXT("WebRHIExecutor"), 0, TPri_AboveNormal);
	check(Thread);
	ThreadId = Thread->GetThreadID();
#endif
}

void FWebRHIExecutor::Shutdown()
{
	if (Thread)
	{
		bStopping = true;
		WakeEvent->Trigger();
		Thread->WaitForCompletion();
		delete Thread;
		Thread = nullptr;
		// WakeEvent is never returned to the pool: a task-graph wake handler loaded before StopDrivingRHIThread may still trigger it
		bThreaded = false;
		ExecutePending();
	}
}

bool FWebRHIExecutor::IsInExecutor() const
{
#if WITH_WEBGPU_DAWN_NATIVE
	return !bThreaded || FPlatformTLS::GetCurrentThreadId() == ThreadId;
#else
	return emscripten_is_main_runtime_thread();
#endif
}

void FWebRHIExecutor::Enqueue(FTask&& Task)
{
	if (!bThreaded)
	{
		Task();
		return;
	}
	Tasks.Enqueue(MoveTemp(Task));
	ScheduleDrain();
}

void FWebRHIExecutor::ScheduleDrain()
{
#if WITH_WEBGPU_DAWN_NATIVE
	WakeEvent->Trigger();
#else
	if (!bDrainScheduled.exchange(true))
	{
		verify(emscripten_proxy_async(emscripten_proxy_get_system_queue(), emscripten_main_runtime_thread_id(), &UE::WebRHI::DrainOnMainThread, this));
	}
#endif
}

void FWebRHIExecutor::AttachRHIThread()
{
	if (!bAttachedRHIThread)
	{
		FTaskGraphInterface::Get().AttachToThread(ENamedThreads::RHIThread);
		bAttachedRHIThread = true;
	}

#if CSV_PROFILER_STATS
	FCsvProfiler::Get()->SetRHIThreadId(FPlatformTLS::GetCurrentThreadId());
#endif
	bDrivesRHIThread = true;
}

// Runs the RHI thread's tasks queued so far, not those queued while they run: those wait for the next drain, so the browser
// main thread returns to its event loop between batches
void FWebRHIExecutor::ProcessRHIThread()
{
	if (!bDrivesRHIThread)
	{
		return;
	}
	FTaskTagScope Scope(ETaskTag::ERhiThread);
	const uint64 Start = FPlatformTime::Cycles64();
	bQueueingReturn = true;
	TGraphTask<FReturnGraphTask>::CreateTask().ConstructAndDispatchWhenReady(ENamedThreads::RHIThread);
	bQueueingReturn = false;
	FTaskGraphInterface::Get().ProcessThreadUntilRequestReturn(ENamedThreads::RHIThread);
	const uint64 Cycles = FPlatformTime::Cycles64() - Start;
	RHIThreadCycles += Cycles;
	BusyCycles += Cycles;
}

void FWebRHIExecutor::Drain()
{
	const uint64 Start = FPlatformTime::Cycles64();
	ExecutePending();
	ProcessRHIThread();
	ExecutePending();
	const uint64 Cycles = FPlatformTime::Cycles64() - Start;
	if (Cycles > LongestDrainCycles)
	{
		LongestDrainCycles = Cycles;
	}
	++NumDrains;
}

void FWebRHIExecutor::DriveRHIThread()
{
	check(bThreaded);
	if (bDrivesRHIThread)
	{
		return;
	}
	EnqueueAndWait([this]() { AttachRHIThread(); });
	UE_LOGF(LogWebRHI, Display, "WebRHI: the device thread runs the RHI thread's tasks; no engine RHI thread is started");
	FTaskGraphInterface::Get().SetExternalWakeHandler(ENamedThreads::RHIThread, [this]()
	{
#if WITH_WEBGPU_DAWN_NATIVE
		const bool bIsExecutorThread = FPlatformTLS::GetCurrentThreadId() == ThreadId;
#else
		const bool bIsExecutorThread = emscripten_is_main_runtime_thread();
#endif
		if (!bIsExecutorThread || !bQueueingReturn)
		{
			ScheduleDrain();
		}
	});
	ScheduleDrain();
}

void FWebRHIExecutor::StopDrivingRHIThread()
{
	FTaskGraphInterface::Get().SetExternalWakeHandler(ENamedThreads::RHIThread, {});
	EnqueueAndWait([this]()
	{
		Drain();
		{
			FTaskTagScope Scope(ETaskTag::ERhiThread);
			FTaskGraphInterface::Get().ProcessThreadUntilIdle(ENamedThreads::RHIThread);
		}
		ExecutePending();
		bDrivesRHIThread = false;
#if CSV_PROFILER_STATS
		FCsvProfiler::Get()->SetRHIThreadId(0);
#endif
	});
}

void FWebRHIExecutor::EnqueueAndWait(FTask&& Task)
{
	if (IsInExecutor())
	{
		ExecutePending();
		Task();
		return;
	}
	FEvent* Done = FPlatformProcess::GetSynchEventFromPool(true);
	Enqueue([&Task, Done]()
	{
		Task();
		Done->Trigger();
	});
	Done->Wait();
	FPlatformProcess::ReturnSynchEventToPool(Done);
}

void FWebRHIExecutor::EnqueueAsyncAndWait(TUniqueFunction<void(FDone&& Done)>&& Task)
{
	if (IsInExecutor())
	{
		checkf(WITH_WEBGPU_DAWN_NATIVE, TEXT("WebRHI: the browser's main thread cannot wait for the GPU"));
		std::atomic<bool> bDone = false;
		ExecutePending();
		Task([&bDone]() { bDone = true; });
		while (!bDone)
		{
			wgpuInstanceProcessEvents(Instance);
			FPlatformProcess::Yield();
		}
		return;
	}
	FEvent* DoneEvent = FPlatformProcess::GetSynchEventFromPool(true);
	Enqueue([Task = MoveTemp(Task), DoneEvent]() mutable
	{
		Task([DoneEvent]() { DoneEvent->Trigger(); });
	});
	DoneEvent->Wait();
	FPlatformProcess::ReturnSynchEventToPool(DoneEvent);
}

void FWebRHIExecutor::WaitForFuture(WGPUFuture Future)
{
	check(IsInExecutor());
	UE::WebRHI::WaitForFuture(Instance, Future);
}

void FWebRHIExecutor::PollUntil(TFunctionRef<bool()> Condition)
{
	checkf(WITH_WEBGPU_DAWN_NATIVE && IsInExecutor(), TEXT("WebRHI: only the native device thread can wait for the GPU"));
	const double Start = FPlatformTime::Seconds();
	double NextReport = Start + 10.0;
	while (!Condition())
	{
		wgpuInstanceProcessEvents(Instance);
		FPlatformProcess::Yield();
		if (FPlatformTime::Seconds() > NextReport)
		{
			UE_LOGF(LogWebRHI, Log, "WebRHI: a draw has waited %.0f s for its pipeline", FPlatformTime::Seconds() - Start);
			NextReport += 10.0;
		}
	}
}

void FWebRHIExecutor::ExecutePending()
{
	if (Tasks.IsEmpty())
	{
		return;
	}
	const uint64 Start = FPlatformTime::Cycles64();
	FTask Task;
	while (Tasks.Dequeue(Task))
	{
		Task();
	}
	BusyCycles += FPlatformTime::Cycles64() - Start;
}

void FWebRHIExecutor::DrainFromEventLoop()
{
	bDrainScheduled = false;
	Drain();
}

uint32 FWebRHIExecutor::Run()
{
	while (!bStopping)
	{
		Drain();
		if (PendingCallbacks > 0)
		{
			wgpuInstanceProcessEvents(Instance);
			// Dawn reports completed GPU work only when asked, so outstanding callbacks are polled between tasks
			WakeEvent->Wait(1);
		}
		else
		{
			WakeEvent->Wait();
		}
	}
	ExecutePending();
	return 0;
}
