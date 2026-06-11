// Copyright Epic Games, Inc. All Rights Reserved.

#include "VerseExecution.h"
#include "VerseStm.h"
#include "VerseRuntimeType.h"
#include "VerseContentScope.h"
#include "Cancelable.h"
#include "VerseValue.h"
#include "AutoRTFM.h"
#include "SceneGraph.execution_subscription.gen.ipp"
#include "SceneGraph.execution_listenable.gen.ipp"
#include "SceneGraph.execution_event.gen.ipp"

// ----------------------------------------------------------------
// UBaseExecution
// ----------------------------------------------------------------

#include UE_INLINE_GENERATED_CPP_BY_NAME(VerseExecution)
void UBaseExecution::BeginDestroy()
{
	UObject::BeginDestroy();

	ClearSubscriptions();
}

void UBaseExecution::ClearSubscriptions()
{
	TArray<TObjectPtr<verse::execution_subscription>> TmpRegisteredSubscriptions = RegisteredSubscriptions;
	for (verse::execution_subscription* Subscription :  TmpRegisteredSubscriptions)
	{
		if (IsValid(Subscription))
		{
			Subscription->UnregisterFunction();
		}
	}
	RegisteredSubscriptions.Reset();
	AwaitSubscription = nullptr;
}

void UBaseExecution::AddReferencedObjects(UObject* InThis, FReferenceCollector& Collector)
{
	Super::AddReferencedObjects(InThis, Collector);

	UBaseExecution* Instance = static_cast<UBaseExecution*>(InThis);

	Collector.AddReferencedObjects(Instance->RegisteredSubscriptions);
	Collector.AddReferencedObject(Instance->AwaitSubscription);
}

namespace verse {

	// ----------------------------------------------------------------
	// execution_subscription
	// ----------------------------------------------------------------
	EXECUTION_SUBSCRIPTION_IMPL()

	void execution_subscription::Cancel()
	{
		if (UnregisterFunction())
		{
			// Rollback needs to re-subscribe to the update
			::Verse::Stm::OnRollback([this]()
			{
				RegisterFunction();
			});

			::Verse::Stm::OnCommit(
				[this]()
				{
					if (CleanupHandle.IsValid() && FContentScopeGuard::IsActive())
					{
						FContentScopeGuard::GetActiveScope()->OnContentScopeCleanup.Remove(CleanupHandle);
					}
				});
		}
	}

	void execution_subscription::RunAfter(TNonNullPtr<execution_subscription> InRunAfter)
	{
		Dependencies.RunAfter.Add(InRunAfter->Connector);
		if (Connector.IsConnected())
		{
			if (ensureMsgf(UExecutionSubsystem::Get(), TEXT("Expecting to have the Execution subsystem to exist by this time")) )
			{
				if (Phase)
				{
					Phase->RunAfter(Connector, InRunAfter->Connector);
				}
				else
				{
					UExecutionSubsystem::Get()->GetManager().RunAfter(Connector, InRunAfter->Connector);
				}
			}
		}
	}

	void execution_subscription::RunBefore(TNonNullPtr<execution_subscription> InRunBefore)
	{
		Dependencies.RunBefore.Add(InRunBefore->Connector);
		if (Connector.IsConnected())
		{
			if (ensureMsgf(UExecutionSubsystem::Get(), TEXT("Expecting to have the Execution subsystem to exist by this time")) )
			{
				if (Phase)
				{
					Phase->RunBefore(Connector, InRunBefore->Connector);
				}
				else
				{
					UExecutionSubsystem::Get()->GetManager().RunBefore(Connector, InRunBefore->Connector);
				}
			}
		}
	}

	void execution_subscription::BeginDestroy()
	{
		UnregisterFunction();

		Super::BeginDestroy();
	}

	void execution_subscription::Setup(TNotNull<UBaseExecution*> InOwner, TFunction<void(float)> InCallback, const FUpdateDependencies& InDependencies, FExecutionPhase* InPhase, const TVerseFunction<void(FVerseValue const&)>& InVerseCallback)
	{
		Owner = InOwner;
		Callback = InCallback;
		Dependencies = InDependencies;
		Phase = InPhase;
		VerseCallback = InVerseCallback;
	}

	void execution_subscription::AddReferencedObjects(UObject* InThis, FReferenceCollector& Collector)
	{
		Super::AddReferencedObjects(InThis, Collector);

		execution_subscription* Instance = static_cast<execution_subscription*>(InThis);
		Collector.AddReferencedObject(Instance->Owner);
		Instance->VerseCallback.AddReferencedObjects(Collector);
	}

	void execution_subscription::ExecuteCallback(float DT)
	{
		Callback(DT);
	}

	bool execution_subscription::RegisterFunction()
	{
		if (Connector.IsConnected())
		{
			UE_LOGF(LogExecutionManager, Warning, "Expecting the connectors to not be connected.")
			return false;
		}

		if (ensureMsgf(UExecutionSubsystem::Get(), TEXT("Expecting to have the Execution subsystem to exist by this time")) )
		{
			if (Phase)
			{
				Connector = Phase->RegisterObject(this, &execution_subscription::ExecuteCallback, Dependencies, 0.0);
			}
			else
			{
				Connector = UExecutionSubsystem::Get()->GetManager().RegisterObject(this, &execution_subscription::ExecuteCallback, Dependencies, 0.0);
			}
		}

		if (ensureMsgf(IsValid(Owner), TEXT("Expecting the owner to be valid at this point")))
		{
			Owner->RegisterSubscription(this);
		}

		return true;
	}

	bool execution_subscription::UnregisterFunction()
	{
		// Check if we are already unregistered
		if (!Connector.IsConnected())
		{
			return false;
		}

		//@todo-ec: we need a better way of ensuring these calls don't fail 
		// but as of now, Subsystems can disappear while we still have objects 
		// in the GC waiting to be destroyed so, we're extra safe. 
		if (UExecutionSubsystem::Get())
		{
			if (Phase)
			{
				Phase->Unregister(Connector);
			}
			else
			{
				UExecutionSubsystem::Get()->GetManager().Unregister(Connector);
			}
		}

		if (IsValid(Owner))
		{
			Owner->UnregisterSubscription(this);
		}
		return true;
	}

	// ----------------------------------------------------------------
	// execution_listenable
	// ----------------------------------------------------------------
	EXECUTION_LISTENABLE_IMPL()

	FVerseResult execution_listenable::Await(TVerseCall<FVerseValue> Call)
	{
		TSharedRef<FContentScope> SubscriberContentScope = FContentScopeGuard::GetActiveScope();

		// First time through need to setup the signal
		if (!AwaitSubscription)
		{
			AwaitSubscription = NewObject<execution_subscription>();
			AwaitSubscription->Setup(this, [this, SubscriberContentScope](float DT)
			{
				if (InternalEvent->GetAwaitCount() > 0)
				{
					FContentScopeGuard ContentScopeGuard(SubscriberContentScope);
					InternalEvent->Signal(FVerseValue((double)DT));
				}
				else
				{
					// No more awaits, we can unregister the signal
					AwaitSubscription->UnregisterFunction();
					AwaitSubscription = nullptr;
				}

			}, FUpdateDependencies(), Phase);
			AwaitSubscription->RegisterFunction();
		}

		return InternalEvent->Await(Call);
	}

	TInterfaceInstance<cancelable> execution_listenable::Subscribe(TVerseFunction<void(FVerseValue const&)> InCallback)
	{
		TSharedRef<FContentScope> SubscriberContentScope = FContentScopeGuard::GetActiveScope();
		execution_subscription* Subscription = NewObject<execution_subscription>();

		Subscription->CleanupHandle = SubscriberContentScope->OnContentScopeCleanup.AddWeakLambda(this,
			[this, WeakSubscription = TWeakObjectPtr<execution_subscription>(Subscription)](bool bTerminated)
			{
				if (auto StrongSub = WeakSubscription.Pin())
				{
					StrongSub->Cancel();
				}
			});

		Subscription->Setup(this, [SubscriberContentScope, InCallback](float DT)
		{
			//@todo-ec : validate if we need further validation that the context is valid (see DeviceEvents)
			FContentScopeGuard ContentScopeGuard(SubscriberContentScope);
			InCallback(FExecutionContext::GetActiveContext(), FVerseValue((double)DT));
		}, FUpdateDependencies(), Phase, InCallback);
		Subscription->RegisterFunction();
		return Subscription;
	}

	// ----------------------------------------------------------------
	// execution_event
	// ----------------------------------------------------------------
	EXECUTION_EVENT_IMPL()
	FVerseResult execution_event::Await(TVerseCall<FVerseValue> Call)
	{
		TSharedRef<FContentScope> SubscriberContentScope = FContentScopeGuard::GetActiveScope();

		// First time through need to setup the signal
		if (!AwaitSubscription)
		{
			FUpdateDependencies Dependencies;
			if (EventConnector.IsConnected())
			{
				Dependencies.RunAfter.Add(EventConnector);
			}

			AwaitSubscription = NewObject<execution_subscription>();
			AwaitSubscription->Setup(this, [this, SubscriberContentScope](float)
			{
				if (InternalEvent->GetAwaitCount() > 0)
				{
					FContentScopeGuard ContentScopeGuard(SubscriberContentScope);
					InternalEvent->Signal(FVerseValue(tuple<>()));
				}
				else
				{
					// No more awaits, we can unregister the signal
					AwaitSubscription->UnregisterFunction();
					AwaitSubscription = nullptr;
				}
			}, Dependencies);

			AwaitSubscription->RegisterFunction();
		}

		return InternalEvent->Await(Call);
	}

	TInterfaceInstance<cancelable> execution_event::Subscribe(TVerseFunction<void(FVerseValue const&)> InCallback)
	{
		TSharedRef<FContentScope> SubscriberContentScope = FContentScopeGuard::GetActiveScope();

		FUpdateDependencies Dependencies;
		if (EventConnector.IsConnected())
		{
			Dependencies.RunAfter.Add(EventConnector);
		}

		execution_subscription* Subscription = NewObject<execution_subscription>();
		Subscription->Setup(this, [this, SubscriberContentScope, InCallback](float)
		{
			//@todo-ec : validate if we need further validation that the context is valid (see DeviceEvents)
			FContentScopeGuard ContentScopeGuard(SubscriberContentScope);
			InCallback(FExecutionContext::GetActiveContext(), FVerseValue(tuple<>()));
		}, Dependencies);

		Subscription->RegisterFunction();
		return Subscription;
	}
}
