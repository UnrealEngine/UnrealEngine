// Copyright Epic Games, Inc. All Rights Reserved.

#include "StandardEventSubscribers/SubsonicEventDispatchSubscriber.h"

#include "SubsonicCoreLog.h"
#include "SubsonicExecutor.h"


namespace UE::Subsonic
{
	namespace EventDispatchSubscriberPrivate
	{
		struct FPendingDelay
		{
			FName EventName;
			float RemainingTime = 0.0f;
			TWeakPtr<const Core::FSubsonicExecutor> WeakExecutor;
		};

		struct FDelayKey
		{
			Core::FExecutorScopeKey ScopeKey;
			FName DelayName;

			friend uint32 GetTypeHash(const FDelayKey& Key)
			{
				return HashCombineFast(GetTypeHash(Key.ScopeKey), GetTypeHash(Key.DelayName));
			}

			friend bool operator==(const FDelayKey& A, const FDelayKey& B)
			{
				return A.ScopeKey == B.ScopeKey && A.DelayName == B.DelayName;
			}
		};

		class FSubscriberImpl
		{
			TMap<FDelayKey, FPendingDelay> PendingDelays;

			// Set of executor IDs currently inside a delay-event-triggered ExecuteEvent call.
			// Used as a re-entrancy guard for cycle detection.
			TSet<uint32> DispatchingExecutors;

		public:
			void CancelDelayedEventByName(const Core::FExecutorScopeKey& InKey, FName DelayName)
			{
				FDelayKey Key;
				Key.ScopeKey = InKey;
				Key.DelayName = DelayName;
				PendingDelays.Remove(Key);
			}

			void Deinitialize()
			{
				PendingDelays.Reset();
				DispatchingExecutors.Reset();
			}

			bool ExecuteWithCycleGuard(const Core::FSubsonicExecutor& InExecutor, FName EventName)
			{
				const uint32 ExecutorId = InExecutor.GetId();
				if (DispatchingExecutors.Contains(ExecutorId))
				{
					return false;
				}

				DispatchingExecutors.Add(ExecutorId);
				InExecutor.ExecuteEvent(EventName, { });
				DispatchingExecutors.Remove(ExecutorId);

				return true;
			}

			void OnExecutorUnregistered(const Core::FSubsonicExecutor& InExecutor)
			{
				const uint32 ExecutorId = InExecutor.GetId();

				// Remove all pending delays associated with this executor.
				for (auto It = PendingDelays.CreateIterator(); It; ++It)
				{
					if (It->Key.ScopeKey.ExecutorId == ExecutorId)
					{
						It.RemoveCurrent();
					}
				}

				DispatchingExecutors.Remove(ExecutorId);
			}

			void ScheduleDelayedEventByName(
				const Core::FExecutorScopeKey& InKey,
				FName DelayName,
				FName EventName,
				float Delay,
				TWeakPtr<const Core::FSubsonicExecutor> WeakExecutor)
			{
				FDelayKey Key;
				Key.ScopeKey = InKey;
				Key.DelayName = DelayName;

				FPendingDelay& Pending = PendingDelays.FindOrAdd(Key);
				Pending.EventName = EventName;
				Pending.RemainingTime = Delay;
				Pending.WeakExecutor = MoveTemp(WeakExecutor);
			}

			void Tick(float DeltaTime)
			{
				// Collect elapsed delays before dispatching to avoid mutating the map
				// while iterating (dispatched events may schedule new delays).
				TArray<TPair<FDelayKey, FPendingDelay>, TInlineAllocator<4>> ElapsedDelays;

				for (auto It = PendingDelays.CreateIterator(); It; ++It)
				{
					It->Value.RemainingTime -= DeltaTime;
					if (It->Value.RemainingTime <= 0.0f)
					{
						ElapsedDelays.Emplace(It->Key, MoveTemp(It->Value));
						It.RemoveCurrent();
					}
				}

				for (const TPair<FDelayKey, FPendingDelay>& Pair : ElapsedDelays)
				{
					if (TSharedPtr<const Core::FSubsonicExecutor> Executor = Pair.Value.WeakExecutor.Pin())
					{
						Executor->ExecuteEvent(Pair.Value.EventName, { });
					}
				}
			}
		};
	} // namespace EventDispatchSubscriberPrivate

	USubsonicEventDispatchSubscriber::USubsonicEventDispatchSubscriber()
		: FTickableGameObject(ETickableTickType::Never)
	{
	}

	void USubsonicEventDispatchSubscriber::Initialize(FSubsystemCollectionBase& Collection)
	{
		Super::Initialize(Collection);
		Impl = MakeShared<EventDispatchSubscriberPrivate::FSubscriberImpl>();
		SetTickableTickType(ETickableTickType::Always);
	}

	void USubsonicEventDispatchSubscriber::Deinitialize()
	{
		SetTickableTickType(ETickableTickType::Never);
		Impl->Deinitialize();
		Impl.Reset();

		Super::Deinitialize();
	}

	void USubsonicEventDispatchSubscriber::CancelDelayedEventByName(const Core::FExecutorScopeKey& InKey, FName DelayName)
	{
		if (Impl.IsValid())
		{
			Impl->CancelDelayedEventByName(InKey, DelayName);
		}
	}

	bool USubsonicEventDispatchSubscriber::ExecuteWithCycleGuard(const Core::FSubsonicExecutor& InExecutor, FName EventName)
	{
		if (Impl.IsValid())
		{
			return Impl->ExecuteWithCycleGuard(InExecutor, EventName);
		}

		return false;
	}

	void USubsonicEventDispatchSubscriber::OnExecutorRegistered(const Core::FSubsonicExecutor& InExecutor)
	{
	}

	void USubsonicEventDispatchSubscriber::OnExecutorUnregistered(const Core::FSubsonicExecutor& InExecutor)
	{
		if (Impl.IsValid())
		{
			Impl->OnExecutorUnregistered(InExecutor);
		}
	}

	void USubsonicEventDispatchSubscriber::ScheduleDelayedEventByName(
		const Core::FExecutorScopeKey& InKey,
		FName DelayName,
		FName EventName,
		float Delay,
		TWeakPtr<const Core::FSubsonicExecutor> WeakExecutor)
	{
		if (Impl.IsValid())
		{
			Impl->ScheduleDelayedEventByName(InKey, DelayName, EventName, Delay, MoveTemp(WeakExecutor));
		}
	}

	void USubsonicEventDispatchSubscriber::Tick(float DeltaTime)
	{
		if (Impl.IsValid())
		{
			Impl->Tick(DeltaTime);
		}
	}

	TStatId USubsonicEventDispatchSubscriber::GetStatId() const
	{
		RETURN_QUICK_DECLARE_CYCLE_STAT(USubsonicEventDispatchSubscriber, STATGROUP_Tickables);
	}
} // namespace UE::Subsonic
