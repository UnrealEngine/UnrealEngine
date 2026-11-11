// Copyright Epic Games, Inc. All Rights Reserved.

#include "VerseEvent.h"
#include "VersePredictsContext.h"
#include "VerseStm.h"
#include "VerseTask.h"
#include "VerseVM/VVMContentScope.h"

namespace verse{

int32 FVerseEventCallbackList::GetNextID()
{
	if (NextId == INT32_MAX)
	{
		NextId = 0;
	}

	// NOTE: This will skip 0 which is reserved for INVALID_DELEGATE_HANDLE
	++NextId;
	int32 Conflicts = 0;

	while (IsValidIndex(NextId))
	{
		++NextId;
		if (NextId == INT32_MAX)
		{
			NextId = 0;
		}

		++Conflicts;
		if (Conflicts == INT32_MAX)
		{
			RAISE_VERSE_RUNTIME_ERROR(::Verse::ERuntimeDiagnostic::ErrRuntime_MemoryLimitExceeded, TEXT("Callback handle ID space exhausted."));
			return INVALID_EVENT_SUBSCRIPTION_HANDLE;
		}
	}
	return NextId;
}

int64 FVerseEventCallbackList::AddCallback(TVerseFunction<void(FVerseValue const&)> Callback)
{
	if (Num() == INT32_MAX)
	{
		return INVALID_EVENT_SUBSCRIPTION_HANDLE;
	}

	const int32 UniqueID = GetNextID();

	Insert(UniqueID, MakeTuple(FContentScopeGuard::GetActiveScope(), MoveTemp(Callback)));

	return UniqueID;
}

void FVerseEventCallbackList::GetShuffledKeys(TArray<int32>& Keys) const
{
	Keys.Reserve(Num());
	for (auto It = CreateConstIterator(); It; ++It)
	{
		Keys.Emplace(It.GetIndex());
	}
	const int32 LastIndex = Keys.Num() - 1;
	for (int32 i = 0; i < LastIndex; ++i)
	{
		const int32 Index = FMath::RandRange(i, LastIndex);
		if (i != Index)
		{
			Keys.Swap(i, Index);
		}
	}
}

void FVerseEventCallbackList::Signal(FVerseValue const& Arguments, FVersePredictsNode Node)
{
	const FExecutionContext& ExecContext = FExecutionContext::GetActiveContext();

	TArray<int32> Keys;
	GetShuffledKeys(Keys);
	for (const int32 Key : Keys)
	{
		if (IsValidIndex(Key))
		{
			const TSharedPtr<FContentScope>& Scope = (*this)[Key].template Get<0>().Pin();
			if (Scope.IsValid() && Scope->ShouldExecuteCodeWithThisScope())
			{
				TVerseFunction<void(FVerseValue const&)> Callback = (*this)[Key].template Get<1>();
				FContentScopeGuard ContentScopeGuard({ Scope.ToSharedRef() });
				// The server's run of a <predicts> handler is bracketed,
				// as execution_listenable brackets a tick handler's,
				// so a transform written inside it travels with the frame's <predicts> payload (transform_component).
				FScopedServerPredictsContext ServerPredictsContext(Node.IsServer() && Callback.CanBeCalledFromPredicts());
				FDecidesContext::Transact([this, &Callback, &ExecContext, &Arguments](FDecidesContext) -> TOptional<int>
					{
						Callback(ExecContext, Arguments);
						return 0;
					});
			}
		}
	}
}

void event_subscription::Cancel()
{
	if (InternalEvent.Get().IsSet())
	{
		(*InternalEvent.Get())->Unsubscribe(this);
	}
}

bool event_subscription::IsValid() const
{
	return (InternalID != INVALID_EVENT_SUBSCRIPTION_HANDLE) && InternalEvent.Get().IsSet();
}

void event_subscription::Reset()
{
	InternalEvent.Set({}, this);
	InternalID = INVALID_EVENT_SUBSCRIPTION_HANDLE;
	CleanupHandle = FDelegateHandle();
}

FVerseResult event::AwaitImpl(TVerseCall<FVerseValue> Call)
{
	// Note that this mechanism is similar to `task::Await()`

	const FExecutionContext& ActiveContext = FExecutionContext::GetActiveContext();

	Call.Defer(ActiveContext, [this, Call] { RemoveAwaitCall(Call); });
	SuspendedAwaits.Add(MoveTemp(Call));
	NotifyListenersChanged();

	return FVerseResult::Suspend();
}

void event::SubscribeInternal(TNonNullPtr<event_subscription> Subscription, TVerseFunction<void(FVerseValue const&)> Callback)
{
	if (!FContentScopeGuard::IsActive())
	{
		return;
	}

	const int64 CallbackID = SubscribedCallbacks.AddCallback(Callback);
	Subscription->InternalEvent.Set({ this }, Subscription);
	Subscription->InternalID = CallbackID;

	if (CallbackID == INVALID_EVENT_SUBSCRIPTION_HANDLE)
	{
		return;
	}

	{
		auto& Predicts = VersePredicts();
		if (Callback.CanBeCalledFromPredicts())
		{
#if WITH_ENGINE
			const UObject* WorldContext = FContentScopeGuard::GetActiveScope()->GetWorldContext();
			UWorld* World = WorldContext ? WorldContext->GetWorld() : nullptr;
#else
			UWorld* World = nullptr;
#endif
			Predicts.ServerRegisterObject(World, this);
			Subscription->PredictsFuncID =
				Predicts.ServerRegisterPredictsFunc(World, this, Callback);
		}
	}

	Subscription->CleanupHandle = FContentScopeGuard::GetActiveScope()->OnContentScopeCleanup.AddWeakLambda(
		this,
		[this, CallbackID, WeakSubscription = TWeakObjectPtr<event_subscription>(Subscription)](bool bTerminated)
		{
			if (SubscribedCallbacks.IsValidIndex(CallbackID))
			{
				SubscribedCallbacks.RemoveAt(CallbackID);
			}

			if (WeakSubscription.IsValid())
			{
				if (WeakSubscription->PredictsFuncID.IsValid())
				{
					VersePredicts().ServerUnregisterPredictsFunc(WeakSubscription->PredictsFuncID);
				}
				WeakSubscription->Reset();
			}

			NotifyListenersChanged();
		});
		
	NotifyListenersChanged();
}

TInterfaceInstance<cancelable> event::Subscribe(TVerseFunction<void(FVerseValue const&)> Callback)
{
	event_subscription* Subscription = NewObject<event_subscription>();
	SubscribeInternal(Subscription, Callback);

	::Verse::Stm::OnRollback([this, Subscription]()
		{
			UnsubscribeInternal(Subscription);
		});

	return Subscription;
}

void event::Unsubscribe(TNonNullPtr<event_subscription> Subscription)
{
	if (ensure(SubscribedCallbacks.IsValidIndex(Subscription->InternalID)))
	{
		TVerseFunction<void(FVerseValue const&)> Callback = SubscribedCallbacks[Subscription->InternalID].template Get<1>();
		::Verse::Stm::OnRollback([this, Subscription, Callback]()
		{
			SubscribeInternal(Subscription, Callback);
		});

		UnsubscribeInternal(Subscription);
	}
}

void event::UnsubscribeInternal(TNonNullPtr<event_subscription> Subscription)
{
	if (ensure(SubscribedCallbacks.IsValidIndex(Subscription->InternalID)))
	{
		if (Subscription->CleanupHandle.IsValid())
		{
			TTuple<TWeakPtr<FContentScope>, TVerseFunction<void(FVerseValue const&)>>& ScopeAndCallback =
				SubscribedCallbacks[Subscription->InternalID];
			const TSharedPtr<FContentScope>& Scope = ScopeAndCallback.template Get<0>().Pin();
			if (Scope.IsValid())
			{
				Scope->OnContentScopeCleanup.Remove(Subscription->CleanupHandle);
			}

			if (Subscription->PredictsFuncID.IsValid())
			{
				VersePredicts().ServerUnregisterPredictsFunc(Subscription->PredictsFuncID);
			}
		}
		SubscribedCallbacks.RemoveAt(Subscription->InternalID);

		NotifyListenersChanged();
	}
	Subscription->Reset();
}

void event::Signal(FVerseValue const& Arguments)
{
	FVersePredictsNode Node;
	{
		IVersePredictsModule& Predicts{VersePredicts()};
		const FVersePredictsID Context{Predicts.ObjectIdOf(this, &Node)};

		if (Node.IsClient() && Context.IsValid())
		{
			// TODO: the rest of this function would have to learn about <predicts> if Await() ever
			// acquires the <predicts> effect
			Predicts.ClientForEachPredictsFuncInContext(
				Node, Context, [&Arguments](FVersePredictsFunction& Func) { Func.Invoke(Arguments); });
			return;
		}
	}

	// Note that this mechanism is similar to `task::PhaseToComplete()`

	// Set bDuringSignal while resuming
	TGuardValue GuardDuringSignal(bDuringSignal, true);

	if (SuspendedAwaits.Num() > 0)
	{
		const FExecutionContext& ExecContext = FExecutionContext::GetActiveContext();

		// Transfer over `Await()` calls so that any new `Await()` calls associated with this event during
		// this call to `Signal()` are logically separate and not accidentally resumed at the same time.
		FResumeFrame Frame{ MoveTemp(SuspendedAwaits), ResumingAwaits };
		ResumingAwaits = &Frame;

		// Note that the frame could have other `Await()` tasks removed due to cancels, etc. as
		// each `Await()` task resumes

		// Pop `Await()` tasks in FIFO order (so order encountered in code can direct order triggered).
		do
		{
			TVerseCall<FVerseValue> Awaiter = MoveTemp(Frame.Awaits.GetData()[0]);
			Frame.Awaits.RemoveAt(0);
			Awaiter.Return(ExecContext, Arguments);
		} while (bDuringSignal && Frame.Awaits.Num() > 0);

		// Pop our frame.
		ResumingAwaits = Frame.Previous;
	}

	if (SubscribedCallbacks.Num() > 0)
	{
		// Resolved again: an awaiter resumed above may have made the first <predicts> subscription,
		// which registers this event with Predicts.
		VersePredicts().ObjectIdOf(this, &Node);
		SubscribedCallbacks.Signal(Arguments, Node);
	}
}

bool event::HasListeners() const
{
	return GetAwaitCount() > 0 || GetSubscriptionCount() > 0;
}

int32 event::GetAwaitCount() const
{
	return SuspendedAwaits.Num();
}

int32 event::GetSubscriptionCount() const
{
	IVersePredictsModule& Predicts{VersePredicts()};
	FVersePredictsNode Node;
	const FVersePredictsID Context{Predicts.ObjectIdOf(this, &Node)};

	if (Node.IsClient() && Context.IsValid())
	{
		return Predicts.ClientNumPredictsFuncsInContext(Node, Context);
	}

	return SubscribedCallbacks.Num();
}

FDelegateHandle event::AddListenersChangedCallback(FEventListenersChanged Delegate)
{
	return OnListenersChanged.Add(MoveTemp(Delegate));
}

void event::RemoveListenersChangedCallback(FDelegateHandle Handle)
{
	OnListenersChanged.Remove(Handle);
}

void event::NotifyListenersChanged()
{
	// TMulticastDelegate::Broadcast is re-entrancy safe: a callback that adds or removes a listener
	// during notification can't invalidate the iteration.
	OnListenersChanged.Broadcast(*this);
}

void event::RemoveAwaitCall(const TVerseCall<FVerseValue>& Call)
{
	SuspendedAwaits.Remove(Call);

	if (bDuringSignal)
	{
		for (FResumeFrame* Frame = ResumingAwaits; Frame != nullptr; Frame = Frame->Previous)
		{
			Frame->Awaits.Remove(Call);
		}
	}

	NotifyListenersChanged();
}

void event::BeginDestroy()
{
	// Destroying an event does not cancel any `Await()` tasks - they just never resume.

	// Clearing bDuringSignal stops any drain that might be in progress.
	bDuringSignal = false;

	SuspendedAwaits.Empty();
	SubscribedCallbacks.Empty();

	Super::BeginDestroy();
}

void event::GetResourceSizeEx(FResourceSizeEx& CumulativeResourceSize)
{
	Super::GetResourceSizeEx(CumulativeResourceSize);
	CumulativeResourceSize.AddDedicatedSystemMemoryBytes(SuspendedAwaits.GetAllocatedSize() + 
		SubscribedCallbacks.GetAllocatedSize() + 
		OnListenersChanged.GetAllocatedSize());
}

void event::AddReferencedObjects(UObject* InThis, FReferenceCollector& Collector)
{
	Super::AddReferencedObjects(InThis, Collector);

	verse::event* Instance = static_cast<verse::event*>(InThis);

	Collector.AllowEliminatingReferences(false);

	for (auto& Awaiter : Instance->SuspendedAwaits)
	{
		Awaiter.AddReferencedObjects(Collector);
	}
	for (FResumeFrame* Frame = Instance->ResumingAwaits; Frame != nullptr; Frame = Frame->Previous)
	{
		for (auto& Awaiter : Frame->Awaits)
		{
			Awaiter.AddReferencedObjects(Collector);
		}
	}
	for (auto& It : Instance->SubscribedCallbacks)
	{
		It.Value.AddReferencedObjects(Collector);
	}

	Collector.AllowEliminatingReferences(true);
}

FVersePredictsID event::GetPredictsContextID() const
{
	return VersePredicts().ObjectIdOf(this);
}

TInterfaceInstance<cancelable> subscribable_event_intrnl::Subscribe(TVerseFunction<void(FVerseValue const&)> Callback)
{
	return Super::Subscribe(Callback);
}

}
