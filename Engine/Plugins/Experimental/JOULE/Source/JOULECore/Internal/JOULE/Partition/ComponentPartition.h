// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "JOULECore/Internal/JOULE/Field/Chart.h"

#include <vector>

namespace JOULE
{
	struct FBuildContext;

	/**
	 * Split a multi-component chart into one chart per connected component, each decoupled from the others along
	 * the lattice faces where their leaves meet. Empty when the chart is a single component.
	 */
	std::vector<FChart> PartitionComponents(const FBuildContext& Ctx, FChart& Chart);
}
