// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Ticker.h"
#include "HAL/CriticalSection.h"
#include "Templates/SharedPointer.h"

#include <atomic>

namespace UE::FileSystemToolset::Private
{
	class FTrackedAsyncWork final
	{
	public:
		~FTrackedAsyncWork();
		bool IsCancellationRequested() const { return bCancellationRequested.load(); }
		void RequestCancellation();
		void ClearTickerHandle();
		void SetTickerHandle(FTSTicker::FDelegateHandle InTickerHandle);

	private:
		std::atomic<bool> bCancellationRequested{false};
		FCriticalSection TickerLock;
		FTSTicker::FDelegateHandle TickerHandle;
	};

	TSharedPtr<FTrackedAsyncWork, ESPMode::ThreadSafe> BeginTrackedAsyncWork();
	void InitializeTrackedAsyncWork();
	void ShutdownTrackedAsyncWork();
}
