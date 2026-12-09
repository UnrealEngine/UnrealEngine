// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "BehaviorTree/BehaviorTreeTypes.h"
#include "Containers/Ticker.h"
#include "Templates/Function.h"
#include "Templates/SharedPointer.h"
#include "UObject/NameTypes.h"
#include "UObject/WeakObjectPtrTemplates.h"

class UBlackboardComponent;
class UBlackboardData;
class UObject;

namespace UE::VerseBlackboard
{
	/**
	 * Observes every key of one blackboard component and reports the value changes by key name, whoever made them.
	 * A report does not prove a net change: a synchronized key propagates to its peers, and a change that a behavior tree
	 * reverted while it paused the notifications is still reported. Changes made while the notifications are paused are
	 * reported once per key when they resume.
	 * A write inside a transaction is reported when the transaction commits, so a write that rolls back reports nothing.
	 * A write outside a transaction is reported on the next tick of the core ticker, never inside the write: a subscriber
	 * must not re-enter the component while it notifies and propagates synchronized keys.
	 * Must be a member of Owner, or be destroyed before it. Game thread only.
	 */
	class FBlackboardChangeListener
	{
	public:
		using FOnValueChanged = TFunction<void(FName KeyName)>;

		/** OnValueChanged is called only while Owner is alive. */
		FBlackboardChangeListener(const UObject& InOwner, FOnValueChanged&& InOnValueChanged);
		~FBlackboardChangeListener();

		FBlackboardChangeListener(const FBlackboardChangeListener&) = delete;
		FBlackboardChangeListener& operator=(const FBlackboardChangeListener&) = delete;

		/**
		 * Observes Component instead of the current component; null stops the observation.
		 * Does nothing when the component, its asset and its key count are the ones already observed, so it is cheap to call
		 * before each use, and it observes the keys of a new asset after the component is initialized again.
		 * The observers are registered on the next tick of the core ticker, because this call can run inside the notification
		 * of another observer and the component cannot take a new observer then. Changes made before that tick are not
		 * reported. A call inside a transaction schedules the registration when the transaction commits.
		 */
		void SetBlackboard(UBlackboardComponent* Component);

		UBlackboardComponent* GetBlackboard() const
		{
			return Blackboard.Get();
		}

	private:
		/** Shared with the ticker that registers the observers, which this listener cancels by clearing Listener. */
		struct FPendingRegistration
		{
			FBlackboardChangeListener* Listener = nullptr;
			FTSTicker::FDelegateHandle Handle;
		};

		EBlackboardNotificationResult HandleKeyChanged(const UBlackboardComponent& Component, FBlackboard::FKey KeyID);
		void RegisterObservers();
		void StopObserving();

		/** Identifies the observers of this listener on the component; never dereferenced, so it stays usable while Owner is destroyed. */
		const UObject* OwnerKey = nullptr;

		TWeakObjectPtr<const UObject> Owner;

		/** Shared with the deferred reports, which can run after this listener is destroyed. */
		TSharedRef<FOnValueChanged> OnValueChanged;

		TWeakObjectPtr<UBlackboardComponent> Blackboard;
		TWeakObjectPtr<const UBlackboardData> ObservedAsset;
		int32 NumObservedKeys = 0;

		/** Set from SetBlackboard until the observers are registered on the next tick; null when nothing is pending. */
		TSharedPtr<FPendingRegistration> PendingRegistration;
	};
}
