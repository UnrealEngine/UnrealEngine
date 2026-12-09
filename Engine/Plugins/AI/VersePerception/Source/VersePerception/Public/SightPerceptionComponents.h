// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Component.h"
#include "SpatialMath/Vector3.h"

#include "Perception.actor_sight_emitter_component.gen.h"
#include "Perception.sight_emitter_component.gen.h"
#include "Perception.sight_detector_component.gen.h"

namespace verse
{
	/** Native counterpart of the Verse `sight_emitter_component`. Only the members native reads are declared. */
	class sight_emitter_component : public component
	{
		SIGHT_EMITTER_COMPONENT_DEF();

	public:
		/** Backing store for the Verse `PassiveEmissionEnabled` accessors. Read natively as a backstop for an emitter that failed to unenrol. */
		TPtr<bool> PassiveEmissionEnabledInternal;
	};

	/** Native counterpart of the Verse `actor_sight_emitter_component`: a sight_emitter_component standing in for an actor a detector has seen. */
	class actor_sight_emitter_component : public sight_emitter_component
	{
		ACTOR_SIGHT_EMITTER_COMPONENT_DEF();
	};

	/** Native counterpart of the Verse `sight_detector_component`. The five cone values are read whenever the config is rebuilt. */
	class sight_detector_component : public component
	{
		SIGHT_DETECTOR_COMPONENT_DEF();

	public:
		/** Cone half-angle in radians. */
		TPtr<double> HalfAngle;
		/** Cone length in centimeters. */
		TPtr<double> Range;
		/** Radians beyond HalfAngle an already-seen emitter may reach before sight is lost. */
		TPtr<double> HysteresisAngle;
		/** Centimeters beyond Range an already-seen emitter may reach before sight is lost. */
		TPtr<double> HysteresisRange;
		/** Radius of the cone's near field in centimeters. */
		TPtr<double> NearClipRadius;
	};
}
