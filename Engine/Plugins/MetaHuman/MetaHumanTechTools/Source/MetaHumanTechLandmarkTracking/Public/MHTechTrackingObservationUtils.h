// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "MHTechLandmarkTrackingState.h"

class FMHTechCurveController;

namespace UE::MetaHuman::LandmarkTracking
{
	// Rebuild viewport curves from the controller's visible, potentially edited splines.
	METAHUMANTECHLANDMARKTRACKING_API void UpdateVisibleCurves(FMHTechTrackingObservation& Observation, FMHTechCurveController& Controller);
	// Preserve the complete editable controller alongside the visible observation.
	METAHUMANTECHLANDMARKTRACKING_API void SaveController(FMHTechTrackingObservation& Observation, FMHTechCurveController& Controller);
	// Accepts both current payloads and the original MHA property tags without loading MHA.
	METAHUMANTECHLANDMARKTRACKING_API bool LoadController(const FMHTechTrackingObservation& Observation, FMHTechCurveController& Controller);
}
