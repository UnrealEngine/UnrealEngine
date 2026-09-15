// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Component.h"

#include "VehicleFramework.vehicle_suspension_component.gen.h"

namespace verse
{
	// Empty base for all vehicle suspension components. Allows GetComponentByType<vehicle_suspension_component>
	// to find any suspension component regardless of its concrete subtype.
	class vehicle_suspension_component : public component
	{
		VEHICLE_SUSPENSION_COMPONENT_DEF();
	};
}
