// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"
#include "Algo/ForEach.h"
#include "Async/Mutex.h"
#include "Containers/Array.h"
#include "Containers/MpscQueue.h"
#include "EventLoop/IEventLoop.h"
#include "EventLoop/EventLoopSignal.h"
#include "EventLoop/EventLoopTimer.h"
#include "EventLoop/IEventLoopIOManager.h"
#include "GenericPlatform/GenericPlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "Math/UnrealMathUtility.h"
#include "Misc/Optional.h"
#include "Misc/ScopeExit.h"
#include "Stats/Stats.h"
#include <atomic>
#include <limits>

namespace UE::EventLoop {

struct FEventLoopTraitsBase
{
	static inline uint32 GetCurrentThreadId()
	{
		return FPlatformTLS::GetCurrentThreadId();
	}

	static inline FTimespan GetCurrentTime()
	{
		return FTimespan(FPlatformTime::Seconds() * ETimespan::TicksPerSecond);
	}

	static inline bool IsEventLoopThread(uint32 EventLoopThreadId)
	{
		return EventLoopThreadId == GetCurrentThreadId();
	}

	static inline bool IsInitialized(uint32 EventLoopThreadId)
	{
		return (EventLoopThreadId != 0);
	}

	static inline void CheckInitialized(uint32 EventLoopThreadId)
	{
		check(IsInitialized(EventLoopThreadId));
	}

	static inline void CheckNotInitialized(uint32 EventLoopThreadId)
	{
		check(!IsInitialized(EventLoopThreadId));
	}

	static inline void CheckIsEventLoopThread(uint32 EventLoopThreadId)
	{
		check(IsEventLoopThread(EventLoopThreadId));
	}

	static inline bool IsShutdownRequested(bool bShutdownRequested)
	{
		return bShutdownRequested;
	}
};

struct FEventLoopDefaultTraits : public FEventLoopTraitsBase
{
	using FTimerManagerTraits = FTimerManagerDefaultTraits;
};

template <typename IOManagerType, typename Traits = FEventLoopDefaultTraits>
class TEventLoop final : public IEventLoop, private Private::ISignalSink
{
private:
	// A registered signal and the callback the loop runs for it. The pointer is null once unregistered; the entry
	// is dropped after the next dispatch.
	struct FSignalEntry
	{
		FSignalEntry(FEventLoopSignal* InSignal, FSignalCallback&& InCallback)
			: Signal(InSignal)
			, Callback(MoveTemp(InCallback))
		{
		}

		FEventLoopSignal* Signal;
		FSignalCallback Callback;
	};

	IOManagerType IOManager;
	TTimerManager<typename Traits::FTimerManagerTraits> TimerManager;
	TMpscQueue<FAsyncTask> AsyncTasks;
	TArray<FOnShutdownComplete> ShutdownRequests;
	FTimespan LoopTime;
	TAtomic<uint32> EventLoopThreadId;
	TAtomic<bool> bShutdownRequested;
	TAtomic<bool> bShutdownCompleted;
	TAtomic<bool> bNotifyOnInit;
	std::atomic<bool> bWakePending;
	UE::FMutex InitMutex;
	UE::FMutex ShutdownMutex;
	TArray<FSignalEntry> Signals;

public:
	struct FParams
	{
		// Initial IO manager parameters.
		typename IOManagerType::FParams IOManagerParams;
	};

	TEventLoop(FParams&& Params = FParams())
		: IOManager(*this, MoveTemp(Params.IOManagerParams))
		, TimerManager()
		, AsyncTasks()
		, LoopTime()
		, EventLoopThreadId(0)
		, bShutdownRequested(false)
		, bShutdownCompleted(false)
		, bNotifyOnInit(false)
		, bWakePending(false)
	{
		// Make sure request manager type derives from IIOManager.
		static_assert(std::is_base_of_v<IIOManager, IOManagerType> == true);
	}

	virtual ~TEventLoop()
	{
		DetachSignals();
	}

	typename IOManagerType::FIOAccess& GetIOAccess()
	{
		return IOManager.GetIOAccess();
	}

	virtual bool Init() override
	{
		bool bInitSuccessful = false;

		{
			InitMutex.Lock();
			ON_SCOPE_EXIT
			{
				InitMutex.Unlock();
			};

			Traits::CheckNotInitialized(EventLoopThreadId);
			LoopTime = Traits::GetCurrentTime();
			TimerManager.Init();
			bInitSuccessful = IOManager.Init();
			EventLoopThreadId = Traits::GetCurrentThreadId();
		}

		// Through the flag, so a producer call before the first Poll finds the wake pending instead of notifying again.
		if (bNotifyOnInit)
		{
			NotifyUnlessWakePending();
		}

		return bInitSuccessful;
	}

	virtual void RequestShutdown(FOnShutdownComplete&& OnShutdownComplete = FOnShutdownComplete()) override
	{
		bool bRunLocally = false;

		{
			ShutdownMutex.Lock();
			ON_SCOPE_EXIT
			{
				ShutdownMutex.Unlock();
			};

			// Check if this call to RequestShutdown is the first call.
			bool bExpectedValue = false;
			if (bShutdownRequested.CompareExchange(bExpectedValue, true))
			{
				// This is the first call to RequestShutdown. Notify the request manager to wake
				// it so that the loop will see the request.
				ShutdownRequests.Add(MoveTemp(OnShutdownComplete));
				TryNotify();
			}
			else if (!bShutdownCompleted)
			{
				// Shutdown has been requested, but not yet acknowledged.
				ShutdownRequests.Add(MoveTemp(OnShutdownComplete));
			}
			else
			{
				// Loop shutdown has already completed. Run the callback locally outside of the lock.
				bRunLocally = true;
			}
		}

		// Loop shutdown has already completed.
		if (bRunLocally && OnShutdownComplete)
		{
			OnShutdownComplete();
		}
	}

	virtual FTimerHandle SetTimer(FTimerCallback&& Callback, FTimespan InRate, bool InbRepeat = false, TOptional<FTimespan> InFirstDelay = TOptional<FTimespan>()) override
	{
		FTimerHandle OutHandle = TimerManager.SetTimer(MoveTemp(Callback), InRate, InbRepeat, InFirstDelay);
		TryNotify();
		return OutHandle;
	}

	virtual void ClearTimer(FTimerHandle& InHandle, FOnTimerCleared&& OnTimerCleared = FOnTimerCleared()) override
	{
		const bool bWasValid = InHandle.IsValid();
		TimerManager.ClearTimer(InHandle, MoveTemp(OnTimerCleared));
		if (bWasValid)
		{
			TryNotify();
		}
	}

	virtual void PostAsyncTask(FAsyncTask&& Task) override
	{
		AsyncTasks.Enqueue(MoveTemp(Task));
		TryNotify();
	}

	virtual void RegisterSignal(FEventLoopSignal& Signal, FSignalCallback&& Callback) override
	{
		if (!ensureMsgf(Callback.IsSet(), TEXT("RegisterSignal needs a callback.")))
		{
			return;
		}

		if (!ensureMsgf(!Signal.IsRegistered(), TEXT("FEventLoopSignal is already registered with an event loop.")))
		{
			return;
		}

		// A trigger before this call is dropped; one between here and the loop thread applying the registration is
		// kept and wakes the loop when applied.
		Signal.ResetPending();

		if (Traits::IsEventLoopThread(EventLoopThreadId))
		{
			AddSignal(Signal, MoveTemp(Callback));
		}
		else
		{
			// Mirrors AddSignal's refusal: a registration posted now is never applied, and one that lands after the
			// completion sweep holds its callback until the loop is destroyed.
			if (bShutdownCompleted)
			{
				return;
			}

			PostAsyncTask([this, &Signal, Callback = MoveTemp(Callback)]() mutable
			{
				AddSignal(Signal, MoveTemp(Callback));
			});
		}
	}

	virtual void UnregisterSignal(
		FEventLoopSignal& Signal,
		FOnSignalUnregistered&& OnUnregistered = FOnSignalUnregistered()) override
	{
		// Immediate when the loop thread lists the signal, or once shutdown has detached every signal. A signal the
		// loop thread does not list may have a registration queued ahead of this call, so the removal queues too.
		const bool bRemovedNow = Traits::IsEventLoopThread(EventLoopThreadId) && RemoveSignal(Signal);
		if (bRemovedNow || bShutdownCompleted)
		{
			if (OnUnregistered)
			{
				OnUnregistered();
			}
		}
		else
		{
			PostAsyncTask([this, &Signal, OnUnregistered = MoveTemp(OnUnregistered)]() mutable
			{
				RemoveSignal(Signal);
				if (OnUnregistered)
				{
					OnUnregistered();
				}
			});
		}
	}

	virtual void Run() override
	{
		QUICK_SCOPE_CYCLE_COUNTER(STAT_EventLoop_TEventLoop_Run);
		Traits::CheckInitialized(EventLoopThreadId);

		while (true)
		{
			const FTimespan InfiniteWait(std::numeric_limits<int64>::max());
			FTimespan WaitTime = InfiniteWait;

			if (!RunOnce(WaitTime))
			{
				break;
			}
		};
	}

	virtual bool RunOnce(FTimespan WaitTime) override
	{
		QUICK_SCOPE_CYCLE_COUNTER(STAT_EventLoop_TEventLoop_RunOnce);
		Traits::CheckInitialized(EventLoopThreadId);

		if (bShutdownCompleted)
		{
			// Terminated.
			return false;
		}

		// Check if there are any running timers. The maximum wait time will then be shortened
		// to the expiration of the next timer.
		FTimespan TimerExpirationTime;
		if (TimerManager.GetNextTimeout(TimerExpirationTime))
		{
			WaitTime = FMath::Min(WaitTime, TimerExpirationTime);
		}

		IOManager.Poll(WaitTime);

		// This exchange acquires the producers' enqueues, so the drain below sees their nodes, and a producer that
		// found the wake pending is ordered before the next clear. The first producer call after it reaches the
		// backend, and a notify issued before the next Poll keeps that Poll from waiting.
		bWakePending.exchange(false);

		// Run timers.
		FTimespan CurrentTime = Traits::GetCurrentTime();
		FTimespan ElapsedTime = FMath::Max(CurrentTime - LoopTime, 0.0);
		LoopTime = CurrentTime;
		TimerManager.Tick(ElapsedTime);

		// If any timers ran due to the above call to Tick, check whether any repeat timers are
		// waiting to be rescheduled. Ticking with zero delta reschedules them into the heap
		// without advancing internal time, which prevents short-interval timers from
		// immediately re-firing in the same iteration.
		if (TimerManager.HasPendingRepeatTimer())
		{
			TimerManager.Tick(FTimespan::Zero());
		}

		RunSignals();
		RunAsyncTasks();

		if (Traits::IsShutdownRequested(bShutdownRequested))
		{
			IOManager.Shutdown();
			DetachSignals();

			TArray<FOnShutdownComplete> LocalShutdownRequests;
			{
				ShutdownMutex.Lock();
				ON_SCOPE_EXIT
				{
					ShutdownMutex.Unlock();
				};

				bShutdownCompleted = true;
				LocalShutdownRequests = MoveTemp(ShutdownRequests);
			}

			// Producer calls that landed between the drain above and this sweep would otherwise keep their
			// captures until the loop is destroyed. A call that lands after this sweep still does; closing that window
			// would put a lock on the producer path.
			while (TOptional<FAsyncTask> DroppedTask = AsyncTasks.Dequeue())
			{
			}

			// Run post-shutdown tasks.
			Algo::ForEach(LocalShutdownRequests, [](FOnShutdownComplete& OnShutdownComplete){
				if (OnShutdownComplete)
				{
					OnShutdownComplete();
				}
			});

			// Terminated.
			return false;
		}

		// Continue running.
		return true;
	}

	virtual FTimespan GetLoopTime() const override
	{
		Traits::CheckIsEventLoopThread(EventLoopThreadId);
		return LoopTime;
	}

private:
	// Each task is moved out of its node once and destroyed before the next is dequeued; a task posted during the
	// drain is dequeued by it.
	void RunAsyncTasks()
	{
		while (TOptional<FAsyncTask> AsyncTask = AsyncTasks.Dequeue())
		{
			AsyncTask.GetValue()();
		}
	}

	void TryNotify()
	{
		QUICK_SCOPE_CYCLE_COUNTER(STAT_TEventLoop_TryNotify);

		if (Traits::IsInitialized(EventLoopThreadId))
		{
			// Init already completed. Notify the IO manager.
			NotifyUnlessWakePending();
		}
		else
		{
			InitMutex.Lock();
			ON_SCOPE_EXIT
			{
				InitMutex.Unlock();
			};

			if (!Traits::IsInitialized(EventLoopThreadId))
			{
				// Init has not yet started. Let it know to notify the IO manager of
				// pending actions once it has completed.
				bNotifyOnInit = true;
			}
			else
			{
				// Init completed before the lock was acquired. Notify the IO manager.
				NotifyUnlessWakePending();
			}
		}
	}

	// The first producer call after the loop cleared its pending wake reaches the backend; the rest find the wake
	// pending. Both sides exchange, so the loop's clear acquires the enqueue of every call that found it pending.
	void NotifyUnlessWakePending()
	{
		if (!bWakePending.exchange(true))
		{
			IOManager.Notify();
		}
	}

	// After timers and before the drain: each pending signal's callback once, in registration order.
	void RunSignals()
	{
		for (int32 Index = 0; Index < Signals.Num(); ++Index)
		{
			FEventLoopSignal* Signal = Signals[Index].Signal;
			if (Signal == nullptr || !Signal->ConsumePending())
			{
				continue;
			}

			// The callback runs from a local: it may register a signal, which can move the array, or unregister
			// itself, which releases the entry's callback.
			FSignalCallback Callback = MoveTemp(Signals[Index].Callback);
			Callback();
			if (Signals[Index].Signal != nullptr)
			{
				Signals[Index].Callback = MoveTemp(Callback);
			}
		}

		Signals.RemoveAll([](const FSignalEntry& Entry) { return Entry.Signal == nullptr; });
	}

	// Loop thread. Refuses a registration once shutdown has completed, and the second of two registrations posted
	// from other threads that both passed the caller-side check.
	void AddSignal(FEventLoopSignal& Signal, FSignalCallback&& Callback)
	{
		if (bShutdownCompleted)
		{
			return;
		}

		if (!ensureMsgf(!Signal.IsRegistered(),
			TEXT("FEventLoopSignal was registered twice before the loop thread applied it.")))
		{
			return;
		}

		Signals.Emplace(&Signal, MoveTemp(Callback));
		Signal.Attach(*this);

		// A trigger that landed while the registration was in flight set the bit without a wake.
		if (Signal.IsPending())
		{
			TryNotify();
		}
	}

	// Loop thread. Releases the callback unless the dispatch that is running it already moved it out. False when
	// the signal is not listed.
	bool RemoveSignal(FEventLoopSignal& Signal)
	{
		FSignalEntry* Entry = Signals.FindByPredicate([&Signal](const FSignalEntry& Candidate)
		{
			return Candidate.Signal == &Signal;
		});
		if (Entry == nullptr)
		{
			return false;
		}

		Entry->Signal = nullptr;
		Entry->Callback.Reset();
		Signal.Detach();
		return true;
	}

	// Shutdown completion and destruction. A trigger on a detached signal reaches no loop.
	void DetachSignals()
	{
		for (FSignalEntry& Entry : Signals)
		{
			if (Entry.Signal != nullptr)
			{
				Entry.Signal->Detach();
			}
		}
		Signals.Empty();
	}

	virtual void OnSignalTriggered() override
	{
		TryNotify();
	}
};

/* UE::EventLoop */ }
