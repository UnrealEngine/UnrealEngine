// Copyright Epic Games, Inc. All Rights Reserved.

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
