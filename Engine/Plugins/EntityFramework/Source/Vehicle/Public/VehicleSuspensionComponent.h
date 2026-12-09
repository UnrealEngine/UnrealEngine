// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Component.h"

#include "Vehicles.vehicle_suspension_component.gen.h"

namespace verse
{
	// Empty base for all vehicle suspension components. Allows GetComponentByType<vehicle_suspension_component>
	// to find any suspension component regardless of its concrete subtype.
	class vehicle_suspension_component : public component
	{
		VEHICLE_SUSPENSION_COMPONENT_DEF();
	};
}
