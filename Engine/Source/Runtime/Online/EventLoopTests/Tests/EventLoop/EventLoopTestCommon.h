// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"
#include "Containers/UnrealString.h"
#include "EventLoop/IEventLoop.h"
#include "HAL/PlatformMisc.h"
#include "Misc/CString.h"
#include "Misc/MonotonicTime.h"
#include "Misc/Optional.h"
#include "Misc/Timespan.h"
#include "TestHarness.h"

#include <string>

// Prints a timespan as milliseconds in assertion output.
template <>
struct Catch::StringMaker<FTimespan>
{
	static std::string convert(const FTimespan& Value)
	{
		return std::to_string(Value.GetTotalMilliseconds()) + " ms";
	}
};

namespace UE::EventLoop
{
	// Stand-in loop for a backend the test drives directly.
	class FMockEventLoop final : public IEventLoop
	{
	public:
		virtual bool Init() override { return false; }
		virtual void RequestShutdown(FOnShutdownComplete&& OnShutdownComplete) override {}
		virtual FTimerHandle SetTimer(
			FTimerCallback&& Callback,
			FTimespan InRate,
			bool InbRepeat,
			TOptional<FTimespan> InFirstDelay) override
		{
			return FTimerHandle();
		}
		virtual void ClearTimer(FTimerHandle& InHandle, FOnTimerCleared&& OnTimerCleared) override {}
		virtual void PostAsyncTask(FAsyncTask&& Task) override {}
		virtual void Run() override {}
		virtual bool RunOnce(FTimespan WaitTime) override { return false; }
		virtual FTimespan GetLoopTime() const override { return FTimespan(); }
	};

	// Multiplier for every timing ceiling and timeout, read once from EVENTLOOP_TEST_TIME_SCALE; 1 when unset or
	// invalid. A race-detector build runs many times slower than the machine the ceilings were sized for.
	inline double GetEventLoopTestTimeScale()
	{
		static const double TimeScale = []()
		{
			const FString Value = FPlatformMisc::GetEnvironmentVariable(TEXT("EVENTLOOP_TEST_TIME_SCALE"));
			const double Parsed = Value.IsEmpty() ? 1.0 : FCString::Atod(*Value);
			return Parsed > 0.0 ? Parsed : 1.0;
		}();
		return TimeScale;
	}

	inline FTimespan ScaleEventLoopTestBound(FTimespan Bound)
	{
		return Bound * GetEventLoopTestTimeScale();
	}

	inline FMonotonicTimeSpan ScaleEventLoopTestTimeout(FMonotonicTimeSpan Timeout)
	{
		return FMonotonicTimeSpan::FromSeconds(Timeout.ToSeconds() * GetEventLoopTestTimeScale());
	}
} // UE::EventLoop
