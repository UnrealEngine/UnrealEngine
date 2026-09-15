// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Component.h"

#include "VehicleFramework.wheel_position.gen.h"
#include "VehicleFramework.vehicle_wheel_component.gen.h"

namespace verse
{
	// Empty base for all wheel components. Allows GetComponentByType<vehicle_wheel_component> to find
	// any wheel component regardless of its concrete subtype.
	class vehicle_wheel_component : public component
	{
		VEHICLE_WHEEL_COMPONENT_DEF();
	};
}
