// Copyright Epic Games, Inc. All Rights Reserved.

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
