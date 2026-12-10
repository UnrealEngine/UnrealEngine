// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Templates/Function.h"

#define UE_API AUDIOWIDGETTOOLKITCORE_API

namespace UE::Audio::WidgetToolkit
{
	// Fills OutRatios with line positions (0..1 from the left or top edge) for a grid InLength slate units long along its axis.
	// OutRatios arrives empty and may be filled in any order; the grid sorts it and leaves out ratios that are not finite or
	// fall outside 0..1. Called on every paint, on the game thread, so keep it cheap.
	using FAudioToolkitGridLineSource = TFunction<void(float /*InLength*/, TArray<float>& /*OutRatios*/)>;

	namespace AxisGridUtils
	{
		// Minor line positions for InNumMinorDivisions (up to MaxMinorDivisions) segments per gap of the ascending
		// InMajorRatios, carried on past the outer majors to the 0..1 edges at the outer gaps' spacing. A gap whose minor
		// spacing falls below InMinMinorGap (a ratio) gets none. None below two majors or two divisions.
		UE_API void BuildMinorRatios(const TArray<float>& InMajorRatios, int32 InNumMinorDivisions, float InMinMinorGap, TArray<float>& OutMinorRatios);
	}
}

#undef UE_API
