// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Component.h"

#include "Vehicles.wheel_position.gen.h"
#include "Vehicles.vehicle_wheel_component.gen.h"

namespace verse
{
	// Empty base for all wheel components. Allows GetComponentByType<vehicle_wheel_component> to find
	// any wheel component regardless of its concrete subtype.
	class vehicle_wheel_component : public component
	{
		VEHICLE_WHEEL_COMPONENT_DEF();
	};
}
