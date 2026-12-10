// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Threading/GrpcPumpHost.h"
#include "Containers/Ticker.h"
#include "GrpcCore/GrpcExecutionContextInternal.h"
#include "HAL/CriticalSection.h"
#include "HAL/PlatformTime.h"
#include "Misc/ScopeLock.h"
#include "Threading/GrpcTransportThread.h"

#include <atomic>

namespace UE::Grpc::Nghttp2
{
namespace
{
// Transport-thread host clock (see EnableTransportThreadTestClock). Readers (any thread) check the user count
// first, then read the virtual or real clock. GTestClockMutex serializes enable/disable/advance.
FCriticalSection GTestClockMutex;
std::atomic<int32> GTestClockUsers{0};
std::atomic<double> GTestClockSeconds{0.0};
// Added to FPlatformTime::Seconds() when the test clock is off: keeps the clock monotonic after a disable.
std::atomic<double> GRealClockOffset{0.0};

double RealHostSeconds()
{
	return FPlatformTime::Seconds() + GRealClockOffset.load();
}

double TransportThreadHostSeconds()
{
	return GTestClockUsers.load() > 0 ? GTestClockSeconds.load() : RealHostSeconds();
}

class FGameThreadPumpHost final : public IGrpcPumpHost
{
public:
	FGameThreadPumpHost()
	{
		// Registered before any pump of this host, so each tick advances the clock first (the core ticker
		// runs delegates in registration order). Real time by default (see NowSeconds in GrpcPumpHost.h); the tick's
		// DeltaTime only while the game-thread test clock is enabled. Each tick adds a non-negative amount, so the
		// clock never runs backward when the test clock is switched on or off.
		TSharedRef<FState> LocalState = State;
		LocalState->LastRealSeconds = FPlatformTime::Seconds();
		ClockHandle = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda(
			[LocalState](float DeltaTime)
			{
				const double RealNow = FPlatformTime::Seconds();
				const double Advance = IsGameThreadTestClockEnabled() ? (double)DeltaTime : RealNow - LocalState->LastRealSeconds;
				LocalState->Clock += FMath::Max(0.0, Advance);
				LocalState->LastRealSeconds = RealNow;
				return true;
			}));
	}

	virtual ~FGameThreadPumpHost() override
	{
		FTSTicker::GetCoreTicker().RemoveTicker(ClockHandle);
		TArray<FTSTicker::FDelegateHandle> Remaining;
		{
			FScopeLock Lock(&State->Lock);
			State->Handles.GenerateValueArray(Remaining);
			State->Handles.Reset();
		}
		for (FTSTicker::FDelegateHandle& Handle : Remaining)
		{
			FTSTicker::GetCoreTicker().RemoveTicker(Handle);
		}
	}

	virtual FDelegateHandle AddPump(TFunction<bool(double)> Pump) override
	{
		const FDelegateHandle Handle(FDelegateHandle::GenerateNewHandle);
		TSharedRef<FState> LocalState = State;
		FTSTicker::FDelegateHandle TickerHandle = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda(
			[LocalState, Handle, Pump = MoveTemp(Pump)](float) -> bool
			{
				if (Pump(LocalState->Clock))
				{
					return true;
				}
				FScopeLock Lock(&LocalState->Lock);
				LocalState->Handles.Remove(Handle);
				return false;
			}));
		FScopeLock Lock(&State->Lock);
		State->Handles.Add(Handle, TickerHandle);
		return Handle;
	}

	virtual void RemovePump(FDelegateHandle Handle) override
	{
		FTSTicker::FDelegateHandle TickerHandle;
		{
			FScopeLock Lock(&State->Lock);
			State->Handles.RemoveAndCopyValue(Handle, TickerHandle);
		}
		if (TickerHandle.IsValid())
		{
			FTSTicker::GetCoreTicker().RemoveTicker(TickerHandle);
		}
	}

	virtual void Post(TUniqueFunction<void()> Task) override
	{
		// FTickerDelegate needs a copyable functor: share the move-only task.
		TSharedRef<TUniqueFunction<void()>> Shared = MakeShared<TUniqueFunction<void()>>(MoveTemp(Task));
		FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda(
			[Shared](float) -> bool
			{
				(*Shared)();
				return false; // one-shot
			}));
	}

	virtual bool IsCurrent() const override { return IsInGameThread(); }
	virtual double NowSeconds() const override { return State->Clock; }

private:
	struct FState
	{
		FCriticalSection Lock;
		double Clock = 0.0; // advanced by the clock ticker (game thread)
		double LastRealSeconds = 0.0; // FPlatformTime::Seconds() at the last clock tick (game thread)
		TMap<FDelegateHandle, FTSTicker::FDelegateHandle> Handles; // guarded by Lock
	};

	TSharedRef<FState> State = MakeShared<FState>();
	FTSTicker::FDelegateHandle ClockHandle;
};

class FTransportThreadPumpHost final : public IGrpcPumpHost
{
public:
	explicit FTransportThreadPumpHost(TSharedRef<FGrpcTransportThread, ESPMode::ThreadSafe> InThread)
		: Thread(MoveTemp(InThread))
	{
	}

	virtual FDelegateHandle AddPump(TFunction<bool(double)> Pump) override
	{
		const FDelegateHandle Handle(FDelegateHandle::GenerateNewHandle);
		TSharedRef<FEntry> Entry = MakeShared<FEntry>();
		{
			FScopeLock Lock(&State->Lock);
			State->Entries.Add(Handle, Entry);
		}
		TWeakPtr<FState> WeakState = State;
		FGrpcTransportThread* Raw = &Thread.Get(); // only dereferenced while running on that thread
		auto Install = [Raw, Entry, WeakState, Handle, Pump = MoveTemp(Pump)]() mutable
		{
			if (Entry->bRemoved)
			{
				return;
			}
			// Pumps get the host clock (NowSeconds), not the loop's FPlatformTime value, so their deltas match
			// the Last value they read from NowSeconds() and follow the test clock when it is enabled.
			Entry->ThreadHandle = Raw->AddPump(
				[Entry, WeakState, Handle, Pump = MoveTemp(Pump)](double /*LoopNow*/) -> bool
				{
					if (!Entry->bRemoved && Pump(TransportThreadHostSeconds()))
					{
						return true;
					}
					Entry->bRemoved = true;
					if (TSharedPtr<FState> Pinned = WeakState.Pin())
					{
						FScopeLock Lock(&Pinned->Lock);
						Pinned->Entries.Remove(Handle);
					}
					return false;
				});
		};
		if (Thread->IsCurrent())
		{
			Install();
		}
		else
		{
			Thread->Post(MoveTemp(Install));
		}
		return Handle;
	}

	virtual void RemovePump(FDelegateHandle Handle) override
	{
		TSharedPtr<FEntry> Entry;
		{
			FScopeLock Lock(&State->Lock);
			if (TSharedRef<FEntry>* Found = State->Entries.Find(Handle))
			{
				Entry = *Found;
			}
			State->Entries.Remove(Handle);
		}
		if (!Entry.IsValid())
		{
			return;
		}
		// The pump wrapper returns false once bRemoved is set, so a call from another thread takes effect
		// on the next loop pass. On the transport thread, drop the registration right away.
		Entry->bRemoved = true;
		if (Thread->IsCurrent() && Entry->ThreadHandle.IsValid())
		{
			Thread->RemovePump(Entry->ThreadHandle);
		}
	}

	virtual void Post(TUniqueFunction<void()> Task) override { Thread->Post(MoveTemp(Task)); }
	virtual bool TryPost(TUniqueFunction<void()>& Task) override { return Thread->TryPost(Task); }
	virtual bool IsCurrent() const override { return Thread->IsCurrent(); }
	virtual double NowSeconds() const override { return TransportThreadHostSeconds(); }
	virtual void MarkActive() override
	{
		if (Thread->IsCurrent())
		{
			Thread->MarkActive();
		}
	}
	virtual void SetPumpInterest(FDelegateHandle Handle, const FGrpcSocketInterest& Interest) override
	{
		if (!Thread->IsCurrent())
		{
			return;
		}
		FDelegateHandle ThreadHandle;
		{
			FScopeLock Lock(&State->Lock);
			if (const TSharedRef<FEntry>* Found = State->Entries.Find(Handle))
			{
				ThreadHandle = (*Found)->ThreadHandle; // written on this thread by the install
			}
		}
		if (ThreadHandle.IsValid())
		{
			Thread->SetPumpInterest(ThreadHandle, Interest);
		}
	}
	virtual void Wake() override { Thread->Wake(); }
	virtual TFunction<void()> MakeWakeCallback() override { return Thread->MakeWakeFunction(); }

private:
	struct FEntry
	{
		TAtomic<bool> bRemoved{false};
		FDelegateHandle ThreadHandle; // transport thread only
	};

	struct FState
	{
		FCriticalSection Lock;
		TMap<FDelegateHandle, TSharedRef<FEntry>> Entries; // guarded by Lock
	};

	TSharedRef<FGrpcTransportThread, ESPMode::ThreadSafe> Thread;
	TSharedRef<FState> State = MakeShared<FState>();
};
}

TSharedRef<IGrpcPumpHost> MakeGameThreadPumpHost()
{
	return MakeShared<FGameThreadPumpHost>();
}

TSharedRef<IGrpcPumpHost> MakeTransportThreadPumpHost(TSharedRef<FGrpcTransportThread, ESPMode::ThreadSafe> Thread)
{
	return MakeShared<FTransportThreadPumpHost>(MoveTemp(Thread));
}

void EnableTransportThreadTestClock()
{
	FScopeLock Lock(&GTestClockMutex);
	if (GTestClockUsers.load() == 0)
	{
		// Stored before the user count is raised, so a reader that sees the count sees this value.
		GTestClockSeconds.store(RealHostSeconds());
	}
	GTestClockUsers.fetch_add(1);
}

void DisableTransportThreadTestClock()
{
	FScopeLock Lock(&GTestClockMutex);
	const int32 Users = GTestClockUsers.load();
	checkf(Users > 0, TEXT("DisableTransportThreadTestClock without a matching enable"));
	if (Users == 1)
	{
		// Offset first, then drop the count: a reader switching to the real clock never sees it go backwards.
		const double Lead = GTestClockSeconds.load() - FPlatformTime::Seconds();
		GRealClockOffset.store(FMath::Max(GRealClockOffset.load(), Lead));
	}
	GTestClockUsers.fetch_sub(1);
}

void AdvanceTransportThreadTestClock(double DeltaSeconds)
{
	{
		FScopeLock Lock(&GTestClockMutex);
		GTestClockSeconds.store(GTestClockSeconds.load() + FMath::Max(0.0, DeltaSeconds));
	}
	// Pumps sleep until a socket event or their own deadline: let them observe the new time now (the readiness
	// wait would otherwise only see it at the next event or the safety net).
	FGrpcTransportThread::WakeAllInstances();
}
}
