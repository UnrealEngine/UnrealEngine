// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "JOULECore/Internal/JOULE/Core/Mesh.h"
#include "HAL/Platform.h"

#include <algorithm>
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

	inline FBoundaryReport BuildBoundaryReport(const std::unordered_map<uint64, int32>& EdgeFaceCount)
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
}
