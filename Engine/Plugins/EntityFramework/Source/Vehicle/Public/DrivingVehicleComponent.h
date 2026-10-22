// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "VehicleComponent.h"

#include "Vehicles.driving_vehicle_component.gen.h"

namespace verse
{
	// Empty intermediate base for wheeled ground vehicles (car, motorcycle).
	class driving_vehicle_component : public vehicle_component
	{
		DRIVING_VEHICLE_COMPONENT_DEF();
	};
}
