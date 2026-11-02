// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Ticker.h"
#include "Templates/SharedPointer.h"

#include <atomic>

class UAsyncFunctionResult;

namespace UE::AgentPluginToolset::Private
{
	class FTrackedAsyncWork final
	{
	public:
		~FTrackedAsyncWork();
		bool IsCancellationRequested() const { return bCancellationRequested.load(); }
		void RequestCancellation() { bCancellationRequested.store(true); }
		void SetTimeoutHandle(FTSTicker::FDelegateHandle InTimeoutHandle) { TimeoutHandle = InTimeoutHandle; }

	private:
		std::atomic<bool> bCancellationRequested{false};
		FTSTicker::FDelegateHandle TimeoutHandle;
	};

	TSharedPtr<FTrackedAsyncWork, ESPMode::ThreadSafe> BeginTrackedAsyncWork();
	void InitializeTrackedAsyncWork();
	void ScheduleCapabilityDiscoveryTimeout(const TSharedRef<FTrackedAsyncWork, ESPMode::ThreadSafe>& Work, UAsyncFunctionResult& Result);
	void ShutdownTrackedAsyncWork();
}
