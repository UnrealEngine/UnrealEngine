// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Assets/AssetTypes.h"
#include "Component.h"

#include "Cadence.possessed_input_component.gen.h"

class UVerseInputEventsBase;

namespace verse
{
	class input_events;

	/** Entity-scoped input_events, signaled with the input of the player possessing the entity; UCadencePossessedInputSubsystem holds their state. */
	class possessed_input_component : public component
	{
		POSSESSED_INPUT_COMPONENT_DEF()

	public:
		TNonNullPtr<verse::input_events> GetInputEvents(TNonNullPtr<verse::input_action> ActionToBind);
	};
}

namespace UE::CadenceSceneGraph
{
	/** verse::input_events is defined privately in VerseInput and derives from UVerseInputEventsBase alone, so both name the same object. */
	inline UVerseInputEventsBase* ToEventsBase(verse::input_events* Events)
	{
		return reinterpret_cast<UVerseInputEventsBase*>(Events);
	}

	inline verse::input_events* ToInputEvents(UVerseInputEventsBase* Events)
	{
		return reinterpret_cast<verse::input_events*>(Events);
	}
}
