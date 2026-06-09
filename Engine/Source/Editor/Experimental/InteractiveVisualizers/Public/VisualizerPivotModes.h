// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "HAL/Platform.h"

namespace UE::InteractiveVisualizers
{
enum class EPivotOrientationMode : uint8
{
	World,					// Pivot will be aligned with world axis
	Local,					// Pivot will be aligned with target object's axes
	Normal					// Pivot will be aligned with each transform target's frame of reference
};

enum class EPivotOriginMode : uint8
{
	BoundingBoxCenter,
	Mean,
	PerTarget,
	LastTarget
};
}
