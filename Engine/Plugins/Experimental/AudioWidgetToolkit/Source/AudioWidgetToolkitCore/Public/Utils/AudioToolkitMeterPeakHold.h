// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"

#define UE_API AUDIOWIDGETTOOLKITCORE_API

namespace UE::Audio::WidgetToolkit
{
	/**
	 * Peak-hold ballistics for a meter level: the peak jumps up to a louder level, holds for the hold time, then eases
	 * back toward the level with the fall time as a time constant (the same easing as the envelope's release). It never
	 * drops below the level it is fed.
	 */
	class FAudioToolkitMeterPeakHold
	{
	public:
		// Advances the peak by InDeltaSeconds against InLevel and returns it. Times are in milliseconds; a fall time of 0
		// snaps to the level once the hold ends.
		UE_API float Update(float InLevel, float InDeltaSeconds, float InHoldTimeMs, float InFallTimeMs);

		// Clears the peak and the hold.
		UE_API void Reset();

	private:
		float Peak = 0.0f;
		float HoldRemainingSeconds = 0.0f;
	};
}

#undef UE_API
