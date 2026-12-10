// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "WebRHIDevice.h"
#include "Templates/Function.h"

// The GPU timeline as the executor sees it. Executor thread only, except GetCompletedSerial.
class FWebRHIQueue
{
public:
	void Init(const FWebRHIDevice& InDevice);
	void Shutdown();

	const FWebRHIDevice& GetDevice() const { return *Device; }

	// The serial the next submission gets; work recorded now completes with it
	uint64 GetPendingSerial() const { return SubmittedSerial + 1; }
	uint64 GetSubmittedSerial() const { return SubmittedSerial; }
	uint64 GetCompletedSerial() const { return CompletedSerial.load(std::memory_order_acquire); }

	uint64 Submit(WGPUCommandBuffer CommandBuffer);
	// Runs Callback once the GPU has finished every submission up to Serial
	void OnCompleted(uint64 Serial, TUniqueFunction<void()>&& Callback);
	// Native executor only; elsewhere wait with OnCompleted
	void WaitForSerial(uint64 Serial);
	void WaitForIdle();

private:
	void OnWorkDone(uint64 Serial);

	const FWebRHIDevice* Device = nullptr;
	uint64 SubmittedSerial = 0;
	std::atomic<uint64> CompletedSerial = 0;
	TArray<TPair<uint64, WGPUFuture>> Futures;
	TArray<TPair<uint64, TUniqueFunction<void()>>> Pending;
};

namespace UE::WebRHI
{
	FWebRHIQueue& GetQueue();

	inline const FWebRHIDevice& GetDevice()
	{
		return GetQueue().GetDevice();
	}
}
