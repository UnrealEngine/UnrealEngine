// Copyright Epic Games, Inc. All Rights Reserved.

#include "Helpers/PVDynamicMeshHelpers.h"

#include "DynamicMesh/DynamicMesh3.h"
#include "DynamicMesh/DynamicMeshAABBTree3.h"

TArray<int32> PV::DynamicMeshHelper::GetUniqueVertexIndices(const UE::Geometry::FDynamicMesh3& DynamicMesh, const TArray<int32>& TriangleIds)
{
	TSet<int32> UniqueVertexIndices;
	UniqueVertexIndices.Reserve(TriangleIds.Num() * 3);
	for (int32 tid : TriangleIds)
	{
		const UE::Geometry::FIndex3i VertexIndices = DynamicMesh.GetTriangle(tid);
		UniqueVertexIndices.Add(VertexIndices[0]);
		UniqueVertexIndices.Add(VertexIndices[1]);
		UniqueVertexIndices.Add(VertexIndices[2]);
	}

	return UniqueVertexIndices.Array();
}

TArray<int32> PV::DynamicMeshHelper::GetVertexNeighbours(const UE::Geometry::FDynamicMesh3& DynamicMesh, int32 VertexID)
{
	TArray<int32> OutNeighbours;
	OutNeighbours.Reserve(DynamicMesh.GetVtxEdgeCount(VertexID));
	for (int32 EdgeID : DynamicMesh.VtxEdgesItr(VertexID))
	{
		const UE::Geometry::FIndex2i VertexIDs = DynamicMesh.GetEdgeV(EdgeID);
		const int32 OtherVertexID = VertexIDs.A == VertexID ? VertexIDs.B : VertexIDs.A;
		OutNeighbours.Add(OtherVertexID);
	}
	return OutNeighbours;
}

TArray<int32> PV::DynamicMeshHelper::FindVerticesInRadius(const UE::Geometry::FDynamicMeshAABBTree3& DynamicMeshAABBTree, const FVector& Pos, float Radius)
{
	TArray<int32> OutVertexIndices;

	const UE::Geometry::FDynamicMesh3* DynamicMesh = DynamicMeshAABBTree.GetMesh();
	if (DynamicMesh == nullptr)
	{
		return OutVertexIndices;
	}

	OutVertexIndices.Reserve(DynamicMesh->VertexCount());

	const double RadiusSqr = Radius * Radius;

	UE::Geometry::FDynamicMeshAABBTree3::FTreeTraversal TreeTraversal;

	TreeTraversal.NextBoxF = [&](const UE::Geometry::FAxisAlignedBox3d& Box, int32 Depth)->bool
	{
		return Box.DistanceSquared(Pos) <= RadiusSqr;
	};

	TreeTraversal.NextTriangleF = [&](int32 TID)
	{
		const UE::Geometry::FIndex3i Triangle = DynamicMesh->GetTriangle(TID);
		for (int32 j = 0; j < 3; ++j)
		{
			const double VertexDistSqr = (DynamicMesh->GetVertex(Triangle[j]) - Pos).SizeSquared();
			if (VertexDistSqr <= RadiusSqr)
			{
				OutVertexIndices.AddUnique(Triangle[j]);
			}
		}
	};

	DynamicMeshAABBTree.DoTraversal(TreeTraversal);

	return OutVertexIndices;
}

TArray<int32> PV::DynamicMeshHelper::FindTrianglesInRadius(const UE::Geometry::FDynamicMeshAABBTree3& DynamicMeshAABBTree, const FVector& Pos, float Radius)
{
	TArray<int32> OutTriangleIDs;

	const UE::Geometry::FDynamicMesh3* DynamicMesh = DynamicMeshAABBTree.GetMesh();
	if (DynamicMesh == nullptr)
	{
		return OutTriangleIDs;
	}

	const double RadiusSqr = Radius * Radius;

	UE::Geometry::FDynamicMeshAABBTree3::FTreeTraversal TreeTraversal;

	TreeTraversal.NextBoxF = [&](const UE::Geometry::FAxisAlignedBox3d& Box, int32 Depth)->bool
	{
		return Box.DistanceSquared(Pos) <= RadiusSqr;
	};

	TreeTraversal.NextTriangleF = [&](int32 TID)
	{
		const UE::Geometry::FIndex3i Triangle = DynamicMesh->GetTriangle(TID);

		using FDynamicMeshQueries3 = UE::Geometry::TMeshQueries<UE::Geometry::FDynamicMesh3>;
		const UE::Geometry::FDistPoint3Triangle3d Query = FDynamicMeshQueries3::TriangleDistance(*DynamicMesh, TID, Pos);

		if (FVector::DistSquared(Pos, Query.ClosestTrianglePoint) < RadiusSqr)
		{
			OutTriangleIDs.AddUnique(TID);
		}
	};

	DynamicMeshAABBTree.DoTraversal(TreeTraversal);

	return OutTriangleIDs;
}