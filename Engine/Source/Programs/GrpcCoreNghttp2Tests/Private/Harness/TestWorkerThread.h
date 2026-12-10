// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// Test worker threads that need no task graph. The engine's async thread helper frees its own thread through a
// task-graph task, which with no task-graph workers runs inline on the helper itself (a self-join on POSIX).
// RunOnTestThread runs Fn on an FRunnableThread that is owned by a registry and joined by another thread: the
// next RunOnTestThread call reaps finished workers, JoinAllTestThreads joins the rest (call it at teardown).
// The returned future completes after Fn has run and been destroyed.

#pragma once

#include "CoreMinimal.h"
#include "Async/Future.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "HAL/Runnable.h"
#include "HAL/RunnableThread.h"
#include "Logging/LogMacros.h"
#include "Misc/ScopeLock.h"
#include "Templates/UniquePtr.h"

#include <atomic>
#include <cstdio>
#include <cstdlib>

namespace UE::Grpc::TestThreads
{
class FTestWorker final : public FRunnable
{
public:
	FTestWorker(TUniqueFunction<void()> InFn, TPromise<void> InPromise)
		: Fn(MoveTemp(InFn)), Promise(MoveTemp(InPromise))
	{
	}

	bool IsDone() const { return bDone.load(); }

	// Joins the thread. Never call from the worker itself.
	void Join()
	{
		if (Thread.IsValid())
		{
			Thread->WaitForCompletion();
			Thread.Reset();
		}
	}

	void Start(const TCHAR* Name)
	{
		Thread.Reset(FRunnableThread::Create(this, Name, 0, TPri_Normal));
		check(Thread.IsValid());
	}

	virtual uint32 Run() override
	{
		Fn();
		Fn = nullptr; // destroy captures before the future completes
		bDone = true;
		Promise.SetValue();
		return 0;
	}

private:
	TUniqueFunction<void()> Fn;
	TPromise<void> Promise;
	std::atomic<bool> bDone{false};
	TUniquePtr<FRunnableThread> Thread;
};

struct FRegistry
{
	FCriticalSection Lock;
	TArray<TUniquePtr<FTestWorker>> Workers;
	int32 NextIndex = 0;
};

inline FRegistry& GetRegistry()
{
	static FRegistry Registry;
	return Registry;
}

// Joins finished workers (or all workers when bAll).
inline void ReapTestThreads(bool bAll)
{
	FRegistry& Registry = GetRegistry();
	TArray<TUniquePtr<FTestWorker>> ToJoin;
	{
		FScopeLock ScopeLock(&Registry.Lock);
		for (int32 Index = Registry.Workers.Num() - 1; Index >= 0; --Index)
		{
			if (bAll || Registry.Workers[Index]->IsDone())
			{
				ToJoin.Add(MoveTemp(Registry.Workers[Index]));
				Registry.Workers.RemoveAtSwap(Index);
			}
		}
	}
	for (TUniquePtr<FTestWorker>& Worker : ToJoin)
	{
		Worker->Join();
	}
}

// Process exit hook installed when a worker was leaked: the run must fail even if every test case passed. It runs
// after the test session returned (the reports are already written) and ends the process with exit code 1, without
// running the remaining exit handlers and static destructors (they could race the hung worker).
inline void FailProcessForLeakedTestThreads()
{
	std::fputs("GrpcTestWorker: a test worker thread never finished (leaked); failing the run with exit code 1\n", stderr);
	std::fflush(nullptr);
	_Exit(1); // global: std::_Exit is missing from some platform C++ libraries
}

// Joins every worker. A worker that is not done after the deadline (for example a failed REQUIRE left it looping on
// stack state) is logged and leaked on purpose: joining it would hang teardown, deleting it would free a live thread.
// A leak fails the run: the process exit code becomes 1 (FailProcessForLeakedTestThreads), because Catch2 has already
// counted the results when the global teardown calls this. Returns the number of leaked workers.
inline int32 JoinAllTestThreads(double TimeoutSeconds = 30.0)
{
	FRegistry& Registry = GetRegistry();
	TArray<TUniquePtr<FTestWorker>> ToJoin;
	{
		FScopeLock ScopeLock(&Registry.Lock);
		ToJoin = MoveTemp(Registry.Workers);
		Registry.Workers.Reset();
	}
	const double Deadline = FPlatformTime::Seconds() + TimeoutSeconds;
	int32 Leaked = 0;
	for (TUniquePtr<FTestWorker>& Worker : ToJoin)
	{
		while (!Worker->IsDone() && FPlatformTime::Seconds() < Deadline)
		{
			FPlatformProcess::Sleep(0.01f);
		}
		if (Worker->IsDone())
		{
			Worker->Join();
		}
		else
		{
			UE_LOGF(LogTemp, Error, "GrpcTestWorker did not finish within %.0f s; leaking it and failing the run.", TimeoutSeconds);
			(void)Worker.Release();
			++Leaked;
		}
	}
	static std::atomic<bool> bExitHookInstalled{false};
	if (Leaked > 0 && !bExitHookInstalled.exchange(true))
	{
		std::atexit(&FailProcessForLeakedTestThreads);
	}
	return Leaked;
}

inline TFuture<void> RunOnTestThread(TUniqueFunction<void()> Fn)
{
	ReapTestThreads(false);
	TPromise<void> Promise;
	TFuture<void> Future = Promise.GetFuture();
	if (!FPlatformProcess::SupportsMultithreading())
	{
		// No threads on this platform: run inline, as the engine async helper does.
		Fn();
		Fn = nullptr;
		Promise.SetValue();
		return Future;
	}
	TUniquePtr<FTestWorker> Worker = MakeUnique<FTestWorker>(MoveTemp(Fn), MoveTemp(Promise));
	FRegistry& Registry = GetRegistry();
	FString Name;
	{
		FScopeLock ScopeLock(&Registry.Lock);
		Name = FString::Printf(TEXT("GrpcTestWorker %d"), Registry.NextIndex++);
	}
	// Start before registering so a concurrent reap never sees a worker whose thread handle is not set yet.
	Worker->Start(*Name);
	{
		FScopeLock ScopeLock(&Registry.Lock);
		Registry.Workers.Add(MoveTemp(Worker));
	}
	return Future;
}

// Scope guard for tests whose workers use the test's own stack state. On scope exit, including a failed REQUIRE
// (it throws), it calls Stop (when set) and then waits for every future in Futures. Declare it after everything the
// workers use and before starting them, so it runs first on unwinding:
//   TArray<TFuture<void>> Workers;
//   FJoinTestThreadsOnExit JoinWorkers(Workers, [&bStop]() { bStop = true; });
// or, for one worker: TFuture<void> Worker; FJoinTestThreadsOnExit JoinWorker(Worker); Worker = RunOnTestThread(...);
// A worker still running after TimeoutSeconds would use freed stack state, so that is a Fatal error with a clear
// message instead of a later access violation.
class FJoinTestThreadsOnExit
{
public:
	explicit FJoinTestThreadsOnExit(TArray<TFuture<void>>& InFutures, TFunction<void()> InStop = nullptr, double InTimeoutSeconds = 30.0)
		: Futures(&InFutures), Stop(MoveTemp(InStop)), TimeoutSeconds(InTimeoutSeconds)
	{
	}

	explicit FJoinTestThreadsOnExit(TFuture<void>& InFuture, TFunction<void()> InStop = nullptr, double InTimeoutSeconds = 30.0)
		: SingleFuture(&InFuture), Stop(MoveTemp(InStop)), TimeoutSeconds(InTimeoutSeconds)
	{
	}

	~FJoinTestThreadsOnExit()
	{
		if (Stop)
		{
			Stop();
		}
		const double Deadline = FPlatformTime::Seconds() + TimeoutSeconds;
		if (SingleFuture != nullptr)
		{
			WaitOrDie(*SingleFuture, Deadline);
		}
		if (Futures != nullptr)
		{
			for (TFuture<void>& Future : *Futures)
			{
				WaitOrDie(Future, Deadline);
			}
		}
	}

	FJoinTestThreadsOnExit(const FJoinTestThreadsOnExit&) = delete;
	FJoinTestThreadsOnExit& operator=(const FJoinTestThreadsOnExit&) = delete;

private:
	void WaitOrDie(TFuture<void>& Future, double Deadline) const
	{
		if (Future.IsValid() && !Future.WaitFor(FTimespan::FromSeconds(FMath::Max(0.0, Deadline - FPlatformTime::Seconds()))))
		{
			UE_LOGF(LogTemp, Fatal, "GrpcTestWorker still running %.0f s after its test scope ended; it would use freed test state", TimeoutSeconds);
		}
	}

	TArray<TFuture<void>>* Futures = nullptr;
	TFuture<void>* SingleFuture = nullptr;
	TFunction<void()> Stop;
	double TimeoutSeconds;
};
}
