// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Async/Async.h"
#include "Async/ManualResetEvent.h"
#include "Misc/MonotonicTime.h"
#include "Templates/SharedPointer.h"

namespace UE::PixelStreaming2
{
	template <typename T>
	void DoOnGameThread(T&& Func)
	{
		if (IsInGameThread())
		{
			Func();
		}
		else
		{
			AsyncTask(ENamedThreads::GameThread, [Func]() { Func(); });
		}
	}

	template <typename T>
	void DoOnGameThreadAndWait(uint32 Timeout, T&& Func)
	{
		if (IsInGameThread())
		{
			Func();
		}
		else
		{
			// Shared with the task because the task can outlive this wait when it times out
			TSharedRef<UE::FManualResetEvent> TaskEvent = MakeShared<UE::FManualResetEvent>();
			AsyncTask(ENamedThreads::GameThread, [Func, TaskEvent]() {
				Func();
				TaskEvent->Notify();
			});
			if (Timeout == MAX_uint32)
			{
				TaskEvent->Wait();
			}
			else
			{
				TaskEvent->WaitFor(UE::FMonotonicTimeSpan::FromMilliseconds(Timeout));
			}
		}
	}
} // namespace UE::PixelStreaming2
