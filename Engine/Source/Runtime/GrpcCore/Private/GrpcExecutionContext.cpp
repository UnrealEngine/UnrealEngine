// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "GrpcCore/GrpcExecutionContext.h"
#include "GrpcCore/GrpcExecutionContextInternal.h"

#include "Containers/BackgroundableTicker.h"
#include "GrpcCore/GrpcCoreModule.h"
#include "HAL/CriticalSection.h"
#include "HAL/PlatformTime.h"
#include "Misc/ScopeLock.h"

#include <atomic>

namespace UE::Grpc
{
namespace
{
// Users of the game-thread test clock (EnableGameThreadTestClock).
std::atomic<int32> GGameThreadTestClockUsers{0};

// TIMERS: each timer has two absolute deadlines:
// - real: FPlatformTime::Seconds() at AddTimer + delay (wall clock; the production behavior);
// - context clock: the context clock at AddTimer + delay.
// A timer fires at the first drain where its real deadline has passed or, only while the game-thread test clock is
// enabled (EnableGameThreadTestClock), its context-clock deadline has. Production ignores the context clock: under a
// fixed time step (-benchmark, UseFixedTimeStep) the ticker's DeltaTime can outrun the wall clock and would fire
// deadlines early.
// The context clock advances by real time between drains and, at each drain, to the later of (clock at the previous drain + the ticker's DeltaTime) and its
// current value, so a timer added in the middle of a long tick is not aged by the part of that tick before it
// existed, and the clock never runs backward when a delta is shorter than the real time it already counted (a
// clamped delta, or a synthetic one). A test that enables the test clock and ticks the core ticker with a synthetic
// delta fast-forwards it (the virtual-time test seam); real time between ticks counts as well, so such a test arms
// its timers right after a tick.
// The ticker delegate stays registered from the first Post / AddTimer until shutdown, so the context clock
// sees every tick (an idle context would otherwise attribute a whole tick delta to a timer added mid-tick).
class FGameThreadExecutionContext final : public IGrpcExecutionContext
{
public:
	virtual ~FGameThreadExecutionContext() override
	{
		// Static teardown without ShutdownGameThreadExecutionContext(): destroying a queued task here could
		// run its dropped-task path (user continuations, promise fulfillment) while the process is being torn
		// down. Leak what is still queued instead (nothing runs; nothing is reported broken).
		if (Tasks.Num() > 0 || Timers.Num() > 0)
		{
			new TArray<TUniqueFunction<void()>>(MoveTemp(Tasks));
			new TArray<FTimer>(MoveTemp(Timers));
		}
	}

	virtual void Post(TUniqueFunction<void()> Task) override
	{
		uint64 RegisterGeneration = 0;
		bool bRejected = false;
		{
			FScopeLock Lock(&Mutex);
			if (bShutDown)
			{
				bRejected = true;
			}
			else
			{
				Tasks.Add(MoveTemp(Task));
				RegisterGeneration = MarkTickerNeeded();
			}
		}
		if (bRejected)
		{
			// Outside the lock: a dropped-task-aware task completes its call from its destructor.
			Task = nullptr;
			UE_LOGF(LogGrpcCore, Verbose, "Dropped a task posted to the game-thread gRPC context after it shut down");
			return;
		}
		if (RegisterGeneration != 0)
		{
			RegisterTicker(RegisterGeneration);
		}
	}

	virtual FGrpcTimerHandle AddTimer(double DelaySeconds, TUniqueFunction<void()> Fn) override
	{
		FGrpcTimerHandle Handle;
		uint64 RegisterGeneration = 0;
		{
			FScopeLock Lock(&Mutex);
			if (bShutDown)
			{
				return Handle; // Fn is destroyed on return, outside the lock
			}
			Handle.Id = ++NextTimerId;
			const double Delay = FMath::Max(0.0, DelaySeconds);
			const double RealNow = FPlatformTime::Seconds();
			FTimer& Timer = Timers.AddDefaulted_GetRef();
			Timer.Id = Handle.Id;
			Timer.ClockDeadline = ClockNowLocked(RealNow) + Delay;
			Timer.RealDeadline = RealNow + Delay;
			Timer.Fn = MoveTemp(Fn);
			RegisterGeneration = MarkTickerNeeded();
		}
		if (RegisterGeneration != 0)
		{
			RegisterTicker(RegisterGeneration);
		}
		return Handle;
	}

	virtual void CancelTimer(FGrpcTimerHandle Handle) override
	{
		if (!Handle.IsValid())
		{
			return;
		}
		// Move the callback out under the lock but destroy it outside (its captures may re-enter).
		TUniqueFunction<void()> Dead;
		{
			FScopeLock Lock(&Mutex);
			const int32 Index = Timers.IndexOfByPredicate([&Handle](const FTimer& T) { return T.Id == Handle.Id; });
			if (Index != INDEX_NONE)
			{
				Dead = MoveTemp(Timers[Index].Fn);
				Timers.RemoveAt(Index);
			}
		}
	}

	virtual bool IsCurrent() const override { return IsInGameThread(); }

	// Game thread. Runs the queued tasks (and the ones they post) now. Bounded so a task that keeps
	// re-posting itself cannot hang shutdown.
	int32 DrainTasksNow()
	{
		static constexpr int32 MaxRounds = 64;
		int32 Ran = 0;
		for (int32 Round = 0; Round < MaxRounds; ++Round)
		{
			TArray<TUniqueFunction<void()>> Batch;
			{
				FScopeLock Lock(&Mutex);
				Batch = MoveTemp(Tasks);
				Tasks.Reset();
			}
			if (Batch.IsEmpty())
			{
				return Ran;
			}
			for (TUniqueFunction<void()>& Task : Batch)
			{
				Task();
				++Ran;
			}
		}
		UE_LOGF(LogGrpcCore, Warning, "The game-thread gRPC context still had queued tasks after %d drain rounds", MaxRounds);
		return Ran;
	}

	void Shutdown()
	{
		const int32 Delivered = DrainTasksNow();

		TArray<TUniqueFunction<void()>> Late;
		TArray<FTimer> DeadTimers;
		FTSTicker::FDelegateHandle Handle;
		{
			FScopeLock Lock(&Mutex);
			bShutDown = true;
			Late = MoveTemp(Tasks); // posted by another thread between the drain and the flag
			Tasks.Reset();
			DeadTimers = MoveTemp(Timers);
			Timers.Reset();
			Handle = TickerHandle;
			TickerHandle.Reset();
			bTickerRegistered = false;
			++TickerGeneration; // a registration still in flight (RegisterTicker) or a stale delegate is now dead
		}
		if (Handle.IsValid())
		{
			FTSTicker::RemoveTicker(Handle);
		}
		// Late tasks are ordinary game-thread work: run them (anything they post now is dropped at once).
		for (TUniqueFunction<void()>& Task : Late)
		{
			Task();
		}
		const int32 Dropped = DeadTimers.Num();
		DeadTimers.Reset(); // unfired timer closures destroyed outside the lock
		UE_LOGF(LogGrpcCore, Log, "Game-thread gRPC context shut down: delivered %d pending task(s), dropped %d pending timer(s)",
			Delivered + Late.Num(), Dropped);
	}

	void Restart()
	{
		FScopeLock Lock(&Mutex);
		bShutDown = false;
	}

private:
	struct FTimer
	{
		uint64 Id = 0;
		double ClockDeadline = 0.0; // context clock (see TIMERS above)
		double RealDeadline = 0.0;  // FPlatformTime::Seconds()
		TUniqueFunction<void()> Fn;
	};

	// Caller holds Mutex. The context clock now (see TIMERS above).
	double ClockNowLocked(double RealNow) const
	{
		return ClockAtDrain + FMath::Max(0.0, RealNow - RealAtDrain);
	}

	// Caller holds Mutex. Returns the registration generation when the caller must register the ticker delegate
	// (RegisterTicker, outside the lock), else 0. A new registration re-anchors the context clock at the current
	// time (it saw no ticks while unregistered).
	uint64 MarkTickerNeeded()
	{
		if (bTickerRegistered)
		{
			return 0;
		}
		bTickerRegistered = true;
		++TickerGeneration;
		const double RealNow = FPlatformTime::Seconds();
		ClockAtDrain = bClockStarted ? ClockNowLocked(RealNow) : RealNow;
		RealAtDrain = RealNow;
		bClockStarted = true;
		return TickerGeneration;
	}

	// Any thread, outside the lock. Registers the delegate for Generation (from MarkTickerNeeded). Shutdown (and a
	// Restart plus a new registration after it) may have run between MarkTickerNeeded and here: a stale generation
	// removes its delegate again instead of becoming a second one that would drain (and advance the clock) twice.
	void RegisterTicker(uint64 Generation)
	{
		TWeakPtr<FGameThreadExecutionContext, ESPMode::ThreadSafe> WeakSelf =
			StaticCastSharedRef<FGameThreadExecutionContext>(this->AsShared());
		FTSTicker::FDelegateHandle Handle = FTSBackgroundableTicker::GetCoreTicker().AddTicker(TEXT("GrpcGameThreadContext"), 0.0f,
			[WeakSelf, Generation](float DeltaTime) -> bool
			{
				if (TSharedPtr<FGameThreadExecutionContext, ESPMode::ThreadSafe> Self = WeakSelf.Pin())
				{
					return Self->Drain(DeltaTime, Generation);
				}
				return false;
			});
		bool bStale = false;
		{
			FScopeLock Lock(&Mutex);
			bStale = Generation != TickerGeneration || bShutDown;
			if (!bStale)
			{
				TickerHandle = Handle; // kept for Shutdown's RemoveTicker
			}
		}
		if (bStale)
		{
			FTSTicker::RemoveTicker(Handle);
		}
	}

	// Returns true to stay registered (always, until shutdown: the context clock must see every tick). A delegate
	// of an older registration generation (see RegisterTicker) does nothing and unregisters.
	bool Drain(float DeltaTime, uint64 Generation)
	{
		// Batch: tasks posted while this batch runs go to the next tick.
		TArray<TUniqueFunction<void()>> Batch;
		{
			FScopeLock Lock(&Mutex);
			if (Generation != TickerGeneration)
			{
				return false;
			}
			const double RealNow = FPlatformTime::Seconds();
			// Timers added since the previous drain were armed against ClockNowLocked (which counted the real time
			// since it): never move the clock back below that.
			ClockAtDrain = FMath::Max(ClockAtDrain + FMath::Max(0.0, (double)DeltaTime), ClockNowLocked(RealNow));
			RealAtDrain = RealNow;
			Batch = MoveTemp(Tasks);
			Tasks.Reset();
		}
		for (TUniqueFunction<void()>& Task : Batch)
		{
			Task();
		}
		Batch.Reset();

		// Collect the timers due at this tick, then fire them one at a time so a callback can cancel a
		// sibling that expired in the same tick. Timers added by the tasks above are judged by their own
		// deadlines (not aged by this tick's delta).
		TArray<uint64, TInlineAllocator<8>> Expired;
		{
			FScopeLock Lock(&Mutex);
			const double RealNow = FPlatformTime::Seconds();
			const double ClockNow = ClockNowLocked(RealNow);
			const bool bVirtualTime = IsGameThreadTestClockEnabled();
			for (const FTimer& Timer : Timers)
			{
				if ((bVirtualTime && Timer.ClockDeadline <= ClockNow) || Timer.RealDeadline <= RealNow)
				{
					Expired.Add(Timer.Id);
				}
			}
		}
		for (const uint64 Id : Expired)
		{
			TUniqueFunction<void()> Fn;
			{
				FScopeLock Lock(&Mutex);
				const int32 Index = Timers.IndexOfByPredicate([Id](const FTimer& T) { return T.Id == Id; });
				if (Index == INDEX_NONE)
				{
					continue;
				}
				Fn = MoveTemp(Timers[Index].Fn);
				Timers.RemoveAt(Index);
			}
			Fn();
		}

		FScopeLock Lock(&Mutex);
		if (Generation != TickerGeneration)
		{
			return false; // Shutdown ran during this drain (it already cleared the registration)
		}
		if (bShutDown)
		{
			bTickerRegistered = false;
			TickerHandle.Reset();
			++TickerGeneration;
			return false;
		}
		return true;
	}

	FCriticalSection Mutex;
	TArray<TUniqueFunction<void()>> Tasks;
	TArray<FTimer> Timers;
	uint64 NextTimerId = 0;
	// Context clock (Mutex): its value and FPlatformTime::Seconds() at the last drain (or registration).
	double ClockAtDrain = 0.0;
	double RealAtDrain = 0.0;
	bool bClockStarted = false;
	FTSTicker::FDelegateHandle TickerHandle;
	bool bTickerRegistered = false;
	// Mutex. Incremented by every registration (MarkTickerNeeded) and unregistration (Shutdown, Drain after it):
	// only the delegate of the current generation drains. Starts at 0, so a registration generation is never 0.
	uint64 TickerGeneration = 0;
	bool bShutDown = false;
};

TSharedRef<FGameThreadExecutionContext, ESPMode::ThreadSafe> GetGameThreadContextInstance()
{
	static TSharedRef<FGameThreadExecutionContext, ESPMode::ThreadSafe> Instance = MakeShared<FGameThreadExecutionContext, ESPMode::ThreadSafe>();
	return Instance;
}
}

TSharedRef<IGrpcExecutionContext> GetGameThreadExecutionContext()
{
	return GetGameThreadContextInstance();
}

int32 DrainGameThreadExecutionContext()
{
	if (!IsInGameThread())
	{
		UE_LOGF(LogGrpcCore, Warning, "DrainGameThreadExecutionContext must run on the game thread; skipped");
		return 0;
	}
	return GetGameThreadContextInstance()->DrainTasksNow();
}

void ShutdownGameThreadExecutionContext()
{
	if (!IsInGameThread())
	{
		UE_LOGF(LogGrpcCore, Warning, "ShutdownGameThreadExecutionContext must run on the game thread; skipped");
		return;
	}
	GetGameThreadContextInstance()->Shutdown();
}

void RestartGameThreadExecutionContext()
{
	GetGameThreadContextInstance()->Restart();
}

void EnableGameThreadTestClock()
{
	GGameThreadTestClockUsers.fetch_add(1);
}

void DisableGameThreadTestClock()
{
	const int32 Previous = GGameThreadTestClockUsers.fetch_sub(1);
	checkf(Previous > 0, TEXT("DisableGameThreadTestClock without a matching enable"));
}

bool IsGameThreadTestClockEnabled()
{
	return GGameThreadTestClockUsers.load() > 0;
}
}
