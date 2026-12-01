// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Async/Async.h"
#include "Async/Fundamental/Scheduler.h"
#include "Async/Future.h"
#include "CoreTypes.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTLS.h"
#include "Misc/AssertionMacros.h"
#include "Misc/Timespan.h"
#include "Online/Trace/SpanContext.h"
#include "Online/Trace/TraceIds.h"
#include "Tasks/Task.h"
#include "Templates/Function.h"
#include "TestHarness.h"

namespace UE::Online::Trace::TestUtils
{

/** True when both contexts carry the same ids, flags and origin, including whether the peer was trusted. */
inline bool IsSameContext(const FSpanContext& A, const FSpanContext& B)
{
	return A == B;
}

/** A valid context with recognizable ids, for use as an explicit or activated parent. */
inline FSpanContext MakeContext(const uint8 Seed, const ETraceFlags Flags, const ESpanContextOrigin Origin = ESpanContextOrigin::Local)
{
	uint8 TraceBytes[FTraceId::NumBytes] = {};
	uint8 SpanBytes[FSpanId::NumBytes] = {};
	TraceBytes[0] = Seed;
	TraceBytes[FTraceId::NumBytes - 1] = 0xA0;
	SpanBytes[0] = Seed;
	SpanBytes[FSpanId::NumBytes - 1] = 0x0B;
	return FSpanContext(FTraceId(TraceBytes), FSpanId(SpanBytes), Flags, Origin);
}

/** How long a test waits for work on another thread, so a deadlock stops the run instead of hanging it. */
inline const FTimespan MaxWait = FTimespan::FromSeconds(30);

/**
 * Waits for Future. Work still running after MaxWait may hold references into the test's stack, so the run stops
 * with a fatal error instead of failing the test and running the next one over memory the work still writes.
 */
template <typename ResultType>
void RequireFinished(const TFuture<ResultType>& Future)
{
	if (!Future.WaitFor(MaxWait))
	{
		LowLevelFatalError(TEXT("Work on another thread did not finish within %.0f seconds and may still use the test's stack; stopping the run."), MaxWait.GetTotalSeconds());
	}
}

/**
 * Waits for Task as RequireFinished waits for a future, stopping the run if it does not finish within MaxWait. The wait
 * may run Task on this thread, so a test of what a task sees on a worker waits under a context of its own.
 */
template <typename ResultType>
void RequireFinished(const UE::Tasks::TTask<ResultType>& Task)
{
	if (!Task.Wait(MaxWait))
	{
		LowLevelFatalError(TEXT("A task did not finish within %.0f seconds and may still use the test's stack; stopping the run."), MaxWait.GetTotalSeconds());
	}
}

/**
 * Gives UE::Tasks worker threads while it lives, when it has none, as in this test program: a task launched without
 * workers runs at once on the launching thread. Skips the test on a platform without threads.
 */
class FScopedTaskWorkers
{
public:
	FScopedTaskWorkers()
	{
		if (!FPlatformProcess::SupportsMultithreading())
		{
			SKIP("This platform runs no other threads.");
		}
		if (LowLevelTasks::FScheduler::Get().GetNumWorkers() == 0)
		{
			LowLevelTasks::FScheduler::Get().StartWorkers(/*NumForegroundWorkers*/ 2);
			bStarted = true;
		}
	}

	~FScopedTaskWorkers()
	{
		if (bStarted)
		{
			LowLevelTasks::FScheduler::Get().StopWorkers();
		}
	}

	FScopedTaskWorkers(const FScopedTaskWorkers&) = delete;
	FScopedTaskWorkers& operator=(const FScopedTaskWorkers&) = delete;

private:
	bool bStarted = false;
};

/**
 * Runs Work on a new thread and waits for it to finish, stopping the run if it does not finish within MaxWait. Skips
 * the test on a platform without threads.
 */
inline void RunOnOtherThread(TUniqueFunction<void()>&& Work)
{
	// Without threads Async would run Work right here, and a test of cross-thread behavior would prove nothing.
	if (!FPlatformProcess::SupportsMultithreading())
	{
		SKIP("This platform runs no other threads.");
	}
	const uint32 CallerThreadId = FPlatformTLS::GetCurrentThreadId();
	uint32 WorkerThreadId = CallerThreadId;
	TFuture<void> Done = Async(EAsyncExecution::Thread, [&WorkerThreadId, Work = MoveTemp(Work)]()
	{
		WorkerThreadId = FPlatformTLS::GetCurrentThreadId();
		Work();
	});
	RequireFinished(Done);
	CHECK(WorkerThreadId != CallerThreadId);
}

} // UE::Online::Trace::TestUtils
