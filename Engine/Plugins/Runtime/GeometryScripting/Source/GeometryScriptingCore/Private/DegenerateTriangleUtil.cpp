// Copyright Epic Games, Inc. All Rights Reserved.

#include "DegenerateTriangleUtil.h"

#include "DynamicMesh/DynamicMesh3.h"

using namespace UE::Geometry;

TArray<int32> UE::Private::DegenerateTriangles::CollectDegenerateTriangles(const FDynamicMesh3& Mesh, double MinTriangleArea, double MinEdgeLength)
{
	TSet<int32> DegenerateTriangles;
	for (const int32 TriangleID : Mesh.TriangleIndicesItr())
	{
		if (Mesh.GetTriArea(TriangleID) < MinTriangleArea)
		{
			DegenerateTriangles.Add(TriangleID);
		}
	}
	for (const int32 EdgeID : Mesh.EdgeIndicesItr())
	{
		const FDynamicMesh3::FEdge Edge = Mesh.GetEdge(EdgeID);
		if (Distance(Mesh.GetVertex(Edge.Vert.A), Mesh.GetVertex(Edge.Vert.B)) < MinEdgeLength)
		{
			DegenerateTriangles.Add(Edge.Tri.A);
			if (Edge.Tri.B != IndexConstants::InvalidID)
			{
				DegenerateTriangles.Add(Edge.Tri.B);
			}
		}
	}

	TArray<int32> Result = DegenerateTriangles.Array();
	Result.Sort();
	return Result;
}
