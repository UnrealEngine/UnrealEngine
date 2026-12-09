// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "AI/Blackboard/BlackboardChangeListener.h"

#include "AutoRTFM.h"
#include "BehaviorTree/BlackboardComponent.h"
#include "BehaviorTree/BlackboardData.h"
#include "Containers/Ticker.h"
#include "Templates/UnrealTemplate.h"
#include "UObject/Object.h"

namespace UE::VerseBlackboard
{
	namespace Private
	{
		/** The report outlives the listener, so it takes what it needs by value and checks that the owner is alive. */
		void ReportChange(const TWeakObjectPtr<const UObject>& WeakOwner, const TSharedRef<FBlackboardChangeListener::FOnValueChanged>& Callback, FName KeyName)
		{
			if (WeakOwner.IsValid())
			{
				(*Callback)(KeyName);
			}
		}
	}

	FBlackboardChangeListener::FBlackboardChangeListener(const UObject& InOwner, FOnValueChanged&& InOnValueChanged)
		: OwnerKey(&InOwner)
		, Owner(&InOwner)
		, OnValueChanged(MakeShared<FOnValueChanged>(MoveTemp(InOnValueChanged)))
	{
	}

	FBlackboardChangeListener::~FBlackboardChangeListener()
	{
		StopObserving();
	}

	void FBlackboardChangeListener::SetBlackboard(UBlackboardComponent* Component)
	{
		const UBlackboardData* Asset = Component ? Component->GetBlackboardAsset() : nullptr;
		const int32 NumKeys = Asset ? Asset->GetNumKeys() : 0;
		if (Component == Blackboard.Get() && Asset == ObservedAsset.Get() && NumKeys == NumObservedKeys)
		{
			return;
		}

		// The component only marks the observers as removed while it notifies, so stopping is safe at any time
		StopObserving();

		if (!Component || !Owner.IsValid())
		{
			return;
		}

		// Registering an observer adds to the container that the component iterates while it notifies, and this call can
		// run synchronously inside the notification of another observer, so the registration waits for the next tick.
		Blackboard = Component;
		ObservedAsset = Asset;
		NumObservedKeys = NumKeys;

		PendingRegistration = MakeShared<FPendingRegistration>();
		PendingRegistration->Listener = this;
		auto AddRegistrationTicker = [Pending = PendingRegistration]()
		{
			if (!Pending->Listener)
			{
				return;
			}

			Pending->Handle = FTSTicker::GetCoreTicker().AddTicker(TEXT("VerseBlackboardRegister"), 0.0f, [Pending](float)
			{
				if (FBlackboardChangeListener* Listener = Pending->Listener)
				{
					Listener->RegisterObservers();
				}
				return false;
			});
		};

		if (AutoRTFM::IsTransactional())
		{
			// A call that rolls back schedules nothing, and the state above is rolled back with it
			AutoRTFM::OnCommit(MoveTemp(AddRegistrationTicker));
		}
		else
		{
			AddRegistrationTicker();
		}
	}

	void FBlackboardChangeListener::RegisterObservers()
	{
		PendingRegistration.Reset();

		UBlackboardComponent* Component = Blackboard.Get();
		const UObject* OwnerObject = Owner.Get();
		if (!Component || !OwnerObject || Component->GetBlackboardAsset() != ObservedAsset.Get())
		{
			// A stale asset is observed again by the next SetBlackboard call, which sees the difference
			return;
		}

		for (int32 KeyIndex = 0; KeyIndex < NumObservedKeys; ++KeyIndex)
		{
			// The weak binding unbinds itself when Owner dies, and the component then drops the observer
			Component->RegisterObserver(FBlackboard::FKey(KeyIndex), OwnerKey,
				FOnBlackboardChangeNotification::CreateWeakLambda(OwnerObject, [this](const UBlackboardComponent& ChangedComponent, FBlackboard::FKey KeyID)
				{
					return HandleKeyChanged(ChangedComponent, KeyID);
				}));
		}
	}

	EBlackboardNotificationResult FBlackboardChangeListener::HandleKeyChanged(const UBlackboardComponent& Component, FBlackboard::FKey KeyID)
	{
		if (!Owner.IsValid())
		{
			return EBlackboardNotificationResult::RemoveObserver;
		}

		const FName KeyName = Component.GetKeyName(KeyID);
		if (AutoRTFM::IsTransactional())
		{
			// Signal is no_rollback: defer the report so that a write that rolls back reports nothing
			AutoRTFM::OnCommit([WeakOwner = Owner, Callback = OnValueChanged, KeyName]
			{
				Private::ReportChange(WeakOwner, Callback, KeyName);
			});
		}
		else
		{
			// A subscriber that writes a blackboard key from inside the notification would re-enter the component while it
			// propagates synchronized keys, so a write outside a transaction reports on the next tick
			FTSTicker::GetCoreTicker().AddTicker(TEXT("VerseBlackboardChange"), 0.0f, [WeakOwner = Owner, Callback = OnValueChanged, KeyName](float)
			{
				Private::ReportChange(WeakOwner, Callback, KeyName);
				return false;
			});
		}

		return EBlackboardNotificationResult::ContinueObserving;
	}

	void FBlackboardChangeListener::StopObserving()
	{
		if (PendingRegistration)
		{
			// A transaction cannot remove the ticker, but the cleared listener turns it into a no-op, and a rollback restores it
			PendingRegistration->Listener = nullptr;
			if (!AutoRTFM::IsTransactional() && PendingRegistration->Handle.IsValid())
			{
				FTSTicker::GetCoreTicker().RemoveTicker(PendingRegistration->Handle);
			}
			PendingRegistration.Reset();
		}

		if (UBlackboardComponent* Component = Blackboard.Get())
		{
			Component->UnregisterObserversFrom(OwnerKey);
		}

		Blackboard.Reset();
		ObservedAsset.Reset();
		NumObservedKeys = 0;
	}
}
