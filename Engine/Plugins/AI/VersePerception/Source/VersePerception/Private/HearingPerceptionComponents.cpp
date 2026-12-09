// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "HearingPerceptionComponents.h"

#include "Perception.actor_hearing_emitter_component.gen.ipp"
#include "Perception.hearing_detector_component.gen.ipp"
#include "Perception.hearing_emitter_component.gen.ipp"

namespace verse
{
	HEARING_EMITTER_COMPONENT_IMPL();
	HEARING_DETECTOR_COMPONENT_IMPL();
	ACTOR_HEARING_EMITTER_COMPONENT_IMPL();
}
