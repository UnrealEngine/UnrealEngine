// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "SightPerceptionComponents.h"

#include "Perception.actor_sight_emitter_component.gen.ipp"
#include "Perception.sight_detector_component.gen.ipp"
#include "Perception.sight_emitter_component.gen.ipp"

namespace verse
{
	ACTOR_SIGHT_EMITTER_COMPONENT_IMPL();
	SIGHT_EMITTER_COMPONENT_IMPL();
	SIGHT_DETECTOR_COMPONENT_IMPL();
}
