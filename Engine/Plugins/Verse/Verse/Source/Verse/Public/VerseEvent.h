// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Cancelable.h"
#include "VersePredicts.h"
#include "VerseVM/VVMContentScope.h"

#include "Verse.event.gen.h"
#include "Verse.event_base_intrnl.gen.h"
#include "Verse.event_subscription.gen.h"
#include "Verse.subscribable_event_intrnl.gen.h"

#define UE_API VERSE_API

namespace verse {

// Use 0 to avoid negative number conversion issues with int64 event_subscription.InternalID where no conversion is done to/from verse where it can be initialized.
constexpr int32 INVALID_EVENT_SUBSCRIPTION_HANDLE = 0;

class FVerseEventCallbackList : public TSparseArray<TTuple<TWeakPtr<FContentScope>, TVerseFunction<void(FVerseValue const&)>>, FDefaultSparseArrayAllocator>
{
public:
	int64 AddCallback(TVerseFunction<void(FVerseValue const&)> Callback);
	void Signal(FVerseValue const& Arguments);

private:
	int32 GetNextID();
	void GetShuffledKeys(TArray<int32>& Keys) const;
	
	int32 NextId = 0;
};

class event_subscription : public UObject
{
	EVENT_SUBSCRIPTION_BODY()

public:
	// Verse API
	UE_API void Cancel();

	UE_API bool IsValid() const;

private:
	int64 InternalID = INVALID_EVENT_SUBSCRIPTION_HANDLE;
	TPtr<TOptional<TNonNullPtr<event_base_intrnl>>> InternalEvent;
	FDelegateHandle CleanupHandle;
	FVersePredictsID PredictsFuncID;

	UE_API void Reset();

	friend event;
};

// Name mangled to avoid collision with creator code despite epic_internal SOL-7898
class event_base_intrnl : public UObject
{
	EVENT_BASE_INTRNL_BODY();

public:
	virtual void Unsubscribe(TNonNullPtr<event_subscription> Subscription) { check(false); }
};


DECLARE_DELEGATE_OneParam(FEventListenersChanged, const class event&);

class event : public event_base_intrnl
{
	EVENT_BODY();

public:
	// Verse API
	UE_API virtual FVerseResult Await(TVerseCall<FVerseValue> Call) ;
	UE_API virtual void Signal(FVerseValue const& Arguments);

	UE_API virtual TInterfaceInstance<verse::cancelable> Subscribe(TVerseFunction<void(FVerseValue const&)> Callback);

	UE_API virtual void Unsubscribe(TNonNullPtr<event_subscription> Subscription) override;
	UE_API virtual void BeginDestroy() override;
	UE_API virtual void GetResourceSizeEx(FResourceSizeEx& CumulativeResourceSize) override;

	UE_API bool HasListeners() const;
	UE_API int32 GetAwaitCount() const;
	UE_API int32 GetSubscriptionCount() const;

	static UE_API void AddReferencedObjects(UObject* InThis, FReferenceCollector& Collector);

	// Register a callback invoked whenever the set of listeners (awaits or subscriptions) on this
	// event changes. Returns a handle that can be passed to RemoveListenersChangedCallback.
	UE_API FDelegateHandle AddListenersChangedCallback(FEventListenersChanged Delegate);
	UE_API void RemoveListenersChangedCallback(FDelegateHandle Handle);

protected:
	UE_API void SubscribeInternal(TNonNullPtr<event_subscription> Subscription, TVerseFunction<void(FVerseValue const&)> Callback);
	UE_API void UnsubscribeInternal(TNonNullPtr<event_subscription> Subscription);

	FVersePredictsID GetPredictsContextID() const;

private:
	void RemoveAwaitCall(TVerseCall<FVerseValue> Awaiter);

	// Notify all registered ListenersChanged callbacks that the listener set has changed.
	void NotifyListenersChanged();

	// Broadcasts whenever the set of listeners (awaits or subscriptions) on this event changes.
	TMulticastDelegate<void(const event&)> OnListenersChanged;

	// Currently tracked Await() calls
	TArray<TVerseCall<FVerseValue>> SuspendedAwaits;

	// Await() calls being resumed, as an stack of frames - one entry per active Signal() call. 
	struct FResumeFrame
	{
		TArray<TVerseCall<FVerseValue>> Awaits;
		FResumeFrame* Previous = nullptr;
	};
	FResumeFrame* ResumingAwaits = nullptr;

	FVerseEventCallbackList SubscribedCallbacks;

	bool bDuringSignal = false;

	FVersePredictsID PredictsContextOverride;
};

// Name mangled to avoid collision with creator code despite epic_internal SOL-7898
class subscribable_event_intrnl : public event
{
	SUBSCRIBABLE_EVENT_INTRNL_BODY();

public:
	// Verse API
	virtual void Signal(const FVerseValue& Arguments) override
	{
		// nb: this function exists because subscribable_event_intrnl (in Verse) overrides Signal to add
		//     the <predicts> effect. since Signal is a <native> function, it requires an
		//     "implementation" here. (event.Signal's native implementation handles <predicts>, but its
		//     Verse declaration does not have the <predicts> effect.)
		event::Signal(Arguments);
	}
};
}

#undef UE_API
