// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "JOULECore/Internal/JOULE/Chart/SolvedChartSet.h"
#include "JOULECore/Internal/JOULE/Field/Chart.h"
#include "JOULECore/Internal/JOULE/Field/HoistIsland.h"

#include <vector>

std::vector<JOULE::FChart*> JOULE::FSolvedChartSet::Finals()
{
	std::vector<FChart*> Out;
	if (ChartMeshes.empty())
	{
		Out.push_back(&Main);
		return Out;
	}

	Out.reserve(ChartMeshes.size());
	for (FChart& Chart : ChartMeshes)
	{
		Out.push_back(&Chart);
	}

	return Out;
}

std::vector<JOULE::FChart*> JOULE::FSolvedChartSet::FieldPieces()
{
	std::vector<FChart*> Out = Finals();
	for (FHoistIsland& Island : Islands)
	{
		Out.push_back(&Island.Chart);
	}

	return Out;
}

std::vector<JOULE::FChart*> JOULE::FSolvedChartSet::AllPieces()
{
	return FieldPieces();
}
