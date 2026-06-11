// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "ExecutionPhase.h"
#include "Cancelable.h"
#include "VerseEvent.h"

#include "SceneGraph.execution_subscription.gen.h"
#include "SceneGraph.execution_listenable.gen.h"
#include "SceneGraph.execution_event.gen.h"

#include "VerseExecution.generated.h"

#define UE_API EXECUTION_API

namespace verse
{
	class execution_subscription;
}

UCLASS(MinimalAPI, Abstract)
class UBaseExecution : public UObject
{
	GENERATED_BODY()

public:

	UE_API void BeginDestroy() override;

	void SetPhase(FExecutionPhase* InPhase)
	{
		Phase = InPhase;
	}
	void RegisterSubscription(verse::execution_subscription* Subscription)
	{
		checkf(!RegisteredSubscriptions.Contains(Subscription), TEXT("Subscription should only be registered once"));
		RegisteredSubscriptions.Add(Subscription);
	}
	void UnregisterSubscription(verse::execution_subscription* Subscription)
	{
		RegisteredSubscriptions.Remove(Subscription);
	}
	int32 GetNumSubscriptions()
	{
		return RegisteredSubscriptions.Num();
	}

	UE_API void ClearSubscriptions();

	static UE_API void AddReferencedObjects(UObject* InThis, FReferenceCollector& Collector);

protected:
	FExecutionPhase* Phase = nullptr;
	TArray<TObjectPtr<verse::execution_subscription>> RegisteredSubscriptions;

	TObjectPtr<verse::execution_subscription> AwaitSubscription;
};

namespace verse
{
	class execution_subscription : public UObject
	{
		EXECUTION_SUBSCRIPTION_DEF()

		// Verse API
		UE_API void RunAfter(TNonNullPtr<execution_subscription>);
		UE_API void RunBefore(TNonNullPtr<execution_subscription>);

		EXECUTION_API void BeginDestroy() override;

		EXECUTION_API static void AddReferencedObjects(UObject* InThis, FReferenceCollector& Collector);
		void ExecuteCallback(float DT);

	public:
		EXECUTION_API void Cancel();
		EXECUTION_API void Setup(TNotNull<UBaseExecution*> InOwner, TFunction<void(float)> InCallback, const FUpdateDependencies& InDependencies, FExecutionPhase* InPhase = nullptr, const TVerseFunction<void(FVerseValue const&)>& InVerseCallback = { EDefaultConstructVerseFunction::UnsafeDoNotUse });
		EXECUTION_API bool RegisterFunction();
		EXECUTION_API bool UnregisterFunction();

	public:
		FDelegateHandle CleanupHandle;

	private:

		TObjectPtr<UBaseExecution> Owner;
		FExecutionPhase* Phase = nullptr;
		FUpdateDependencies Dependencies;
		TFunction<void(float)> Callback;
		TVerseFunction<void(FVerseValue const&)> VerseCallback = { EDefaultConstructVerseFunction::UnsafeDoNotUse };

		FUpdateConnector Connector;
	};

	class execution_listenable : public UBaseExecution
	{
		EXECUTION_LISTENABLE_DEF()

		// Verse API		
		UE_API FVerseResult Await(TVerseCall<FVerseValue> Call);
		UE_API TInterfaceInstance<cancelable> Subscribe(TVerseFunction<void(FVerseValue const&)> Callback);

	private:
		TVal<TNonNullPtr<verse::subscribable_event_intrnl>> InternalEvent = EDefaultConstructNonNullPtr::UnsafeDoNotUse;
	};

	class execution_event : public UBaseExecution
	{
		EXECUTION_EVENT_DEF()

		// Verse API		
		EXECUTION_API FVerseResult Await(TVerseCall<FVerseValue> Call);
		EXECUTION_API TInterfaceInstance<cancelable> Subscribe(TVerseFunction<void(FVerseValue const&)> Callback);

	public:
		void SetEvent(const FUpdateConnector& InEventConnector)
		{
			EventConnector = InEventConnector;
		}
		FUpdateConnectorWeak GetEvent() const
		{
			return EventConnector;
		}

	private:
		TVal<TNonNullPtr<verse::subscribable_event_intrnl>> InternalEvent = EDefaultConstructNonNullPtr::UnsafeDoNotUse;

		FUpdateConnectorWeak EventConnector;
	};

}

#undef UE_API
