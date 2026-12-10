// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "VerseInputReplicatedDataComponent.h"
#include "VerseInputEventsBase.h"
#include "ControlInput.player_input_base.gen.h"
#include "ControlInput.input_events_base.gen.h"
#include "ControlInput.input_events.gen.h"
#include "ControlInput.player_input.gen.h"
#include "ControlInput_Deprecated.ControlInput.gen.h"


namespace verse
{
class player;
	
namespace ControlInput
{
	CONTROLINPUT_DEPRECATED_API TNonNullPtr<verse::input_action> MakeInputAsset(TNonNullPtr<verse::input_action> Asset, verse::string const& Path);
}


/**
 * Verse-Expose subscribable events for player input!
 */
class input_events_vni_alt final : public UVerseInputEventsBase
{
	INPUT_EVENTS_VNI_ALT_DEF()

private:
	
	// Verse API
	TVal<TInterfaceInstance<verse::listenable>> ActivationTriggeredEvent{ EDefaultConstructNonNullPtr::UnsafeDoNotUse };
	TVal<TInterfaceInstance<verse::listenable>> ActivationCanceledEvent{ EDefaultConstructNonNullPtr::UnsafeDoNotUse };
	TVal<TInterfaceInstance<verse::listenable>> DetectionBeginEvent{ EDefaultConstructNonNullPtr::UnsafeDoNotUse };
	TVal<TInterfaceInstance<verse::listenable>> DetectionOngoingEvent{ EDefaultConstructNonNullPtr::UnsafeDoNotUse };
	TVal<TInterfaceInstance<verse::listenable>> DetectionEndEvent{ EDefaultConstructNonNullPtr::UnsafeDoNotUse };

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

/**
 * The Verse-exposed API for player input. 
 */
class player_input_vni_alt final : public UVerseReplicatedInputDataComponent
{
	PLAYER_INPUT_VNI_ALT_DEF()

public:
	
	// Verse API
	CONTROLINPUT_DEPRECATED_API void AddInputMapping(TNonNullPtr<verse::input_mapping> InputMapping);
	CONTROLINPUT_DEPRECATED_API void RemoveInputMapping(TNonNullPtr<verse::input_mapping> InputMapping);
	CONTROLINPUT_DEPRECATED_API TNonNullPtr<verse::input_events_vni_alt> GetInputEvents(TNonNullPtr<verse::input_action> ActionToBind);
	
protected:

	virtual UVerseInputEventsBase* GetInputEvents_Internal(const UInputAction* NativeInputAction) override;
};


	
}	// namespace verse