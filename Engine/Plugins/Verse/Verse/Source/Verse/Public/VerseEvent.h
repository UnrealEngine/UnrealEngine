// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Cancelable.h"
#include "Listenable.h"
#include "Signalable.h"
#include "Subscribable.h"
#include "VersePredicts.h"
#include "VerseVM/VVMContentScope.h"
#include "VerseEvent.generated.h"

#define UE_API VERSE_API

namespace verse {

// Use 0 to avoid negative number conversion issues with int64 event_subscription.InternalID where no conversion is done to/from verse where it can be initialized.
constexpr int32 INVALID_EVENT_SUBSCRIPTION_HANDLE = 0;

class FVerseEventCallbackList : public TSparseArray<TTuple<TWeakPtr<FContentScope>, TVerseFunction<void(FVerseValue const&)>>, FDefaultSparseArrayAllocator>
{
public:
	int64 AddCallback(TVerseFunction<void(FVerseValue const&)> Callback);
	/**
	 * Runs every callback.
	 * Node is the Predicts node the event belongs to, the server's once the server registered it:
	 * a <predicts> callback's run there is bracketed (verse::FScopedServerPredictsContext).
	 */
	void Signal(FVerseValue const& Arguments, FVersePredictsNode Node);

private:
	int32 GetNextID();
	void GetShuffledKeys(TArray<int32>& Keys) const;
	
	int32 NextId = 0;
};

UCLASS(MinimalAPI, Verse = (name = "event_subscription", module = "Verse"))
class event_subscription : public UObject VINTERFACES(verse::Icancelable)
{
	GENERATED_BODY()

public:

	UFUNCTION(Verse = (verse_callable, override))
	UE_API void Cancel() override;

	UE_API bool IsValid() const;

private:
	UPROPERTY()
	verse::TPtr<TOptional<TNonNullPtr<verse::event_base_intrnl>>> InternalEvent;

	int64 InternalID = INVALID_EVENT_SUBSCRIPTION_HANDLE;
	FDelegateHandle CleanupHandle;
	FVersePredictsID PredictsFuncID;

	UE_API void Reset();

	friend event;
};

// Name mangled to avoid collision with creator code despite epic_internal SOL-7898
UCLASS(MinimalAPI, Verse = (name = "event_base_intrnl", module = "Verse"))
class event_base_intrnl : public UObject
{
	GENERATED_BODY()

public:
	virtual void Unsubscribe(TNonNullPtr<event_subscription> Subscription) { check(false); }
};

using FEventListenersChanged = TDelegate<void(const class event&), FTransactionallySafeDelegateUserPolicy>;

UCLASS(MinimalAPI, Verse = (name = "event", module = "Verse"))
class event : public event_base_intrnl VINTERFACES(verse::Isignalable, verse::Ilistenable) // Also implements non-native verse interface awaitable
{
	GENERATED_BODY()

public:
	UFUNCTION(Verse = (verse_callable, no_rollback, name = "Await"))
	UE_API virtual FVerseResult Await(TVerseCall<FVerseValue> Call);

	UFUNCTION(Verse = (verse_callable, override, no_rollback))
	UE_API virtual void Signal(FVerseValue const& Val) override;

	// You may need to add 'verse = (name = "Subscribe(:t->void)")' if the verse name needs 'where' for a template type
	UFUNCTION(Verse = (verse_callable, override, name = "Subscribe(:t->void)"))
	UE_API virtual TInterfaceInstance<verse::cancelable> Subscribe(TVerseFunction<void(FVerseValue const&)> Callback) override;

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
	void RemoveAwaitCall(const TVerseCall<FVerseValue>& Awaiter);

	// Notify all registered ListenersChanged callbacks that the listener set has changed.
	void NotifyListenersChanged();

	// Broadcasts whenever the set of listeners (awaits or subscriptions) on this event changes.
	TMulticastDelegate<void(const event&), FTransactionallySafeDelegateUserPolicy> OnListenersChanged;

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
UCLASS(MinimalAPI, Verse = (name = "subscribable_event_intrnl", module = "Verse"))
class subscribable_event_intrnl : public event VINTERFACES(verse::Ilistenable)
{
	GENERATED_BODY()

public:
	UFUNCTION(Verse = (verse_callable, override, name = "Subscribe(:t->void)"))
	UE_API virtual TInterfaceInstance<verse::cancelable> Subscribe(TVerseFunction<void(FVerseValue const&)> Callback) override;

	UFUNCTION(Verse = (verse_callable, override, no_rollback))
	virtual void Signal(FVerseValue const& Val) override
	{
		// nb: this function exists because subscribable_event_intrnl (in Verse) overrides Signal to add
		//     the <predicts> effect. since Signal is a <native> function, it requires an
		//     "implementation" here. (event.Signal's native implementation handles <predicts>, but its
		//     Verse declaration does not have the <predicts> effect.)
		event::Signal(Val);
	}
};
}

#undef UE_API
