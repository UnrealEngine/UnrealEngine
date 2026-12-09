// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "JOULECore/Internal/JOULE/Mesh/SurfaceVerdict.h"
#include "JOULECore/Internal/JOULE/Mesh/Mesh.h"
#include "JOULECore/Internal/JOULE/Mesh/MeshHealth.h"
#include "JOULECore/Internal/JOULE/Mesh/MeshQueries.h"
#include "HAL/Platform.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"

const char* JOULE::FSurfaceVerdict::Why() const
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

	if (LoopsCounted != 1)
	{
		return "boundary_loops";
	}

	if (Genus != 0.0)
	{
		return "genus";
	}

	return "ok";
}

JOULE::FSurfaceVerdict JOULE::SurfaceVerdict(const FMesh& Mesh)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(JOULE::SurfaceVerdict);

	FSurfaceVerdict Verdict;
	if (Mesh.NumFaces() == 0)
	{
		return Verdict;
	}

	const FSurfaceCensus Census = BuildSurfaceCensus(Mesh);
	const FBoundaryReport Report = BuildBoundaryReport(Census.EdgeFaceCount);

	Verdict.Comps = NumComponents(Mesh);
	Verdict.LoopsCounted = BoundaryLoopCount(Census.EdgeFaceCount);
	Verdict.LoopsTraced = static_cast<int32>(BoundaryLoops(Mesh).size());
	Verdict.Chi = Census.Chi();
	Verdict.Pinch = static_cast<int32>(Report.PinchVerts.size());
	Verdict.NonManifold = static_cast<int32>(Report.NonManifoldEdges.size());
	Verdict.bAnyBoundary = Census.AnyBoundary();
	Verdict.bManifoldBoundary = IsManifoldBoundary(Mesh);

	// The weak gate's genus is the single-surface integer formula, as the pipeline's disk test always was
	Verdict.GenusInt = GenusOf(static_cast<int32>(Census.Vertices.size()), static_cast<int32>(Census.EdgeFaceCount.size()),
	                           Census.NumFaces, Verdict.LoopsCounted);

	// Half-integers are kept, not truncated: a non-integral genus IS the signal that the complex is
	// not a surface, and rounding it away is exactly how a pinch vertex gets through a disk gate.
	Verdict.Genus = (2.0 * Verdict.Comps - Verdict.Chi - Verdict.LoopsCounted) / 2.0;

	return Verdict;
}
