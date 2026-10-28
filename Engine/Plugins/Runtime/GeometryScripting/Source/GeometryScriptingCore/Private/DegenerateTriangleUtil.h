// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"

namespace UE::Geometry { class FDynamicMesh3; }

/**
 * Shared definition of "degenerate triangle" used by RepairMeshDegenerateGeometry's delete passes and the GetAllDegenerateTriangleIDs / GetMeshInspectionSummary queries, so the
 * queries report exactly the triangles the repair would delete.
 */
namespace UE::Private::DegenerateTriangles
{
	/** Triangles with area below MinTriangleArea, or adjacent to an edge shorter than MinEdgeLength. Sorted ascending, no duplicates. */
	TArray<int32> CollectDegenerateTriangles(const UE::Geometry::FDynamicMesh3& Mesh, double MinTriangleArea, double MinEdgeLength);
}
