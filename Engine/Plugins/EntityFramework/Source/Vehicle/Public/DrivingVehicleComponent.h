// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
