// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "HAL/Platform.h"

#include <map>
#include <unordered_map>
#include <vector>

namespace JOULE
{
	struct FNonManifoldEdge
	{
		/** Lower endpoint */
		int32 U = -1;

		/** Upper endpoint */
		int32 V = -1;

		/** How many faces meet on this edge */
		int32 IncidentFaces = 0;
	};

	struct FBoundaryReport
	{
		/** Boundary-edge degree per vertex (verts on no boundary edge are absent) */
		std::map<int32, int32> BoundaryDegree;

		/** Verts with boundary degree != 2, ascending */
		std::vector<int32> PinchVerts;

		/** Edges with more than two incident faces, ascending (U, V) */
		std::vector<FNonManifoldEdge> NonManifoldEdges;
	};

	FBoundaryReport BuildBoundaryReport(const std::unordered_map<uint64, int32>& EdgeFaceCount);
}
