// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "VerseInputEventsBase.h"

#include "Input.input_events_base.gen.h"
#include "Input.input_events.gen.h"

 namespace verse
 {
 	/**
  * Verse-Expose subscribable events for player input!
  */
 	class input_events final : public UVerseInputEventsBase
 	{
 		INPUT_EVENTS_DEF()

 	private:
 	
 		// Verse API
 		TVal<TInterfaceInstance<verse::listenable>> TriggerActivationEvent{ EDefaultConstructNonNullPtr::UnsafeDoNotUse };
 		TVal<TInterfaceInstance<verse::listenable>> CancelActivationEvent{ EDefaultConstructNonNullPtr::UnsafeDoNotUse };
 		TVal<TInterfaceInstance<verse::listenable>> BeginDetectEvent{ EDefaultConstructNonNullPtr::UnsafeDoNotUse };
 		TVal<TInterfaceInstance<verse::listenable>> DetectionOngoingEvent{ EDefaultConstructNonNullPtr::UnsafeDoNotUse };
 		TVal<TInterfaceInstance<verse::listenable>> EndDetectEvent{ EDefaultConstructNonNullPtr::UnsafeDoNotUse };

 	public:
 		virtual verse::subscribable_event_intrnl* GetActivationTriggeredEvent() const override;
 		virtual verse::subscribable_event_intrnl* GetActivationCanceledEvent() const override;
 		virtual verse::subscribable_event_intrnl* GetDetectionBeginEvent() const override;
 		virtual verse::subscribable_event_intrnl* GetDetectionOngoingEvent() const override;
 		virtual verse::subscribable_event_intrnl* GetDetectionEndEvent() const override;
 	
 		/**
 		 * @return A bitmask of input event triggers which this input_event currently has subscribers to
 		 */
 		virtual ETriggerEvent GetTriggerEventMask() const override;
 	};
 }