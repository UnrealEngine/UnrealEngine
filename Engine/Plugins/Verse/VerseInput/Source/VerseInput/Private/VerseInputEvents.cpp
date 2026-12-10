// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "VerseInputEvents.h"

#include "Input.input_events_base.gen.ipp"
#include "Input.input_events.gen.ipp"

 namespace verse
 {
 	// Returns true if the given listenable has any subscribers
 	static bool DoesEventHaveAnySubscribers(const TVal<TInterfaceInstance<verse::listenable>>& ListenableEvent)
 	{
 		if (const subscribable_event_intrnl* EventData = Cast<subscribable_event_intrnl>(ListenableEvent.Get().GetObject().Get()))
 		{
 			return EventData->HasListeners();
 		}
 		return false;
 	}
 	
 	INPUT_EVENTS_IMPL()

 	verse::subscribable_event_intrnl* input_events::GetActivationTriggeredEvent() const
 	{
 		return Cast<verse::subscribable_event_intrnl>(TriggerActivationEvent.Get().GetObject().Get());
 	}

 	verse::subscribable_event_intrnl* input_events::GetActivationCanceledEvent() const
 	{
 		return Cast<verse::subscribable_event_intrnl>(CancelActivationEvent.Get().GetObject().Get());
 	}

 	verse::subscribable_event_intrnl* input_events::GetDetectionBeginEvent() const
 	{
 		return Cast<verse::subscribable_event_intrnl>(BeginDetectEvent.Get().GetObject().Get());
 	}

 	verse::subscribable_event_intrnl* input_events::GetDetectionOngoingEvent() const
 	{
 		return Cast<verse::subscribable_event_intrnl>(DetectionOngoingEvent.Get().GetObject().Get());
 	}

 	verse::subscribable_event_intrnl* input_events::GetDetectionEndEvent() const
 	{
 		return Cast<verse::subscribable_event_intrnl>(EndDetectEvent.Get().GetObject().Get());
 	}

 	ETriggerEvent input_events::GetTriggerEventMask() const
 	{
 		ETriggerEvent OutEventMask = ETriggerEvent::None;
 	
 		if (DoesEventHaveAnySubscribers(TriggerActivationEvent))
 		{
 			OutEventMask |= ETriggerEvent::Triggered;
 		}

 		if (DoesEventHaveAnySubscribers(CancelActivationEvent))
 		{
 			OutEventMask |= ETriggerEvent::Canceled;
 		}

 		if (DoesEventHaveAnySubscribers(BeginDetectEvent))
 		{
 			OutEventMask |= ETriggerEvent::Started;
 		}

 		if (DoesEventHaveAnySubscribers(DetectionOngoingEvent))
 		{
 			OutEventMask |= ETriggerEvent::Ongoing;
 		}

 		if (DoesEventHaveAnySubscribers(EndDetectEvent))
 		{
 			OutEventMask |= ETriggerEvent::Completed;
 		}
 	
 		return OutEventMask;
 	}
 }