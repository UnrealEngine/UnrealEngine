// Copyright Epic Games, Inc. All Rights Reserved.

#include "Service/WFObserverRegistry.h"
#include "HAL/PlatformTime.h"
#include "Internationalization/Internationalization.h"
#include "Service/WFQueryService.h"

namespace UE::WidgetFinder::Private
{
	namespace
	{
		// An idle store never flushes, so timeouts ride their own low-frequency ticker. This period keeps
		// their precision tight without busy-waking the editor.
		constexpr float TimeoutTickIntervalSeconds = 0.25f;

		bool CompareCount(int32 Count, EWidgetFinderQueryComparisonOperator Op, int32 Threshold)
		{
			switch (Op)
			{
			case EWidgetFinderQueryComparisonOperator::GreaterThan:    return Count >  Threshold;
			case EWidgetFinderQueryComparisonOperator::GreaterOrEqual: return Count >= Threshold;
			case EWidgetFinderQueryComparisonOperator::LessThan:       return Count <  Threshold;
			case EWidgetFinderQueryComparisonOperator::LessOrEqual:    return Count <= Threshold;
			case EWidgetFinderQueryComparisonOperator::Equal:          return Count == Threshold;
			case EWidgetFinderQueryComparisonOperator::NotEqual:       return Count != Threshold;
			}
			return false;
		}
	}

	FObserverRegistry::FObserverRegistry(FQueryService& InService)
		: Service(InService)
	{
	}

	FObserverRegistry::~FObserverRegistry()
	{
		// Normally a no-op, the service cancelling before it releases the registry. Still done here because a
		// silently dropped observer never resolves, and only resolving completes the async WaitForQuery tool's
		// promise: the caller would wait forever. CancelAll drops the timeout ticker too.
		CancelAll(NSLOCTEXT("WFObserverRegistry", "ObserverRegistryTornDown",
			"The Widget Finder query observers were released, so the wait was cancelled."));
	}

	int32 FObserverRegistry::Register(FQueryNodePtr ParsedQuery, const FObserverInput& Input)
	{
		FQueryObserverInternal Observer;
		Observer.Id = NextObserverId++;
		Observer.Input = Input;
		Observer.ParsedQuery = MoveTemp(ParsedQuery);
		if (Input.TimeoutSeconds.IsSet())
		{
			Observer.DeadlineSeconds = FPlatformTime::Seconds() + Input.TimeoutSeconds.GetValue();
		}

		const int32 Id = Observer.Id;

		// Once against the store as it stands, so an already-true condition resolves without waiting for a flush.
		// Any backlog reaches it through the next flush broadcast.
		const bool bConditionMet = EvaluateCondition(Observer);
		Observer.bLastConditionMet = bConditionMet;

		// A deadline already past means check once, then give up, without ever queuing.
		const bool bExpired = Observer.DeadlineSeconds.IsSet() && FPlatformTime::Seconds() >= Observer.DeadlineSeconds.GetValue();

		// An already-satisfied single-shot, or a multi with no time left for a second edge, resolves now.
		// A met condition wins over an expired deadline: already being here is a success, not a timeout.
		if (bConditionMet && (!Input.bMulti || bExpired))
		{
			Resolve(MoveTemp(Observer), /*bTimedOut*/ false);
			return Id;
		}

		if (bExpired)
		{
			Resolve(MoveTemp(Observer), /*bTimedOut*/ true);
			return Id;
		}

		const bool bHasDeadline = Observer.DeadlineSeconds.IsSet();
		Observers.Add(Id, MoveTemp(Observer));

		// An already-satisfied multi observer fires its first edge now, from the queued entry, not the moved-from local.
		if (bConditionMet && Input.bMulti)
		{
			if (const FQueryObserverInternal* Queued = Observers.Find(Id))
			{
				Resolve(*Queued, /*bTimedOut*/ false);
			}
		}

		if (bHasDeadline)
		{
			EnsureTimeoutTicker();
		}
		return Id;
	}

	void FObserverRegistry::Unregister(int32 ObserverId)
	{
		Observers.Remove(ObserverId);
	}

	void FObserverRegistry::EvaluateAll()
	{
		if (Observers.IsEmpty())
		{
			return;
		}

		// Resolve fires a delegate that may register or unregister observers, so walk a snapshot of the ids
		// rather than the map, and re-Find each in case a handler removed it mid-iteration.
		TArray<int32> Ids;
		Observers.GenerateKeyArray(Ids);
		for (const int32 Id : Ids)
		{
			FQueryObserverInternal* Observer = Observers.Find(Id);
			if (Observer == nullptr)
			{
				continue;
			}

			const bool bConditionMet = EvaluateCondition(*Observer);

			// Only on a rising edge, so a multi observer notifies once per appearance, not every flush.
			if (bConditionMet && !Observer->bLastConditionMet)
			{
				if (Observer->Input.bMulti)
				{
					// Before resolving, and do not touch Observer after: the handler may remove or move it.
					Observer->bLastConditionMet = true;
					Resolve(*Observer, /*bTimedOut*/ false);
				}
				else
				{
					FQueryObserverInternal Removed;
					Observers.RemoveAndCopyValue(Id, Removed);
					Resolve(MoveTemp(Removed), /*bTimedOut*/ false);
				}
			}
			else
			{
				Observer->bLastConditionMet = bConditionMet;
			}
		}
	}

	void FObserverRegistry::CancelAll(const FText& Reason)
	{
		if (TimeoutTickerHandle.IsValid())
		{
			FTSTicker::GetCoreTicker().RemoveTicker(TimeoutTickerHandle);
			TimeoutTickerHandle.Reset();
		}

		// Moved out before firing anything, so a handler registering a new observer is not cancelled by this same call.
		const TMap<int32, FQueryObserverInternal> Cancelled = MoveTemp(Observers);

		for (const TPair<int32, FQueryObserverInternal>& Pair : Cancelled)
		{
			// Not through Resolve, which re-runs the query to collect hits, while cancellation happens with the
			// store already closed. An error output carries no hits, matching a failed registration.
			FObserverOutput Output;
			Output.ObserverId = Pair.Value.Id;
			Output.ErrorMessage = Reason;
			Pair.Value.Input.OnResolved.ExecuteIfBound(Output);
		}
	}

	bool FObserverRegistry::EvaluateCondition(const FQueryObserverInternal& Observer)
	{
		FQueryExec Exec;
		Exec.Limit = 0; // no hits copied, TotalMatchCount still being the full pre-paging count

		FQueryResult Result;
		if (!Service.RunQuery(Observer.ParsedQuery, Exec, Result))
		{
			return false; // no store open, so not met. Any timeout still resolves it
		}
		return CompareCount(Result.TotalMatchCount, Observer.Input.Comparison, Observer.Input.Threshold);
	}

	void FObserverRegistry::Resolve(FQueryObserverInternal Observer, bool bTimedOut)
	{
		FObserverOutput Output;
		Output.ObserverId = Observer.Id;
		Output.bTimedOut = bTimedOut;
		Output.bConditionMet = !bTimedOut;

		// Once more, paged, to hand back the widgets the caller mints refs from. These hits reflect the store
		// exactly at resolution, with no caller re-query race.
		FQueryExec Exec;
		Exec.Limit = Observer.Input.ResultLimit;
		if (Observer.Input.ResultOffset > 0)
		{
			Exec.Offset = Observer.Input.ResultOffset;
		}

		FQueryResult Result;
		if (Service.RunQuery(Observer.ParsedQuery, Exec, Result))
		{
			Service.BuildQueryOutput(Result, Output);
		}

		Observer.Input.OnResolved.ExecuteIfBound(Output);
	}

	void FObserverRegistry::EnsureTimeoutTicker()
	{
		if (TimeoutTickerHandle.IsValid())
		{
			return;
		}
		TimeoutTickerHandle = FTSTicker::GetCoreTicker().AddTicker(
			FTickerDelegate::CreateRaw(this, &FObserverRegistry::TickTimeouts),
			TimeoutTickIntervalSeconds);
	}

	bool FObserverRegistry::TickTimeouts(float /*DeltaTime*/)
	{
		const double Now = FPlatformTime::Seconds();

		TArray<int32> Ids;
		Observers.GenerateKeyArray(Ids);
		for (const int32 Id : Ids)
		{
			const FQueryObserverInternal* Observer = Observers.Find(Id);
			if (Observer == nullptr || !Observer->DeadlineSeconds.IsSet())
			{
				continue;
			}
			if (Now >= Observer->DeadlineSeconds.GetValue())
			{
				// A timeout is the observer's lifetime cap, so it removes single and multi alike.
				FQueryObserverInternal Removed;
				Observers.RemoveAndCopyValue(Id, Removed);
				Resolve(MoveTemp(Removed), /*bTimedOut*/ true);
			}
		}

		// Stop once no finite deadline remains. EnsureTimeoutTicker re-adds it when one is registered.
		if (!HasAnyDeadline())
		{
			TimeoutTickerHandle.Reset();
			return false;
		}
		return true;
	}

	bool FObserverRegistry::HasAnyDeadline() const
	{
		for (const TPair<int32, FQueryObserverInternal>& Pair : Observers)
		{
			if (Pair.Value.DeadlineSeconds.IsSet())
			{
				return true;
			}
		}
		return false;
	}
}
