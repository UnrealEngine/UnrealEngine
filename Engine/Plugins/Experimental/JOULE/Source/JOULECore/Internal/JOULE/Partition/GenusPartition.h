// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "JOULECore/Internal/JOULE/Field/Chart.h"

#include <vector>

namespace JOULE
{
	struct FBuildContext;
	struct FVizSink;

	/** Open, cut the handles and merge the boundary loops of one component on the shared lattice; true when it is a strict disk */
	bool PartitionGenusSharedSpace(const FBuildContext& Ctx, FChart& Chart, FVizSink* Sink);

	/** The mesh-space fallback: homology generators label the faces, every label group becomes a chart, closed ones are slit open */
	std::vector<FChart> PartitionGenusMeshSpace(const FBuildContext& Ctx, const FChart& Chart);

	/** Must be single component */
	std::vector<FChart> PartitionGenus(const FBuildContext& Ctx, const FChart& Chart, FVizSink* Sink);
}
