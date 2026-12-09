// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "JOULECore/Internal/JOULE/Mesh/MeshHealth.h"
#include "JOULECore/Internal/JOULE/Core/EdgeKey.h"
#include "HAL/Platform.h"

#include <algorithm>
#include <unordered_map>

JOULE::FBoundaryReport JOULE::BuildBoundaryReport(const std::unordered_map<uint64, int32>& EdgeFaceCount)
{
	FBoundaryReport Report;

	// Tally boundary degree, collect non-manifold edges
	for (const auto& [Edge, FaceCount] : EdgeFaceCount)
	{
		if (FaceCount == 1)
		{
			++Report.BoundaryDegree[UnpackEdgeLo(Edge)];
			++Report.BoundaryDegree[UnpackEdgeHi(Edge)];
		}
		else if (FaceCount > 2)
		{
			Report.NonManifoldEdges.push_back({UnpackEdgeLo(Edge), UnpackEdgeHi(Edge), FaceCount});
		}
	}

	std::sort(Report.NonManifoldEdges.begin(), Report.NonManifoldEdges.end(),
	          [](const FNonManifoldEdge& A, const FNonManifoldEdge& B)
	          {
	              return A.U != B.U ? A.U < B.U : A.V < B.V;
	          });

	// Anything not exactly 2-degree is a pinch
	for (const auto& [Vert, Degree] : Report.BoundaryDegree)
	{
		if (Degree != 2)
		{
			Report.PinchVerts.push_back(Vert);
		}
	}

	return Report;
}
