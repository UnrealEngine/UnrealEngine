// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreTypes.h"

namespace UE::AnimGenOffline
{
	// Height above the world ground plane every ground overlay draws at, so target markers, foot
	// outlines and path lines stay coplanar instead of z-fighting with the floor.
	constexpr float GroundOverlayLiftZCm = 0.5f;
}
