// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MeshPartitionMeshVolumeCut.h"

#include "MeshPartitionMeshData.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"

namespace UE::MeshPartition
{

namespace
{
	// Shared FMeshData edit-callback setup for TMeshConvexVolumeCut
	struct FMeshDataConvexCutContext
	{
		Geometry::TMeshConvexVolumeCut<FMeshData> Cut;
		TArray<FName> WeightLayerNames;
		int32 NumSourceUVChannels;

		// Captured by RemoveTriangle for use by the subsequent AppendTriangle call, when replacing a triangle w/ clipped pieces.
		int PendingBaseID = INDEX_NONE;

		explicit FMeshDataConvexCutContext(FMeshData& InOutMesh)
			: Cut(&InOutMesh)
			, WeightLayerNames(InOutMesh.GetWeightLayerNames())
			, NumSourceUVChannels(InOutMesh.GetNumSourceUVChannels())
		{
			Cut.Edit.AppendVertex = [&InOutMesh, this](int32 InSourceTriangleID, const FVector3d& InBaryCoords)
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

			Cut.Edit.RemoveTriangle = [&InOutMesh, this](int32 InTriangleID, bool bReplacingTriangle)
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

			Cut.Edit.AppendTriangle = [&InOutMesh, this](const Geometry::FIndex3i& InTriangle, int32 InSourceTriangleID)
			{
				// FMeshData::AppendTriangle has no rejection path, so the ID is always valid
				const int32 TriangleID = InOutMesh.AppendTriangle(InTriangle);
				InOutMesh.SetBaseID(TriangleID, PendingBaseID);
				return TriangleID;
			};
		}

		// The Edit callbacks capture 'this', so instances must not be copied or moved.
		FMeshDataConvexCutContext(const FMeshDataConvexCutContext&) = delete;
		FMeshDataConvexCutContext& operator=(const FMeshDataConvexCutContext&) = delete;
	};
}

bool CutMeshDataWithOrientedBox(FMeshData& InOutMesh, const Geometry::FOrientedBox3d& InBounds, Geometry::EMeshConvexVolumeCutSide InSide)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(MeshPartition::CutMeshDataWithOrientedBox);

	FMeshDataConvexCutContext Context(InOutMesh);
	Context.Cut.Side = InSide;
	return Context.Cut.CutWithBox(InBounds);
}

bool CutMeshDataWithPlanes(FMeshData& InOutMesh, TConstArrayView<Geometry::FPlane3d> InPlanes, Geometry::EMeshConvexVolumeCutSide InSide)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(MeshPartition::CutMeshDataWithPlanes);

	FMeshDataConvexCutContext Context(InOutMesh);
	Context.Cut.Side = InSide;
	return Context.Cut.Cut(InPlanes, /*bNormalsPointOutward*/ true);
}

} // namespace UE::MeshPartition
