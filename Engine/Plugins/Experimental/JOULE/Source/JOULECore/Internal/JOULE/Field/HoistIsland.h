// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "JOULECore/Internal/JOULE/Field/Chart.h"
#include "HAL/Platform.h"

namespace JOULE
{
	struct FHoistIsland
	{
		/** Solved sub-chart (own geometry, decisions and field state) */
		FChart Chart;

		/** Atlas ownership: chart hoisted FROM (-1 = main, else island idx) */
		int32 ParentChart = -1;
	};
}
