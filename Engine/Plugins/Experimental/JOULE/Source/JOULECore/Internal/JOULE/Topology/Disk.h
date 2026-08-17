// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "JOULECore/Internal/JOULE/Core/Mesh.h"
#include "JOULECore/Internal/JOULE/Topology/Edge.h"
#include "JOULECore/Internal/JOULE/Topology/Health.h"
#include "JOULECore/Internal/JOULE/Topology/SurfaceTopology.h"
#include "HAL/Platform.h"

namespace JOULE
{
	struct FDiskVerdict
	{
		/** Connected component count */
		int32 Comps = 0;

		/** Boundary loop count */
		int32 Loops = 0;

		/** Euler characteristic */
		int32 Chi = 0;

		/** Number of pinch vertices */
		int32 Pinch = 0;

		/** Number of non-manifold edges */
		int32 NonManifold = 0;

		/** Genus; half-integers are kept, not truncated */
		double Genus = 0.0;

		/** True only when every disk criterion holds */
		bool bReady = false;

		const char* Why() const
		{
			if (Comps != 1)
			{
				return "components";
			}
			
			if (NonManifold)
			{
				return "non_manifold_edge";
			}
			
			if (Pinch)
			{
				return "pinch_vertex";
			}
			
			if (Loops != 1)
			{
				return "boundary_loops";
			}
			
			if (Genus != 0.0)
			{
				return "genus";
			}

			return "ok";
		}
	};

	/** Judge a mesh against every disk criterion */
	inline FDiskVerdict DiskVerdict(const FMesh& Mesh)
	{
		FDiskVerdict Verdict;
		if (Mesh.NumFaces() == 0)
		{
			return Verdict;
		}

		const FSurfaceCensus Census = BuildSurfaceCensus(Mesh);
		const FBoundaryReport Report = BuildBoundaryReport(Census.EdgeFaceCount);

		Verdict.Comps = NumComponents(Mesh);
		Verdict.Loops = BoundaryLoopCount(Census.EdgeFaceCount);
		Verdict.Chi = Census.Chi();
		Verdict.Pinch = static_cast<int32>(Report.PinchVerts.size());
		Verdict.NonManifold = static_cast<int32>(Report.NonManifoldEdges.size());

		// Half-integers are kept, not truncated: a non-integral genus IS the signal that the complex is
		// not a surface, and rounding it away is exactly how a pinch vertex gets through a disk gate.
		Verdict.Genus = (2.0 * Verdict.Comps - Verdict.Chi - Verdict.Loops) / 2.0;

		Verdict.bReady = (Verdict.Comps == 1 && Verdict.Loops == 1 && Verdict.Pinch == 0 && Verdict.NonManifold == 0
		               && Verdict.Genus == 0.0);

		return Verdict;
	}
}
