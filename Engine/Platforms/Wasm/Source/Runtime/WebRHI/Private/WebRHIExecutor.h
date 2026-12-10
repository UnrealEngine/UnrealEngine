// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "WebRHICommon.h"
#include "HAL/Runnable.h"
#include "Templates/Function.h"
#include "Containers/Queue.h"

class FEvent;
class FRunnableThread;

// The only thread that calls the GPU API. Tasks run in the order they are enqueued. Native: a dedicated thread. Browser: the
// main thread, which owns the device and the canvas; tasks reach it through the proxying queue and never block it.
// With DriveRHIThread it is also UE's RHI thread: the task graph wakes it, and it runs the RHI thread's tasks between its own.
class FWebRHIExecutor final : public FRunnable
{
public:
	using FTask = TUniqueFunction<void()>;
	using FDone = TUniqueFunction<void()>;

	void Start(WGPUInstance InInstance);
	void Shutdown();

	void Enqueue(FTask&& Task);
	void EnqueueAndWait(FTask&& Task);
	// Runs Task on the executor and blocks the caller until Task's Done runs, which may be from a later GPU callback
	void EnqueueAsyncAndWait(TUniqueFunction<void(FDone&& Done)>&& Task);
	bool IsInExecutor() const;

	// Game thread
	void DriveRHIThread();
	void StopDrivingRHIThread();

	// Callbacks that fire from wgpuInstanceProcessEvents keep the native executor polling while any are outstanding
	void BeginPendingCallback() { ++PendingCallbacks; }
	void EndPendingCallback() { --PendingCallbacks; }
	// Native executor only
	void WaitForFuture(WGPUFuture Future);
	// Native executor thread: processes GPU events until Condition holds
	void PollUntil(TFunctionRef<bool()> Condition);

	virtual uint32 Run() override;

	void DrainFromEventLoop();

	// Time spent running tasks since the last call, in FPlatformTime::Cycles64 units
	uint64 ConsumeBusyCycles() { return BusyCycles.exchange(0); }
	// Longest single drain (one wake of the device thread) since the last call, and how many drains ran
	uint64 ConsumeLongestDrainCycles() { return LongestDrainCycles.exchange(0); }
	uint64 ConsumeNumDrains() { return NumDrains.exchange(0); }
	// Time spent running the RHI thread's tasks when this thread drives it (also counted in ConsumeBusyCycles)
	uint64 ConsumeRHIThreadCycles() { return RHIThreadCycles.exchange(0); }
	bool DrivesRHIThread() const { return bDrivesRHIThread; }

private:
	void ExecutePending();
	void ScheduleDrain();
	void Drain();
	void AttachRHIThread();
	void ProcessRHIThread();

	WGPUInstance Instance = nullptr;
	FRunnableThread* Thread = nullptr;
	FEvent* WakeEvent = nullptr;
	// Lock-free, so the browser main thread never parks on it: a parked main thread runs proxied calls, a drain among them
	TQueue<FTask, EQueueMode::Mpsc> Tasks;
	std::atomic<bool> bStopping = false;
	std::atomic<int32> PendingCallbacks = 0;
	std::atomic<uint64> BusyCycles = 0;
	std::atomic<uint64> LongestDrainCycles = 0;
	std::atomic<uint64> NumDrains = 0;
	std::atomic<uint64> RHIThreadCycles = 0;
	uint32 ThreadId = 0;
	bool bThreaded = false;
	std::atomic<bool> bDrainScheduled = false;
	std::atomic<bool> bDrivesRHIThread = false;
	// Executor thread: the task graph has no detach, so the thread attaches to ENamedThreads::RHIThread once
	bool bAttachedRHIThread = false;
	// Executor thread: the return task it queues to end a batch must not schedule another drain
	bool bQueueingReturn = false;
};

namespace UE::WebRHI
{
	FWebRHIExecutor& GetExecutor();

	// Mode for callbacks the executor waits on: polled natively, spontaneous in the browser's event loop
	inline constexpr WGPUCallbackMode ExecutorCallbackMode = WITH_WEBGPU_DAWN_NATIVE ? WGPUCallbackMode_AllowProcessEvents : WGPUCallbackMode_AllowSpontaneous;
}
