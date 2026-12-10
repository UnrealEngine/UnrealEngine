// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "WebRHIQueue.h"
#include "WebRHIExecutor.h"

namespace UE::WebRHI
{
	FWebRHIQueue& GetQueue()
	{
		static FWebRHIQueue Queue;
		return Queue;
	}
}

void FWebRHIQueue::Init(const FWebRHIDevice& InDevice)
{
	Device = &InDevice;
}

void FWebRHIQueue::Shutdown()
{
#if WITH_WEBGPU_DAWN_NATIVE
	WaitForIdle();
#endif
	Pending.Empty();
	Futures.Empty();
	Device = nullptr;
}

uint64 FWebRHIQueue::Submit(WGPUCommandBuffer CommandBuffer)
{
	const uint64 Serial = ++SubmittedSerial;
	if (CommandBuffer)
	{
		wgpuQueueSubmit(Device->Queue, 1, &CommandBuffer);
	}

	FWebRHIExecutor& Executor = UE::WebRHI::GetExecutor();
	Executor.BeginPendingCallback();
	WGPUQueueWorkDoneCallbackInfo Callback = WGPU_QUEUE_WORK_DONE_CALLBACK_INFO_INIT;
	Callback.mode = UE::WebRHI::ExecutorCallbackMode;
	Callback.userdata1 = this;
	Callback.userdata2 = reinterpret_cast<void*>(uintptr_t(Serial));
	Callback.callback = [](WGPUQueueWorkDoneStatus Status, WGPUStringView Message, void* UserData1, void* UserData2)
	{
		UE::WebRHI::GetExecutor().EndPendingCallback();
		if (Status != WGPUQueueWorkDoneStatus_Success)
		{
			UE_LOGF(LogWebRHI, Warning, "onSubmittedWorkDone: status %d: %ls", int32(Status), *UE::WebRHI::ToString(Message));
		}
		static_cast<FWebRHIQueue*>(UserData1)->OnWorkDone(uint64(uintptr_t(UserData2)));
	};
	Futures.Emplace(Serial, wgpuQueueOnSubmittedWorkDone(Device->Queue, Callback));
	return Serial;
}

void FWebRHIQueue::OnWorkDone(uint64 Serial)
{
	if (Serial > CompletedSerial.load(std::memory_order_relaxed))
	{
		CompletedSerial.store(Serial, std::memory_order_release);
	}
	const uint64 Completed = CompletedSerial.load(std::memory_order_relaxed);
	Futures.RemoveAll([Completed](const TPair<uint64, WGPUFuture>& Entry) { return Entry.Key <= Completed; });

	TArray<TUniqueFunction<void()>> Due;
	for (TPair<uint64, TUniqueFunction<void()>>& Entry : Pending)
	{
		if (Entry.Key <= Completed)
		{
			Due.Add(MoveTemp(Entry.Value));
		}
	}

	Pending.RemoveAll([Completed](const TPair<uint64, TUniqueFunction<void()>>& Entry) { return Entry.Key <= Completed; });
	for (TUniqueFunction<void()>& Callback : Due)
	{
		Callback();
	}
}

void FWebRHIQueue::OnCompleted(uint64 Serial, TUniqueFunction<void()>&& Callback)
{
	if (Serial <= GetCompletedSerial())
	{
		Callback();
		return;
	}
	Pending.Emplace(Serial, MoveTemp(Callback));
}

void FWebRHIQueue::WaitForSerial(uint64 Serial)
{
	check(Serial <= SubmittedSerial);
	while (GetCompletedSerial() < Serial)
	{
		WGPUFuture Future = { 0 };
		for (const TPair<uint64, WGPUFuture>& Entry : Futures)
		{
			if (Entry.Key >= Serial)
			{
				Future = Entry.Value;
				break;
			}
		}
		check(Future.id != 0);
		UE::WebRHI::GetExecutor().WaitForFuture(Future);
	}
}

void FWebRHIQueue::WaitForIdle()
{
	if (SubmittedSerial > GetCompletedSerial())
	{
		WaitForSerial(SubmittedSerial);
	}
}
