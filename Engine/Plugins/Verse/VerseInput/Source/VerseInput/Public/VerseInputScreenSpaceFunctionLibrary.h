// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "SpatialMath/Vector3.h"

#include "Input.deproject_results.gen.h"

class APlayerController;

namespace verse
{
	// C++ binding for the Verse `deproject_results` struct declared in PlayerInput.native.verse.
	// Both fields are in Verse world space (Forward/Left/Up); convert with VerseSpatialMath::ToFVector
	// if you need UE world space. See PlayerInput.native.verse for the full field docs.
	struct deproject_results
	{
		DEPROJECT_RESULTS_BODY()
		FVVector3 Origin;
		FVVector3 Direction;
	};
}

namespace verse::Input
{
	// Returns the DPI scale factor used by Scene Graph UI for the player's viewport,
	// or 1.0 if there is no player controller. This is the DeviceScaleFactor that
	// callers pass to VerseScreenCoords::PixelsToCm / CmToPixels. Prefers the
	// client-replicated DPI scale from UVerseViewportReplicationComponent so
	// server-side projection matches what the client renders.
	//
	// Module-local; no API decoration needed.
	float GetViewportDPIScale(const APlayerController* PC);
}
