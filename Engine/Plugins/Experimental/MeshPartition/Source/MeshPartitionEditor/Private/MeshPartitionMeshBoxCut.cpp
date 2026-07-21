// Copyright Epic Games, Inc. All Rights Reserved.

#include "MeshPartitionMeshBoxCut.h"

#include "MeshPartitionMeshData.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"

namespace UE::MeshPartition
{

bool CutMeshDataWithOrientedBox(FMeshData& InOutMesh, const Geometry::FOrientedBox3d& InBounds, Geometry::EMeshConvexVolumeCutSide InSide)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(MeshPartition::CutMeshDataWithOrientedBox);

	const TArray<FName> WeightLayerNames = InOutMesh.GetWeightLayerNames();
	const int32 NumSourceUVChannels = InOutMesh.GetNumSourceUVChannels();

	Geometry::TMeshConvexVolumeCut<FMeshData> Cut(&InOutMesh);
	Cut.Side = InSide;

	Cut.Edit.AppendVertex = [&InOutMesh, &WeightLayerNames, NumSourceUVChannels](int32 InSourceTriangleID, const FVector3d& InBaryCoords)
	{
		const Geometry::FIndex3i Triangle = InOutMesh.GetTriangle(InSourceTriangleID);
		const FVector3d Position =
			InBaryCoords.X * InOutMesh.GetVertex(Triangle.A) +
			InBaryCoords.Y * InOutMesh.GetVertex(Triangle.B) +
			InBaryCoords.Z * InOutMesh.GetVertex(Triangle.C);
		const int32 VertexID = InOutMesh.AppendVertex(Position);

		const FVector3f Bary(InBaryCoords);
		const FVector3f Normal =
			Bary.X * InOutMesh.GetVertexNormal(Triangle.A) +
			Bary.Y * InOutMesh.GetVertexNormal(Triangle.B) +
			Bary.Z * InOutMesh.GetVertexNormal(Triangle.C);
		InOutMesh.SetVertexNormal(VertexID, Normal.GetSafeNormal(UE_SMALL_NUMBER, InOutMesh.GetVertexNormal(Triangle.A)));

		for (int32 ChannelIndex = 0; ChannelIndex < NumSourceUVChannels; ++ChannelIndex)
		{
			const FVector2f UV =
				Bary.X * InOutMesh.GetVertexUV(Triangle.A, ChannelIndex) +
				Bary.Y * InOutMesh.GetVertexUV(Triangle.B, ChannelIndex) +
				Bary.Z * InOutMesh.GetVertexUV(Triangle.C, ChannelIndex);
			InOutMesh.SetVertexUV(VertexID, UV, ChannelIndex);
		}

		const FVector2f ChannelUV =
			Bary.X * InOutMesh.GetChannelUV(Triangle.A) +
			Bary.Y * InOutMesh.GetChannelUV(Triangle.B) +
			Bary.Z * InOutMesh.GetChannelUV(Triangle.C);
		InOutMesh.SetChannelUV(VertexID, ChannelUV);

		for (const FName& LayerName : WeightLayerNames)
		{
			const float Weight =
				Bary.X * InOutMesh.GetWeightLayerValue(LayerName, Triangle.A) +
				Bary.Y * InOutMesh.GetWeightLayerValue(LayerName, Triangle.B) +
				Bary.Z * InOutMesh.GetWeightLayerValue(LayerName, Triangle.C);
			InOutMesh.SetWeightLayerValue(LayerName, VertexID, Weight);
		}

		return VertexID;
	};

	// Note: We capture PendingBaseID for use by subsequent AppendTriangle call, when replacing triangle w/ clipped pieces.
	int PendingBaseID = INDEX_NONE;
	Cut.Edit.RemoveTriangle = [&InOutMesh, &PendingBaseID](int32 InTriangleID, bool bReplacingTriangle)
	{
		PendingBaseID = InOutMesh.GetBaseID(InTriangleID);
		InOutMesh.RemoveTriangle(InTriangleID, /*bRemoveUnusedVertices*/ !bReplacingTriangle);
	};

	Cut.Edit.RemoveVertexIfUnused = [&InOutMesh](int32 InVertexID)
	{
		if (InOutMesh.IsVertex(InVertexID) && !InOutMesh.HasTriangle(InVertexID))
		{
			InOutMesh.RemoveVertex(InVertexID);
		}
	};

	Cut.Edit.AppendTriangle = [&InOutMesh, &PendingBaseID](const Geometry::FIndex3i& InTriangle, int32 InSourceTriangleID)
	{
		// FMeshData::AppendTriangle has no rejection path, so the ID is always valid
		const int32 TriangleID = InOutMesh.AppendTriangle(InTriangle);
		InOutMesh.SetBaseID(TriangleID, PendingBaseID);
		return TriangleID;
	};

	return Cut.CutWithBox(InBounds);
}

} // namespace UE::MeshPartition
